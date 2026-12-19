#include "quanta/scheduler/cost_model.hpp"
#include "quanta/workloads/gpu_hog.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <regex>
#include <sstream>

namespace quanta {

#if !QUANTA_HAS_CUDA
bool cuda_is_available() { return false; }
std::string get_gpu_name() { return "none"; }
void init_cuda_context() {}
bool start_gpu_hog(double) { return false; }
void stop_gpu_hog() {}
double gpu_hog_max_kernel_ms() { return 0.0; }
#endif

namespace sched {

namespace {
// Weighted least squares for alpha + beta*n. A negative fixed cost is not physical: clamp alpha
// to 0 and refit beta through the origin.
void weighted_fit(const std::vector<double>& x, const std::vector<double>& y,
                  const std::vector<double>& w, double mean_y, LinearFit& fit) {
  double sw = 0.0, swx = 0.0, swy = 0.0, swxx = 0.0, swxy = 0.0;
  for (size_t i = 0; i < w.size(); ++i) {
    sw += w[i];
    swx += w[i] * x[i];
    swy += w[i] * y[i];
    swxx += w[i] * x[i] * x[i];
    swxy += w[i] * x[i] * y[i];
  }
  const double den = sw * swxx - swx * swx;
  if (sw <= 0.0) {
    fit.alpha_ms = mean_y;
    fit.beta_ms_per_unit = 0.0;
  } else if (den > 0.0) {
    fit.beta_ms_per_unit = (sw * swxy - swx * swy) / den;
    fit.alpha_ms = (swy - fit.beta_ms_per_unit * swx) / sw;
  } else {
    fit.alpha_ms = swy / sw;
    fit.beta_ms_per_unit = 0.0;
  }
  if (fit.alpha_ms < 0.0) {
    fit.alpha_ms = 0.0;
    fit.beta_ms_per_unit = swxx > 0.0 ? swxy / swxx : 0.0;
  }
}
}  // namespace

LinearFit fit_alpha_beta(const std::vector<double>& sizes, const std::vector<double>& medians_ms) {
  LinearFit fit{};
  const size_t k = std::min(sizes.size(), medians_ms.size());
  fit.sample_count = k;
  if (k == 0) return fit;
  if (k == 1) {
    fit.alpha_ms = medians_ms[0];
    fit.beta_ms_per_unit = 0.0;
    fit.r_squared = 1.0;
    return fit;
  }

  double sum_y = 0.0;
  for (size_t i = 0; i < k; ++i) sum_y += medians_ms[i];
  const double mean_y = sum_y / static_cast<double>(k);

  // Least absolute relative error via IRLS: robust to single anomalous sizes, and it targets
  // the metric we report (median relative error). Start from weights 1/y^2 (relative LS).
  std::vector<double> w(k, 0.0);
  for (size_t i = 0; i < k; ++i) {
    if (medians_ms[i] > 1e-9) w[i] = 1.0 / (medians_ms[i] * medians_ms[i]);
  }
  for (int iter = 0; iter < 50; ++iter) {
    weighted_fit(sizes, medians_ms, w, mean_y, fit);
    for (size_t i = 0; i < k; ++i) {
      const double y = medians_ms[i];
      if (y <= 1e-9) continue;
      const double rel = std::abs(y - (fit.alpha_ms + fit.beta_ms_per_unit * sizes[i])) / y;
      w[i] = 1.0 / (y * y * std::max(rel, 1e-4));
    }
  }
  weighted_fit(sizes, medians_ms, w, mean_y, fit);

  // Compute R^2 and median relative error (%)
  double ss_tot = 0.0, ss_res = 0.0;
  std::vector<double> rel_errs;
  rel_errs.reserve(k);
  for (size_t i = 0; i < k; ++i) {
    const double pred = std::max(0.0, fit.alpha_ms + fit.beta_ms_per_unit * sizes[i]);
    const double err = medians_ms[i] - pred;
    ss_res += err * err;
    const double dy = medians_ms[i] - mean_y;
    ss_tot += dy * dy;
    if (medians_ms[i] > 1e-9) {
      rel_errs.push_back(std::abs(err) / medians_ms[i] * 100.0);
    }
  }
  fit.r_squared = (ss_tot > 0.0) ? (1.0 - ss_res / ss_tot) : 1.0;
  if (!rel_errs.empty()) {
    std::sort(rel_errs.begin(), rel_errs.end());
    fit.median_rel_error_pct = rel_errs[rel_errs.size() / 2];
  }
  return fit;
}

void CostModel::set_fit(const std::string& workload, Target target, const LinearFit& fit) {
  fits_[{workload, target}] = fit;
}

bool CostModel::has_fit(const std::string& workload, Target target) const {
  return fits_.find({workload, target}) != fits_.end();
}

const LinearFit* CostModel::get_fit(const std::string& workload, Target target) const {
  auto it = fits_.find({workload, target});
  if (it == fits_.end()) return nullptr;
  return &it->second;
}

double CostModel::predict_latency_ms(const std::string& workload, Target target, size_t n,
                                     double t_send_ms, double t_queue_ms,
                                     double t_return_ms) const {
  const LinearFit* fit = get_fit(workload, target);
  if (!fit) return 1e9;
  return t_send_ms + t_queue_ms + scale(workload, target) * fit->predict_ms(n) + t_return_ms;
}

double CostModel::scale(const std::string& workload, Target target) const {
  std::lock_guard<std::mutex> lock(scales_mu_);
  auto it = scales_.find({workload, target});
  return it == scales_.end() ? 1.0 : it->second;
}

void CostModel::observe(const std::string& workload, Target target, size_t n, double measured_ms,
                        double ema_alpha) {
  const LinearFit* fit = get_fit(workload, target);
  if (!fit) return;
  const double base = fit->predict_ms(n);
  if (base <= 1e-6) return;
  // Contention can slow a target >10x, so the clamp is wide; the EMA runs on log(ratio) so a
  // slowdown is unlearned as fast as it was learned and one outlier moves the scale by at most
  // ratio^ema_alpha.
  const double ratio = std::clamp(measured_ms / base, 0.01, 100.0);
  std::lock_guard<std::mutex> lock(scales_mu_);
  auto it = scales_.emplace(std::make_pair(workload, target), 1.0).first;
  it->second = std::exp((1.0 - ema_alpha) * std::log(it->second) + ema_alpha * std::log(ratio));
}

bool CostModel::save_json(const std::string& path) const {
  std::ofstream out(path);
  if (!out.is_open()) return false;

  out << "{\n  \"fits\": [\n";
  size_t idx = 0;
  for (const auto& kv : fits_) {
    const std::string& wl = kv.first.first;
    const Target tgt = kv.first.second;
    const LinearFit& f = kv.second;
    out << "    {\n"
        << "      \"workload\": \"" << wl << "\",\n"
        << "      \"target\": \"" << target_to_string(tgt) << "\",\n"
        << std::setprecision(10)
        << "      \"alpha_ms\": " << f.alpha_ms << ",\n"
        << "      \"beta_ms_per_unit\": " << f.beta_ms_per_unit << ",\n"
        << "      \"r_squared\": " << f.r_squared << ",\n"
        << "      \"median_rel_error_pct\": " << f.median_rel_error_pct << ",\n"
        << "      \"sample_count\": " << f.sample_count << "\n"
        << "    }" << (++idx < fits_.size() ? "," : "") << "\n";
  }
  out << "  ]\n}\n";
  return out.good();
}

bool CostModel::load_json(const std::string& path) {
  std::ifstream in(path);
  if (!in.is_open()) return false;
  std::stringstream buf;
  buf << in.rdbuf();
  const std::string content = buf.str();

  fits_.clear();
  // Parse each object inside "fits": [...]
  std::regex obj_re(R"(\{[^\{\}]*\})");
  std::regex str_wl(R"re("workload"\s*:\s*"([^"]+)")re");
  std::regex str_tgt(R"re("target"\s*:\s*"([^"]+)")re");
  std::regex num_alpha(R"re("alpha_ms"\s*:\s*([-+0-9.eE]+))re");
  std::regex num_beta(R"re("beta_ms_per_unit"\s*:\s*([-+0-9.eE]+))re");
  std::regex num_r2(R"re("r_squared"\s*:\s*([-+0-9.eE]+))re");
  std::regex num_err(R"re("median_rel_error_pct"\s*:\s*([-+0-9.eE]+))re");
  std::regex num_cnt(R"re("sample_count"\s*:\s*([0-9]+))re");

  auto begin = std::sregex_iterator(content.begin(), content.end(), obj_re);
  auto end = std::sregex_iterator();
  for (auto it = begin; it != end; ++it) {
    const std::string block = it->str();
    std::smatch m_wl, m_tgt, m_a, m_b;
    if (!std::regex_search(block, m_wl, str_wl)) continue;
    if (!std::regex_search(block, m_tgt, str_tgt)) continue;
    if (!std::regex_search(block, m_a, num_alpha)) continue;
    if (!std::regex_search(block, m_b, num_beta)) continue;

    LinearFit fit{};
    fit.alpha_ms = std::stod(m_a[1].str());
    fit.beta_ms_per_unit = std::stod(m_b[1].str());

    std::smatch m_opt;
    if (std::regex_search(block, m_opt, num_r2)) fit.r_squared = std::stod(m_opt[1].str());
    if (std::regex_search(block, m_opt, num_err))
      fit.median_rel_error_pct = std::stod(m_opt[1].str());
    if (std::regex_search(block, m_opt, num_cnt)) fit.sample_count = std::stoull(m_opt[1].str());

    set_fit(m_wl[1].str(), target_from_string(m_tgt[1].str()), fit);
  }
  return !fits_.empty();
}

}  // namespace sched
}  // namespace quanta
