#define _POSIX_C_SOURCE 200809L
#include "../src/hassmic/native_reminder_store.h"
#include <assert.h>
int main(void){
    char path[]="/tmp/hassmic-reminder-test-XXXXXX";
    int fd=mkstemp(path);assert(fd>=0);close(fd);
    struct native_reminder a={.id=4,.text="Check the oven",.hour=7,.minute=30,.enabled=1,.target_day=21000,.last_day=21000,.state=REMINDER_PLAYING};
    struct native_reminders s={.items=&a,.count=1,.next_id=8,.pause_until_day=21002},t={0};
    assert(!native_reminders_save(&s,path));
    assert(!native_reminders_load(&t,path));
    assert(t.count==1&&t.next_id==8&&t.pause_until_day==21002);
    assert(t.items[0].state==REMINDER_DUE&&t.items[0].target_day==21000&&t.items[0].last_day==21000);
    assert(!strcmp(t.items[0].text,a.text));
    FILE *f=fopen(path,"w");assert(f);fputs("HMR1 broken",f);fclose(f);
    assert(native_reminders_load(&t,path)<0&&t.count==1&&t.items[0].id==4);
    free(t.items);unlink(path);return 0;
}
