#ifndef HASSMIC_NATIVE_REMINDER_MANAGE_H
#define HASSMIC_NATIVE_REMINDER_MANAGE_H
#include "native_reminder_runtime.h"
/* Commands: put ID H M MASK ENABLED DAY TEXT; in MINUTES TEXT;
 * delete ID; enable ID 0|1; pause DAYS; resume.
 * DAY is a local civil day since 1970-01-01, or 0 for next occurrence.
 * Caller supplies synchronized local civil seconds, or -1 if unavailable. */
static inline int reminder_manage(struct reminder_runtime *r,const char *body,int64_t local){
    struct native_reminders next;
    if(reminder_runtime_copy(r,&next))return -1;
    int rc=-1,pos=0;unsigned days=0,enabled=0;uint64_t id=0;
    int64_t today=local<0?-1:local/86400;
    struct native_reminder a={.last_day=-1};
    if(!strcmp(body,"resume"))next.pause_until_day=0;
    else if(sscanf(body,"pause %u%n",&days,&pos)==1&&pos&&!body[pos]&&days>=1&&days<=365&&today>=0)
        next.pause_until_day=today+days;
    else if(sscanf(body,"delete %" SCNu64 "%n",&id,&pos)==1&&pos&&!body[pos]&&id){
        size_t i=0;while(i<next.count&&next.items[i].id!=id)i++;
        if(i==next.count||next.items[i].state==REMINDER_PLAYING)goto done;
        memmove(next.items+i,next.items+i+1,(next.count-i-1)*sizeof *next.items);next.count--;
    }else if(sscanf(body,"enable %" SCNu64 " %u%n",&id,&enabled,&pos)==2&&pos&&!body[pos]&&id&&enabled<=1){
        size_t i=0;while(i<next.count&&next.items[i].id!=id)i++;
        if(i==next.count||next.items[i].state==REMINDER_PLAYING)goto done;
        struct native_reminder *old=&next.items[i];
        if(enabled&&!old->enabled&&!old->weekdays&&(today<0||old->target_day<today||
            (old->target_day==today&&(int64_t)(old->hour*60+old->minute)<local%86400/60)))goto done;
        old->enabled=enabled;if(!enabled)old->state=REMINDER_IDLE;
    }else{
        pos=0;unsigned minutes=0;
        if(sscanf(body,"in %u %n",&minutes,&pos)==1&&pos&&minutes>=1&&minutes<=525600&&local>=0){
            int64_t target=local/60+minutes;
            a.target_day=target/1440;a.hour=(unsigned)(target%1440/60);a.minute=(unsigned)(target%60);a.enabled=1;id=0;
        }else{
            pos=0;
            if(sscanf(body,"put %" SCNu64 " %u %u %u %u %" SCNd64 " %n",&id,&a.hour,&a.minute,&a.weekdays,&a.enabled,&a.target_day,&pos)!=6||!pos)goto done;
        }
        const char *msg=body+pos;
        if(!*msg||strlen(msg)>=sizeof a.text||strpbrk(msg,"\r\n\t"))goto done;
        strcpy(a.text,msg);
        if(a.hour>23||a.minute>59||a.weekdays>127||a.enabled>1||a.target_day<0||a.target_day>4000000)goto done;
        if(a.weekdays)a.target_day=0;
        else if(!a.target_day){
            if(today<0)goto done;
            a.target_day=today+(local%86400/60>(int64_t)(a.hour*60+a.minute));
        }
        size_t i=0;while(i<next.count&&next.items[i].id!=id)i++;
        if(id){
            if(i==next.count||next.items[i].state==REMINDER_PLAYING)goto done;
            const struct native_reminder *old=&next.items[i];
            if(a.hour==old->hour&&a.minute==old->minute&&a.weekdays==old->weekdays&&a.target_day==old->target_day){
                a.last_day=old->last_day;
                if(a.enabled&&old->enabled)a.state=old->state;
            }
        }else{
            if(next.count>=128||next.next_id==UINT64_MAX)goto done;
            a.id=next.next_id++;
            struct native_reminder *items=realloc(next.items,(next.count+1)*sizeof *items);
            if(!items)goto done;
            next.items=items;i=next.count++;
        }
        if(id)a.id=id;
        if(!native_reminder_valid(&a))goto done;
        if(!a.weekdays&&a.enabled&&a.state==REMINDER_IDLE&&
           (today<0||a.target_day<today||(a.target_day==today&&(int64_t)(a.hour*60+a.minute)<local%86400/60)))goto done;
        next.items[i]=a;
    }
    rc=reminder_runtime_commit(r,&next);
done:
    free(next.items);return rc;
}
#endif
