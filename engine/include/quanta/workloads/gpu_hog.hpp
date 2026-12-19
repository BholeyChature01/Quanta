#pragma once

namespace quanta {

bool start_gpu_hog(double kernel_ms);

double gpu_hog_max_kernel_ms();

void stop_gpu_hog();

}
