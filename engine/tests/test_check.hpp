#pragma once

#include <cmath>
#include <iostream>

inline int g_failures = 0;

#define EXPECT_TRUE(cond)                                                              \
  do {                                                                                 \
    if (!(cond)) {                                                                     \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";        \
      ++g_failures;                                                                    \
    }                                                                                  \
  } while (0)

#define EXPECT_NEAR(a, b, eps)                                                         \
  do {                                                                                 \
    if (std::abs((a) - (b)) > (eps)) {                                                 \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " << (a)             \
                << " vs " << (b) << " (eps=" << (eps) << ")\n";                        \
      ++g_failures;                                                                    \
    }                                                                                  \
  } while (0)

void run_dashboard_tests();
void run_robot_service_tests();
