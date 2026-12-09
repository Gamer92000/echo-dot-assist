#ifndef HASSMIC_NATIVE_REMINDER_STORE_H
#define HASSMIC_NATIVE_REMINDER_STORE_H
#include "native_reminder.h"
#include "native_alarm_store.h"
/* Separate versioned file. A playing reminder is restored as due, so a
 * restart during speech can repeat delivery rather than silently lose it. */
static inline int native_reminders_save(const struct native_reminders *s,const char *path){
    if(!s->next_id || s->count>128 || s->pause_until_day<0 || s->pause_until_day>4000000)return -1;
    size_t n=strlen(path);
    if(n>SIZE_MAX-12)return -1;
    char *tmp=malloc(n+12),*dir=strdup(path);
    if(!tmp||!dir){free(tmp);free(dir);return -1;}
    char *slash=strrchr(dir,'/');
    if(slash){if(slash==dir)slash[1]=0;else *slash=0;}else strcpy(dir,".");
    int parent=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);free(dir);
    if(parent<0){free(tmp);return -1;}
    snprintf(tmp,n+12,"%s.XXXXXX",path);
    int fd=mkstemp(tmp);
    if(fd<0){close(parent);free(tmp);return -1;}
    FILE *f=fdopen(fd,"w");
    if(!f){close(fd);unlink(tmp);close(parent);free(tmp);return -1;}
    int bad=fprintf(f,"HMR1 %" PRIu64 " %zu %" PRId64 "\n",s->next_id,s->count,s->pause_until_day)<0;
    for(size_t i=0;!bad&&i<s->count;i++){
        const struct native_reminder *a=&s->items[i];
        bad=!native_reminder_valid(a)||a->id>=s->next_id||a->target_day>4000000||a->state>REMINDER_PLAYING;
        for(size_t j=0;j<i;j++)if(s->items[j].id==a->id)bad=1;
        if(!bad)bad=fprintf(f,"%" PRIu64 " %u %u %u %u %" PRId64 " %" PRId64 " %u ",
            a->id,a->hour,a->minute,a->weekdays,a->enabled,a->target_day,a->last_day,(unsigned)(a->state!=REMINDER_IDLE))<0 ||
            alarm_hex_write(f,a->text)||fputc('\n',f)==EOF;
    }
    if(fflush(f)||fsync(fd))bad=1;
    if(fclose(f))bad=1;
    if(!bad&&rename(tmp,path))bad=1;
    if(bad)unlink(tmp);
    int uncertain=0;
    if(!bad){int rc;do{rc=fsync(parent);}while(rc<0&&errno==EINTR);uncertain=rc<0;}
    close(parent);free(tmp);return bad?-1:uncertain?1:0;
}
static inline int native_reminders_load(struct native_reminders *s,const char *path){
    FILE *f=fopen(path,"r");if(!f)return errno==ENOENT?1:-1;
    struct native_reminders t={0};
    size_t count=0;char line[768],encoded[512],extra;
    int bad=!fgets(line,sizeof line,f)||
        sscanf(line,"HMR1 %" SCNu64 " %zu %" SCNd64 " %c",&t.next_id,&count,&t.pause_until_day,&extra)!=3||
        !t.next_id||count>128||t.pause_until_day<0||t.pause_until_day>4000000;
    if(!bad&&count){t.items=calloc(count,sizeof *t.items);if(!t.items)bad=1;}
    for(size_t i=0;!bad&&i<count;i++){
        struct native_reminder *a=&t.items[i];unsigned pending=0;
        if(!fgets(line,sizeof line,f)||
            sscanf(line,"%" SCNu64 " %u %u %u %u %" SCNd64 " %" SCNd64 " %u %511s %c",
                &a->id,&a->hour,&a->minute,&a->weekdays,&a->enabled,&a->target_day,&a->last_day,&pending,encoded,&extra)!=9||
            pending>1||a->id>=t.next_id||a->target_day>4000000||
            alarm_hex_read(encoded,a->text,sizeof a->text)||!native_reminder_valid(a)){bad=1;break;}
        for(size_t j=0;j<i;j++)if(t.items[j].id==a->id)bad=1;
        a->state=pending?REMINDER_DUE:REMINDER_IDLE;
        t.count++;
    }
    if(fgetc(f)!=EOF||ferror(f))bad=1;
    fclose(f);
    if(bad){free(t.items);return -1;}
    free(s->items);*s=t;return 0;
}
#endif
