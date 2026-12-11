#include "../src/hassmic/native_alarm.h"
#include <assert.h>
int main(void) {
    struct native_alarms s = {.next_id=1};
    struct native_alarm a = {.name="Morning", .hour=7, .weekdays=127,
        .enabled=1, .snooze_minutes=9, .volume=50};
    assert(!native_alarm_add(&s,a));
    assert(!native_alarm_add(&s,a));
    native_alarm_tick(&s,0,25200,0);
    assert(!native_alarm_next(&s));
    native_alarm_tick(&s,1,25200,0);
    assert(native_alarm_next(&s)==&s.items[0]);
    s.items[0].state=ALARM_RINGING;
    assert(!native_alarm_next(&s));
    native_alarm_snooze(&s.items[0],0);
    assert(native_alarm_next(&s)==&s.items[1]);
    s.items[1].state=ALARM_IDLE;
    native_alarm_tick(&s,1,25200,539);
    assert(!native_alarm_next(&s));
    native_alarm_tick(&s,0,0,540);
    assert(native_alarm_next(&s)==&s.items[0]);
    free(s.items);
    s=(struct native_alarms){.next_id=1}; a.weekdays=0;
    assert(!native_alarm_add(&s,a));
    native_alarm_tick(&s,1,25200,0);
    assert(!s.items[0].enabled && native_alarm_next(&s)==&s.items[0]);
    s.items[0].state=ALARM_RINGING;
    native_alarm_snooze(&s.items[0],0);
    native_alarm_tick(&s,0,0,540);
    assert(native_alarm_next(&s)==&s.items[0]);
    s.items[0].state=ALARM_IDLE;
    native_alarm_tick(&s,1,86400+25200,600);
    assert(!native_alarm_next(&s));
    free(s.items);
    s=(struct native_alarms){.next_id=1,.pause_until_day=3}; a.weekdays=127;
    assert(!native_alarm_add(&s,a));
    native_alarm_tick(&s,1,2*86400+25200,0);
    assert(!native_alarm_next(&s)&&s.items[0].enabled);
    native_alarm_tick(&s,1,3*86400+25200,0);
    assert(native_alarm_next(&s)==&s.items[0]);
    free(s.items);
    return 0;
}
