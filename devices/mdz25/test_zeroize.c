#include <assert.h>
#include <stddef.h>

void __wrap_explicit_bzero(void *, size_t);

int main(void)
{
    unsigned char bytes[] = {7, 1, 2, 3, 8};
    __wrap_explicit_bzero(bytes + 1, 3);
    assert(bytes[0] == 7 && bytes[1] == 0 && bytes[2] == 0);
    assert(bytes[3] == 0 && bytes[4] == 8);
    __wrap_explicit_bzero(bytes, 0);
    assert(bytes[0] == 7);
    return 0;
}
