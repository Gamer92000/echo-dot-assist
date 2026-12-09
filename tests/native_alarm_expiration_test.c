#include "../src/hassmic/native_alarm.h"
#include <assert.h>
int main(void){
 struct native_alarm a={.hour=7,.minute=30,.enabled=1,.target_day=10,.last_day=-1};
 struct native_alarms s={.items=&a,.count=1};
 native_alarm_tick(&s,1,11*86400+450*60,0);
 assert(!a.enabled && a.state==ALARM_IDLE);
 a.enabled=1;a.last_day=-1;a.target_day=12;
 native_alarm_tick(&s,1,12*86400+451*60,0);
 assert(!a.enabled && a.state==ALARM_IDLE);
 a.enabled=1;a.last_day=-1;a.target_day=13;
 native_alarm_tick(&s,1,13*86400+450*60,0);
 assert(!a.enabled && a.state==ALARM_QUEUED);
 return 0;
}
