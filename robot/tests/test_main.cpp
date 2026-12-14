#include "check.hpp"

void test_protocol();
void test_follow();
void test_robot();
void test_world();
void test_ws_client();

int main() {
  test_protocol();
  test_follow();
  test_robot();
  test_world();
  test_ws_client();
  if (g_failures == 0) {
    std::cout << "[PASS] All robot library tests passed.\n";
    return 0;
  }
  std::cerr << "[FAIL] " << g_failures << " robot test assertion(s) failed.\n";
  return 1;
}
