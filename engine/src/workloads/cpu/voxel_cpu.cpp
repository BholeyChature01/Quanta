#include "quanta/workload.hpp"

#include <omp.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace quanta {

#if QUANTA_HAS_CUDA
WorkloadResult run_voxel_cuda(const WorkloadInput& input, WorkloadOutput& output);
#endif

namespace {

inline uint64_t pack_voxel_key(int32_t ix, int32_t iy, int32_t iz) {
  // Bias by 2^20 so coordinates in [-1M, 1M) pack cleanly into 21 bits each (63 bits total).
  constexpr uint64_t kBias = 1ULL << 20;
  constexpr uint64_t kMask = (1ULL << 21) - 1ULL;
  const uint64_t ux = (static_cast<uint64_t>(static_cast<int64_t>(ix)) + kBias) & kMask;
  const uint64_t uy = (static_cast<uint64_t>(static_cast<int64_t>(iy)) + kBias) & kMask;
  const uint64_t uz = (static_cast<uint64_t>(static_cast<int64_t>(iz)) + kBias) & kMask;
  return (ux << 42) | (uy << 21) | uz;
}

struct KeyIndex {
  uint64_t key;
  uint32_t idx;
};

// Stable parallel LSD radix sort of `a` by key(e): O(n) and multi-threaded (§6.2), keeps the
// ascending-key output order the GPU path produces. Digits that never vary are skipped.
template <class T, class KeyFn>
void radix_sort_parallel(std::vector<T>& a, std::vector<T>& tmp, int threads, KeyFn key) {
  const int64_t n = static_cast<int64_t>(a.size());
  if (n < 2) return;
  constexpr int kBits = 8;
  constexpr uint64_t kMask = (1ULL << kBits) - 1ULL;
  constexpr size_t kBuckets = size_t{1} << kBits;
  const uint64_t k0 = key(a[0]);
  uint64_t diff = 0;
#pragma omp parallel for num_threads(threads) reduction(| : diff) schedule(static)
  for (int64_t i = 0; i < n; ++i) diff |= key(a[i]) ^ k0;

  tmp.resize(a.size());
  std::vector<size_t> hist(static_cast<size_t>(threads) * kBuckets);
  for (int shift = 0; shift < 64; shift += kBits) {
    if (((diff >> shift) & kMask) == 0) continue;
    std::fill(hist.begin(), hist.end(), size_t{0});
#pragma omp parallel num_threads(threads)
    {
      const int t = omp_get_thread_num();
      const int nt = omp_get_num_threads();
      const int64_t lo = n * t / nt;
      const int64_t hi = n * (t + 1) / nt;
      size_t* h = &hist[static_cast<size_t>(t) * kBuckets];
      for (int64_t i = lo; i < hi; ++i) ++h[(key(a[i]) >> shift) & kMask];
#pragma omp barrier
#pragma omp single
      {
        // Bucket-major, thread-minor offsets keep the pass stable.
        size_t sum = 0;
        for (size_t b = 0; b < kBuckets; ++b) {
          for (int tt = 0; tt < nt; ++tt) {
            size_t& c = hist[static_cast<size_t>(tt) * kBuckets + b];
            const size_t count = c;
            c = sum;
            sum += count;
          }
        }
      }
      for (int64_t i = lo; i < hi; ++i) tmp[h[(key(a[i]) >> shift) & kMask]++] = a[i];
    }
    a.swap(tmp);
  }
}

// Averages each run of equal keys in sorted `s` into one centroid per voxel, in key order, into
// per-thread parts (chunk edges moved to key boundaries). Returns the number of parts used.
template <class T, class KeyFn, class IdxFn>
int segmented_reduce(const std::vector<T>& s, const Point3f* pts, KeyFn key, IdxFn idx,
                     int threads, std::vector<std::vector<Point3f>>& parts) {
  parts.resize(static_cast<size_t>(threads));
  int used_threads = 1;
#pragma omp parallel num_threads(threads)
  {
    const int t = omp_get_thread_num();
    const int nt = omp_get_num_threads();
#pragma omp single
    used_threads = nt;
    const int64_t sn = static_cast<int64_t>(s.size());
    auto align = [&](int64_t pos) {
      while (pos > 0 && pos < sn && key(s[pos]) == key(s[pos - 1])) ++pos;
      return pos;
    };
    const int64_t seg_lo = align(sn * t / nt);
    const int64_t seg_hi = align(sn * (t + 1) / nt);
    std::vector<Point3f>& out = parts[static_cast<size_t>(t)];
    out.clear();
    int64_t i = seg_lo;
    while (i < seg_hi) {
      const uint64_t k = key(s[i]);
      double sx = 0.0, sy = 0.0, sz = 0.0;
      size_t count = 0;
      while (i < seg_hi && key(s[i]) == k) {
        const Point3f& p = pts[idx(s[i])];
        sx += p.x;
        sy += p.y;
        sz += p.z;
        ++count;
        ++i;
      }
      const float inv_c = 1.0f / static_cast<float>(count);
      out.push_back(Point3f{
          static_cast<float>(sx) * inv_c,
          static_cast<float>(sy) * inv_c,
          static_cast<float>(sz) * inv_c,
      });
    }
  }
  return used_threads;
}

class VoxelWorkload final : public Workload {
 public:
  std::string name() const override { return "voxel"; }
  std::string unit_name() const override { return "points"; }

