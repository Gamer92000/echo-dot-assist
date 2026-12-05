#include <assert.h>
#include <string.h>
#include "update.h"

int main(void)
{
    char error[128] = {0};
    struct update_state state;
    update_start(0);
    assert(update_channel(UPDATE_RELEASE) == UPDATE_OFF);
    assert(update_probe(error, sizeof error) != 0);
    assert(strstr(error, "manual update"));
    update_install();
    update_check();
    update_get(&state);
    assert(strstr(state.summary, "manual update"));
    return 0;
}
