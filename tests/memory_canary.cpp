// Writes to freed memory on purpose. The memory checks in CI run this first and fail if it exits
// normally: that would mean the checker is not active and the real suites prove nothing.
#include <cstdlib>

int main()
{
    // volatile keeps the compiler from dropping the write.
    volatile int* volatile block = static_cast<int*>(std::malloc(64));
    std::free(const_cast<int*>(block));
    block[4] = 1;
    return 0;
}
