#pragma once
#include <cmath>
#include <iostream>

inline int g_failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
      ++g_failures;                                                                 \
    }                                                                               \
  } while (0)
#define CHECK_NEAR(a, b, eps)                                                       \
  do {                                                                              \
    if (std::abs((a) - (b)) > (eps)) {                                              \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " << (a) << " vs " \
                << (b) << "\n";                                                     \
      ++g_failures;                                                                 \
    }                                                                               \
  } while (0)
