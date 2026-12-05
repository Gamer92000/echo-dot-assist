#include <assert.h>
#include <string.h>
#include "update.h"

int main(void)
{
    unsigned char *data = (unsigned char *)1;
    size_t len = 42;
    char error[128] = {0};
    struct update_state state;
    update_start(0);
    assert(update_channel(UPDATE_RELEASE) == UPDATE_OFF);
    assert(update_probe(error, sizeof error) != 0 && strstr(error, "manual update"));
    update_install(); update_check(); update_get(&state);
    assert(strstr(state.summary, "manual"));
    assert(update_fetch("https://example.invalid", 100, 1, 0, &data, &len, error, sizeof error) != 0);
    assert(!data && !len && strstr(error, "not supported"));
    data = (unsigned char *)1; len = 42;
    assert(update_fetch_lan("http://example.invalid", 0, 100, 1, &data, &len, error, sizeof error) != 0);
    assert(!data && !len);
    return 0;
}
