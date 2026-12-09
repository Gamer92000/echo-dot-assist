#define _POSIX_C_SOURCE 200809L
#include "../src/hassmic/native_alarm_store.h"
#include <assert.h>
int main(void){
    char path[]="/tmp/hassmic-alarm-test-XXXXXX";
    int fd=mkstemp(path);assert(fd>=0);close(fd);
    struct native_alarms s={.next_id=1},t={.next_id=1};
    struct native_alarm a={.name="Morning alarm",.sound="echo_alarm",.hour=7,
        .weekdays=127,.enabled=1,.snooze_minutes=9,.volume=50};
    assert(!native_alarm_add(&s,a));
    assert(!native_alarm_add(&s,a));
    s.count--; /* delete highest allocated ID */
    s.items[0].last_day=42;
    s.pause_until_day=50;
    assert(!native_alarms_save(&s,path));
    char orphan[128]; snprintf(orphan,sizeof orphan,"%s.Ab12Cd",path);
    FILE *f=fopen(orphan,"w");assert(f);fputs("interrupted",f);fclose(f);
    native_alarms_cleanup(path);assert(access(orphan,F_OK)<0);
    assert(!native_alarms_load(&t,path));
    assert(t.count==1&&t.next_id==3&&t.items[0].last_day==42&&t.pause_until_day==50);
    assert(!strcmp(t.items[0].name,a.name));
    assert(!native_alarm_add(&t,a)&&t.items[1].id==3);
    free(s.items);free(t.items);unlink(path);return 0;
}
