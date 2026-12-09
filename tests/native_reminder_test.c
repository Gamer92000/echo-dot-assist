#include "../src/hassmic/native_reminder.h"
#include <assert.h>
int main(void){
    struct native_reminder a[2]={
        {.id=1,.text="Check oven",.hour=7,.enabled=1,.target_day=10,.last_day=-1},
        {.id=2,.text="Trash",.hour=7,.enabled=1,.weekdays=127,.last_day=-1}};
    struct native_reminders s={.items=a,.count=2,.next_id=3};
    assert(native_reminder_valid(&a[0])&&native_reminder_valid(&a[1]));
    native_reminders_tick(&s,0,10*86400+25200);assert(!native_reminder_next(&s));
    native_reminders_tick(&s,1,10*86400+25200);assert(native_reminder_next(&s)==a);
    a[0].state=REMINDER_PLAYING;assert(!native_reminder_next(&s));
    assert(native_reminder_complete(a,1));assert(!a[0].enabled);
    assert(native_reminder_next(&s)==a+1);
    a[1].state=REMINDER_PLAYING;assert(!native_reminder_complete(a+1,1));
    native_reminders_tick(&s,1,10*86400+25200);assert(!native_reminder_next(&s));
    s.pause_until_day=12;
    native_reminders_tick(&s,1,11*86400+25200);assert(!native_reminder_next(&s));
    native_reminders_tick(&s,1,12*86400+25200);assert(native_reminder_next(&s)==a+1);
    a[0].enabled=1;a[0].target_day=11;a[0].last_day=-1;
    native_reminders_tick(&s,1,12*86400+25200);assert(!a[0].enabled);
    return 0;
}
