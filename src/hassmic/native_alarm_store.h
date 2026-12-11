#ifndef HASSMIC_NATIVE_ALARM_STORE_H
#define HASSMIC_NATIVE_ALARM_STORE_H
#include "native_alarm.h"
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <inttypes.h>
#include <fcntl.h>
#include <dirent.h>

/* Remove only our legacy mkstemp files, never promote an interrupted write. */
static inline void native_alarms_cleanup(const char *path) {
    char *dir=strdup(path); if(!dir)return;
    char *slash=strrchr(dir,'/'); const char *base=strrchr(path,'/');
    base=base?base+1:path;
    if(slash){if(slash==dir)slash[1]=0;else *slash=0;}else strcpy(dir,".");
    DIR *d=opendir(dir); if(d){
        struct dirent *e; size_t n=strlen(base);
        while((e=readdir(d))){const char *p=e->d_name;
            if(!strncmp(p,base,n)&&p[n]=='.'&&strlen(p+n+1)==6&&
                strspn(p+n+1,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")==6)
                unlinkat(dirfd(d),p,0);
        }
        closedir(d);
    }
    free(dir);
}

/* Versioned text format; runtime monotonic deadlines are deliberately
 * not restored across process restarts. Names and sounds are hex encoded. */
static inline int alarm_hex_write(FILE *f,const char *s) {
    for (;*s;s++) if(fprintf(f,"%02x",(unsigned char)*s)<0)return -1;
    return 0;
}
static inline int alarm_hex_read(const char *s,char *out,size_t cap) {
    size_t n=strlen(s);
    if(n%2 || n/2>=cap)return -1;
    for(size_t i=0;i<n;i+=2){
        unsigned v=0;
        for(size_t j=i;j<i+2;j++){
            unsigned c=(unsigned char)s[j];
            if(c>='0'&&c<='9')c-='0';
            else if(c>='a'&&c<='f')c=c-'a'+10;
            else return -1;
            v=v*16+c;
        }
        if(!v)return -1;
        out[i/2]=(char)v;
    }
    out[n/2]=0;
    return 0;
}
static inline int native_alarms_save(const struct native_alarms *s,const char *path) {
    size_t n=strlen(path);
    if(n>SIZE_MAX-12)return -1;
    char *tmp=malloc(n+12), *dir=strdup(path);
    if(!tmp||!dir){free(tmp);free(dir);return -1;}
    char *slash=strrchr(dir,'/');
    if(slash){if(slash==dir)slash[1]=0;else *slash=0;}else strcpy(dir,".");
    int parent=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    free(dir);
    if(parent<0){free(tmp);return -1;}
    snprintf(tmp,n+12,"%s.XXXXXX",path);
    int fd=mkstemp(tmp);
    if(fd<0){close(parent);free(tmp);return -1;}
    FILE *f=fdopen(fd,"w");
    if(!f){close(fd);unlink(tmp);close(parent);free(tmp);return -1;}
    int bad=fprintf(f,"HMA3 %" PRIu64 " %zu %" PRId64 "\n",s->next_id,s->count,s->pause_until_day)<0;
    for(size_t i=0;!bad&&i<s->count;i++){
        const struct native_alarm *a=&s->items[i];
        bad=fprintf(f,"%" PRIu64 " %u %u %u %u %u %u %" PRId64 " %" PRId64 " ",
            a->id,a->hour,a->minute,a->weekdays,a->enabled,
            a->snooze_minutes,a->volume,a->last_day,a->target_day)<0 ||
            alarm_hex_write(f,a->name) || fputc(' ',f)==EOF ||
            (*a->sound?alarm_hex_write(f,a->sound):fputc('-',f)==EOF) ||
            fputc('\n',f)==EOF;
    }
    if(fflush(f)||fsync(fd))bad=1;
    if(fclose(f))bad=1;
    if(!bad&&rename(tmp,path))bad=1;
    if(bad)unlink(tmp);
    /* A failed directory sync after rename is not a rollback: the new file
     * is visible, but its survival across power loss is uncertain. */
    int uncertain=0;
    if(!bad){int rc; do {rc=fsync(parent);}while(rc<0&&errno==EINTR); uncertain=rc<0;}
    close(parent);
    free(tmp);
    return bad?-1:uncertain?1:0;
}
static inline int native_alarms_load(struct native_alarms *s,const char *path) {
    FILE *f=fopen(path,"r");
    if(!f)return errno==ENOENT?1:-1;
    struct native_alarms t={0};
    size_t count=0;
    char line[512],name[96],sound[96],extra;
    int bad=!fgets(line,sizeof line,f);
    int v3=!bad && !strncmp(line,"HMA3 ",5);
    bad=bad || (sscanf(line,"HMA3 %" SCNu64 " %zu %" SCNd64 " %c",&t.next_id,&count,&t.pause_until_day,&extra)!=3 &&
         sscanf(line,"HMA2 %" SCNu64 " %zu %" SCNd64 " %c",&t.next_id,&count,&t.pause_until_day,&extra)!=3 &&
         sscanf(line,"HMA1 %" SCNu64 " %zu %c",&t.next_id,&count,&extra)!=2) ||
        t.pause_until_day<0 || t.pause_until_day>4000000 ||
        !t.next_id || count>SIZE_MAX/sizeof *t.items;
    for(size_t i=0;!bad&&i<count;i++){
        struct native_alarm a={0};
        if(!fgets(line,sizeof line,f) ||
            (v3 ? sscanf(line,"%" SCNu64 " %u %u %u %u %u %u %" SCNd64 " %" SCNd64 " %95s %95s %c",
                &a.id,&a.hour,&a.minute,&a.weekdays,&a.enabled,&a.snooze_minutes,
                &a.volume,&a.last_day,&a.target_day,name,sound,&extra)!=11 :
            sscanf(line,"%" SCNu64 " %u %u %u %u %u %u %" SCNd64 " %95s %95s %c",
                &a.id,&a.hour,&a.minute,&a.weekdays,&a.enabled,&a.snooze_minutes,
                &a.volume,&a.last_day,name,sound,&extra)!=10) || a.target_day<0 || a.target_day>4000000 ||
            !a.id || a.id>=t.next_id || a.last_day < -1 ||
            alarm_hex_read(name,a.name,sizeof a.name) ||
            (strcmp(sound,"-")&&alarm_hex_read(sound,a.sound,sizeof a.sound)) ||
            !native_alarm_valid(&a)){bad=1;break;}
        for(size_t j=0;j<t.count;j++)if(t.items[j].id==a.id)bad=1;
        if(bad)break;
        void *p=realloc(t.items,(t.count+1)*sizeof a);
        if(!p){bad=1;break;}
        t.items=p;t.items[t.count++]=a;
    }
    if(fgetc(f)!=EOF||ferror(f))bad=1;
    fclose(f);
    if(bad){free(t.items);return -1;}
    free(s->items);*s=t;return 0;
}
#endif
