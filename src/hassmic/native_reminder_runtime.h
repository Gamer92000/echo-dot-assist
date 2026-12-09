#ifndef HASSMIC_NATIVE_REMINDER_RUNTIME_H
#define HASSMIC_NATIVE_REMINDER_RUNTIME_H
#include "native_reminder_store.h"
/* All calls serialized by the owning runtime lock. */
struct reminder_runtime {
    struct native_reminders schedule;
    char path[512];
    int loaded;
};
static inline int reminder_runtime_load(struct reminder_runtime *r,const char *dir){
    if(r->loaded)return r->loaded==1?0:-1;
    if(snprintf(r->path,sizeof r->path,"%s/native-reminders",dir)>=(int)sizeof r->path)return -1;
    r->schedule.next_id=1;
    if(native_reminders_load(&r->schedule,r->path)<0){r->loaded=-1;return -1;}
    r->loaded=1;native_alarms_cleanup(r->path);return 0;
}
static inline int reminder_runtime_commit(struct reminder_runtime *r,struct native_reminders *next){
    int rc=native_reminders_save(next,r->path);
    if(rc<0)return -1;
    free(r->schedule.items);r->schedule=*next;next->items=NULL;
    if(rc>0)fprintf(stderr,"native reminders: directory sync uncertain\n");
    return 0;
}
static inline int reminder_runtime_copy(struct reminder_runtime *r,struct native_reminders *next){
    if(r->loaded!=1)return -1;
    *next=r->schedule;next->items=NULL;
    if(next->count){next->items=malloc(next->count*sizeof *next->items);
        if(!next->items)return -1;
        memcpy(next->items,r->schedule.items,next->count*sizeof *next->items);}
    return 0;
}
static inline int reminder_runtime_tick(struct reminder_runtime *r,int valid,int64_t local){
    if(!valid||r->loaded!=1||!r->schedule.count)return 0;
    struct native_reminders next;
    if(reminder_runtime_copy(r,&next))return -1;
    native_reminders_tick(&next,valid,local);
    int changed=memcmp(next.items,r->schedule.items,next.count*sizeof *next.items)!=0;
    int rc=changed?reminder_runtime_commit(r,&next):0;
    free(next.items);return rc;
}
/* Claim only after the due transition was persisted. A crash restores DUE. */
static inline int reminder_runtime_claim(struct reminder_runtime *r,struct native_reminder *out){
    if(r->loaded!=1)return -1;
    struct native_reminder *a=native_reminder_next(&r->schedule);
    if(!a)return 0;
    a->state=REMINDER_PLAYING;*out=*a;return 1;
}
static inline int reminder_runtime_finish(struct reminder_runtime *r,uint64_t id,int delivered){
    struct native_reminders next;
    if(reminder_runtime_copy(r,&next))return -1;
    size_t i=0;while(i<next.count&&next.items[i].id!=id)i++;
    if(i==next.count||next.items[i].state!=REMINDER_PLAYING){free(next.items);return -1;}
    if(!delivered){r->schedule.items[i].state=REMINDER_DUE;free(next.items);return 0;}
    int remove=native_reminder_complete(&next.items[i],1);
    if(remove){memmove(next.items+i,next.items+i+1,(next.count-i-1)*sizeof *next.items);next.count--;}
    int rc=reminder_runtime_commit(r,&next);free(next.items);
    return rc;
}
#endif
