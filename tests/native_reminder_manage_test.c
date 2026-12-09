#define _POSIX_C_SOURCE 200809L
#include "../src/hassmic/native_reminder_manage.h"
#include <assert.h>
int main(void){
    char dir[]="/tmp/hassmic-reminder-manage-XXXXXX";assert(mkdtemp(dir));
    struct reminder_runtime r={0};assert(!reminder_runtime_load(&r,dir));
    int64_t now=21000LL*86400+8*3600;
    assert(!reminder_manage(&r,"in 20 check oven",now));
    assert(r.schedule.items[0].minute==20&&r.schedule.items[0].target_day==21000);
    assert(!reminder_manage(&r,"put 0 7 0 62 1 0 take medicine",now));
    assert(!reminder_manage(&r,"put 0 8 0 0 1 21001 tomorrow",now));
    assert(reminder_manage(&r,"put 0 7 0 0 1 21000 expired",now)<0);
    assert(!reminder_manage(&r,"pause 3",now)&&r.schedule.pause_until_day==21003);
    assert(!reminder_manage(&r,"resume",-1));
    assert(!reminder_runtime_tick(&r,1,now+1200));
    struct native_reminder a;assert(reminder_runtime_claim(&r,&a)==1&&a.id==1);
    assert(reminder_manage(&r,"delete 1",now)<0);
    assert(!reminder_runtime_finish(&r,1,0));
    assert(!reminder_manage(&r,"delete 1",now));
    assert(!reminder_manage(&r,"enable 2 0",now));
    assert(r.schedule.count==2&&!r.schedule.items[0].enabled);
    free(r.schedule.items);assert(!unlink(r.path));assert(!rmdir(dir));return 0;
}
