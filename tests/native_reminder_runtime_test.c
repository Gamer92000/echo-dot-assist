#define _POSIX_C_SOURCE 200809L
#include "../src/hassmic/native_reminder_runtime.h"
#include <assert.h>
int main(void){
    char dir[]="/tmp/hassmic-reminder-runtime-XXXXXX";assert(mkdtemp(dir));
    struct reminder_runtime r={0};assert(!reminder_runtime_load(&r,dir));
    struct native_reminders n={.next_id=2,.count=1};
    n.items=calloc(1,sizeof *n.items);assert(n.items);
    *n.items=(struct native_reminder){.id=1,.text="check oven",.enabled=1,.target_day=21000,.last_day=-1,.hour=8};
    assert(!reminder_runtime_commit(&r,&n));
    assert(!reminder_runtime_tick(&r,1,21000LL*86400+8*3600));
    struct native_reminder a;assert(reminder_runtime_claim(&r,&a)==1);
    assert(!reminder_runtime_claim(&r,&a));
    struct reminder_runtime reboot={0};assert(!reminder_runtime_load(&reboot,dir));
    assert(reminder_runtime_claim(&reboot,&a)==1);
    assert(!reminder_runtime_finish(&reboot,a.id,0));
    assert(reminder_runtime_claim(&reboot,&a)==1);
    assert(!reminder_runtime_finish(&reboot,a.id,1));assert(!reboot.schedule.count);
    free(r.schedule.items);free(reboot.schedule.items);assert(!unlink(r.path));assert(!rmdir(dir));return 0;
}
