/* Study-only opt-in policy test, run as root, without seccomp or a UID drop: a
 * refusal here must come from SELinux. Only reads a disposable fixture. No
 * properties, enforcement switches or production files are written. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

static int bad;
static int context(const char *which, const char *value) {
    char path[80]; snprintf(path,sizeof path,"/proc/self/attr/%s",which);
    int f=open(path,O_WRONLY|O_CLOEXEC); if(f<0)return -1;
    int n=write(f,value,strlen(value)), e=errno; close(f); errno=e;
    return n==(int)strlen(value)?0:-1;
}
static void check(const char *name,int ok) { dprintf(2,"%s %s\n",ok?"PASS":"FAIL",name);bad+=!ok; }
static int denied(int r) { int e=errno; if(r>=0)close(r); return r<0&&(e==EACCES||e==EPERM); }
static void child(int plugin,int data,int sock,const char *fixture) {
    const char *ctx=plugin?"u:r:hassmic_plugin:s0":"u:r:hassmic:s0";
    if(context("current",ctx)) { perror("domain transition");_exit(100); }
    check("cannot return to Magisk",context("current","u:r:magisk:s0")<0&&(errno==EACCES||errno==EPERM));
    if(plugin) {
        check("cannot open enforcement switch for writing",denied(open("/sys/fs/selinux/enforce",O_WRONLY)));
        char b[4];check("broker-provided read-only file works",read(data,b,4)==4&&!memcmp(b,"test",4));
        check("broker control socket works",send(sock,"ok",2,MSG_NOSIGNAL)==2);
        check("cannot open files itself",denied(open(fixture,O_RDONLY)));
        check("cannot create network sockets",denied(socket(AF_INET,SOCK_STREAM,0)));
        check("cannot create Unix sockets",denied(socket(AF_UNIX,SOCK_STREAM,0)));
        check("cannot open binder",denied(open("/dev/binder",O_RDWR)));
    } else {
        int f=open(fixture,O_RDONLY);check("Assist can read its files",f>=0);if(f>=0)close(f);
        f=socket(AF_INET,SOCK_STREAM,0);check("Assist can create network sockets",f>=0);if(f>=0)close(f);
        check("Assist cannot enter plugin domain",context("current","u:r:hassmic_plugin:s0")<0&&(errno==EACCES||errno==EPERM));
        const char target[]="u:object_r:system_file:s0";
        check("Assist cannot relabel files as system files",fsetxattr(data,"security.selinux",target,sizeof target,0)<0&&(errno==EACCES||errno==EPERM));
    }
    _exit(bad?1:0);
}
int main(int argc,char **argv) {
    if(argc!=3||strcmp(argv[1],"--run")||getuid()!=0) { fprintf(stderr,"usage (root): %s --run READ_ONLY_FIXTURE\n",argv[0]);return 2; }
    int data=open(argv[2],O_RDONLY),s[2],status;
    if(data<0)return 2;
    /* Same socket label as the real broker, without giving a plugin permission
     * to the launcher's Magisk sockets. */
    if(context("sockcreate","u:r:hassmic:s0")||socketpair(AF_UNIX,SOCK_SEQPACKET,0,s)||context("sockcreate",""))return 2;
    for(int p=0;p<2;p++) {
        pid_t pid=fork();if(pid<0)return 2;if(!pid)child(p,data,s[1],argv[2]);
        if(waitpid(pid,&status,0)!=pid||!WIFEXITED(status)||WEXITSTATUS(status))bad++;
    }
    char b[2];check("broker receives plugin message",recv(s[0],b,2,MSG_DONTWAIT)==2&&!memcmp(b,"ok",2));
    fprintf(stderr,"policy probe: %s (root, no seccomp)\n",bad?"FAILED":"PASS");return bad?1:0;
}
