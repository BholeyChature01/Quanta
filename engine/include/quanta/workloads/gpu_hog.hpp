#pragma once

namespace quanta {

/// Starts a background thread that keeps every SM busy with short spin kernels on its own
/// CUDA stream (GPU contention for the Phase 2 demo). Each kernel lasts `kernel_ms`.
/// Returns false and starts nothing without CUDA, if already running, or if kernel_ms is
/// outside (0, 10] or setup fails. Returns once the first hog kernel is queued.
/// Errors inside the thread stop the hog and are printed, never thrown.
/// Never touches clocks or power settings.
bool start_gpu_hog(double kernel_ms);

/// Longest hog kernel since the last start, measured with CUDA events (0 if none ran).
double gpu_hog_max_kernel_ms();

/// Stops the hog and joins its thread. Idempotent.
void stop_gpu_hog();

}  // namespace quanta
