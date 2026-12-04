#include "check.h"

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // keep output if a test crashes
    testAes();
    testContainer();
    testFst();
    testTmd();
    testTicket();
    testKeyFile();
    testChecked();
    testCleanup();
    testGuiText();
    if (g_failures) {
        std::printf("HOST TESTS FAILED: %d of %d checks\n", g_failures, g_checks);
        return 1;
    }
    std::printf("HOST TESTS OK: %d checks\n", g_checks);
    return 0;
}