  size_t size_units(const WorkloadInput& input) const override { return input.points.size(); }

  WorkloadInput make_input(size_t size_param) const override {
    WorkloadInput in;
    in.voxel_size = 0.05f;
    in.points.resize(size_param);
    // Deterministic pseudo-random point cloud in a 4m x 4m x 2m box
    uint32_t state = 0x12345678u;
    auto next_f = [&state]() -> float {
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return static_cast<float>(state & 0xFFFFu) / 65535.0f;
    };
    for (size_t i = 0; i < size_param; ++i) {
      in.points[i] = Point3f{
          next_f() * 4.0f - 2.0f,
          next_f() * 4.0f - 2.0f,
          next_f() * 2.0f - 1.0f,
      };
    }
    return in;
  }

  std::vector<size_t> default_sweep() const override {
    // Powers of two from 1k to 2M points (§6.5)
    return {
        1024,
        2048,
        4096,
        8192,
        16384,
        32768,
        65536,
        131072,
        262144,
        524288,
        1048576,
        2097152,
    };
  }

  WorkloadResult run_cpu(const WorkloadInput& input, WorkloadOutput& output,
                         int num_threads) override {
    const size_t n = input.points.size();
    output.points.clear();
    if (n == 0) {
      return WorkloadResult{0.0, 0.0, 0.0, 0.0, true};
    }

    const float inv_leaf = 1.0f / input.voxel_size;
    const Point3f* pts = input.points.data();

    const auto t0 = std::chrono::steady_clock::now();

    const int threads = std::max(1, num_threads);
    // Reused per calling thread (the GPU path reuses its buffers too). Grow-only. Bound to plain
    // references: inside OpenMP regions a thread_local name would resolve to each worker's own copy.
    thread_local std::vector<uint64_t> tls_keys, tls_tmp;
    thread_local std::vector<KeyIndex> tls_wide, tls_wide_tmp;
    thread_local std::vector<std::vector<Point3f>> tls_parts;
    std::vector<uint64_t>& keys = tls_keys;
    std::vector<std::vector<Point3f>>& parts = tls_parts;
    keys.resize(n);
    // Pass 1: packed keys + bounding box of the occupied cells (manual min/max: MSVC OpenMP 2.0).
    constexpr uint64_t kComp = (1ULL << 21) - 1ULL;
    uint64_t lo[3] = {kComp, kComp, kComp}, hi[3] = {0, 0, 0};
#pragma omp parallel num_threads(threads)
    {
      uint64_t tlo[3] = {kComp, kComp, kComp}, thi[3] = {0, 0, 0};
#pragma omp for schedule(static)
      for (int64_t i = 0; i < static_cast<int64_t>(n); ++i) {
        const Point3f& p = pts[i];
        const int32_t ix = static_cast<int32_t>(std::floor(p.x * inv_leaf));
        const int32_t iy = static_cast<int32_t>(std::floor(p.y * inv_leaf));
        const int32_t iz = static_cast<int32_t>(std::floor(p.z * inv_leaf));
        const uint64_t key = pack_voxel_key(ix, iy, iz);
        keys[i] = key;
        const uint64_t c[3] = {key >> 42, (key >> 21) & kComp, key & kComp};
        for (int d = 0; d < 3; ++d) {
          tlo[d] = std::min(tlo[d], c[d]);
          thi[d] = std::max(thi[d], c[d]);
        }
      }
#pragma omp critical
      for (int d = 0; d < 3; ++d) {
        lo[d] = std::min(lo[d], tlo[d]);
        hi[d] = std::max(hi[d], thi[d]);
      }
    }
    // Pass 2: compact cell index over the bounding box. Same lexicographic (x, y, z) order as the
    // packed key, but only ~log2(cells) bits vary, so the radix sort needs far fewer passes.
    const uint64_t nx = hi[0] - lo[0] + 1, ny = hi[1] - lo[1] + 1, nz = hi[2] - lo[2] + 1;
    auto cell = [=](uint64_t key) {
      return ((key >> 42) - lo[0]) * ny * nz + (((key >> 21) & kComp) - lo[1]) * nz +
             ((key & kComp) - lo[2]);
    };
    int idx_bits = 1;
    while ((uint64_t{1} << idx_bits) < n) ++idx_bits;
    const int64_t sn = static_cast<int64_t>(n);
    int used_threads = 1;
    // nx*ny*nz <= 2^63 (21 bits per axis), so the product cannot overflow.
    if (((nx * ny * nz - 1) >> (64 - idx_bits)) == 0) {
      // Usual case: cell and point index packed in one u64 (8 B, vs 16 B for KeyIndex). Halves
      // sort memory traffic: 1M points 11.6 -> 7.2 ms once the arrays no longer fit in L3.
      const int ib = idx_bits;
      const uint64_t imask = (uint64_t{1} << ib) - 1ULL;
#pragma omp parallel for num_threads(threads) schedule(static)
      for (int64_t i = 0; i < sn; ++i) keys[i] = (cell(keys[i]) << ib) | static_cast<uint64_t>(i);
      auto key_of = [ib](uint64_t v) { return v >> ib; };
      radix_sort_parallel(keys, tls_tmp, threads, key_of);
      used_threads = segmented_reduce(keys, pts, key_of,
                                      [imask](uint64_t v) { return v & imask; }, threads, parts);
    } else {
      // Very wide, sparse clouds: the cell index needs more bits than the packed form leaves.
      std::vector<KeyIndex>& wide = tls_wide;
      wide.resize(n);
#pragma omp parallel for num_threads(threads) schedule(static)
      for (int64_t i = 0; i < sn; ++i) wide[i] = KeyIndex{cell(keys[i]), static_cast<uint32_t>(i)};
      auto key_of = [](const KeyIndex& e) { return e.key; };
      radix_sort_parallel(wide, tls_wide_tmp, threads, key_of);
      used_threads = segmented_reduce(wide, pts, key_of,
                                      [](const KeyIndex& e) { return e.idx; }, threads, parts);
    }
    size_t m = 0;
    for (int t = 0; t < used_threads; ++t) m += parts[static_cast<size_t>(t)].size();
    output.points.reserve(m);
    for (int t = 0; t < used_threads; ++t) {
      const auto& part = parts[static_cast<size_t>(t)];
      output.points.insert(output.points.end(), part.begin(), part.end());
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return WorkloadResult{0.0, ms, 0.0, ms, true};
  }

  WorkloadResult run_gpu(const WorkloadInput& input, WorkloadOutput& output) override {
#if QUANTA_HAS_CUDA
    return run_voxel_cuda(input, output);
#else
    (void)input;
    (void)output;
    return WorkloadResult{0.0, 0.0, 0.0, 0.0, false};
#endif
  }

  bool outputs_match(const WorkloadOutput& a, const WorkloadOutput& b) const override {
    // Both impls emit centroids in ascending voxel-key order, so compare in place.
    // (A tolerance-based sort is not a strict weak ordering and mis-pairs dense clouds.)
    if (a.points.size() != b.points.size()) return false;
    for (size_t i = 0; i < a.points.size(); ++i) {
      const Point3f& p = a.points[i];
      const Point3f& q = b.points[i];
      if (std::abs(p.x - q.x) > 1e-3f || std::abs(p.y - q.y) > 1e-3f ||
          std::abs(p.z - q.z) > 1e-3f) {
        return false;
      }
    }
    return true;
  }
};

}  // namespace

std::unique_ptr<Workload> make_voxel_workload() { return std::make_unique<VoxelWorkload>(); }

}  // namespace quanta
