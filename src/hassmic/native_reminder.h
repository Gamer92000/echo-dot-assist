#ifndef HASSMIC_NATIVE_REMINDER_H
#define HASSMIC_NATIVE_REMINDER_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* Independent reminder scheduling. Delivery is acknowledged only after audio
 * finishes; the caller must persist transitions before dispatching playback. */
enum reminder_state { REMINDER_IDLE, REMINDER_DUE, REMINDER_PLAYING };
struct native_reminder {
    uint64_t id;
    char text[256];
    unsigned hour, minute, weekdays, enabled;
    int64_t target_day, last_day;
    enum reminder_state state;
};
struct native_reminders {
    struct native_reminder *items;
    size_t count;
    uint64_t next_id;
    int64_t pause_until_day;
};
static inline int native_reminder_valid(const struct native_reminder *r) {
    return r->id && r->text[0] && memchr(r->text,0,sizeof r->text) &&
        r->hour<24 && r->minute<60 && r->weekdays<=127 && r->enabled<=1 &&
        r->last_day>=-1 && r->target_day>=0 &&
        (r->weekdays || r->target_day>0);
}
static inline void native_reminders_tick(struct native_reminders *s,int valid,int64_t local) {
    if(!valid || local<0)return;
    int64_t day=local/86400;
    unsigned minute=(unsigned)(local%86400/60);
    for(size_t i=0;i<s->count;i++){
        struct native_reminder *r=&s->items[i];
        if(!r->enabled || r->state!=REMINDER_IDLE)continue;
        unsigned due=r->hour*60+r->minute;
        if(!r->weekdays && (day>r->target_day || (day==r->target_day && minute>due))){
            r->enabled=0;continue;
        }
        if(day<s->pause_until_day || day<=r->last_day || minute!=due)continue;
        if(r->weekdays ? !(r->weekdays&(1u<<((day+4)%7))) : day!=r->target_day)continue;
        r->last_day=day;r->state=REMINDER_DUE;
    }
}
static inline struct native_reminder *native_reminder_next(struct native_reminders *s){
    for(size_t i=0;i<s->count;i++)if(s->items[i].state==REMINDER_PLAYING)return NULL;
    for(size_t i=0;i<s->count;i++)if(s->items[i].state==REMINDER_DUE)return &s->items[i];
    return NULL;
}
/* Returns 1 when a delivered one-shot should be removed transactionally.
 * Failed delivery remains queued for an explicit retry, not a tight loop. */
static inline int native_reminder_complete(struct native_reminder *r,int delivered){
    if(r->state!=REMINDER_PLAYING)return 0;
    r->state=delivered?REMINDER_IDLE:REMINDER_DUE;
    if(delivered && !r->weekdays){r->enabled=0;return 1;}
    return 0;
}
#endif
