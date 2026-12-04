#define _GNU_SOURCE
#include "cube.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
void wake_property(const char *name,int value){(void)name;(void)value;}
static void write_mac(const char *path,const char *mac){FILE *f=fopen(path,"w");assert(f);fprintf(f,"%s\n",mac);fclose(f);}
static void check(const char *wifi,const char *eth,const char *want){
    pid_t p=fork();assert(p>=0);
    if(!p){
        if(wifi)write_mac("wlan0/address",wifi);
        if(eth)write_mac("eth0/address",eth);
        assert(!strcmp(cube_mac(),want));
        if(*want){write_mac("wlan0/address","10:20:30:40:50:60");assert(!strcmp(cube_mac(),want));}
        else{write_mac("eth0/address","12:34:56:78:9a:bc");assert(!strcmp(cube_mac(),"12:34:56:78:9a:bc"));}
        _exit(0);
    }
    int status;assert(waitpid(p,&status,0)==p);assert(WIFEXITED(status)&&WEXITSTATUS(status)==0);
    unlink("wlan0/address");unlink("eth0/address");
}
int main(void){
    char dir[]="/tmp/cube-identity-XXXXXX";assert(mkdtemp(dir));assert(!chdir(dir));assert(!mkdir("wlan0",0700));assert(!mkdir("eth0",0700));
    check(NULL,"12:34:56:78:9A:BC","12:34:56:78:9a:bc");
    check("10:20:30:40:50:60","12:34:56:78:9a:bc","10:20:30:40:50:60");
    check("00:00:00:00:00:00","12:34:56:78:9a:bc","12:34:56:78:9a:bc");
    check("not-a-mac","12:34:56:78:9a:bc","12:34:56:78:9a:bc");
    check("ff:ff:ff:ff:ff:ff","12:34:56:78:9a:bc","12:34:56:78:9a:bc");
    check(NULL,NULL,"");
    rmdir("wlan0");rmdir("eth0");assert(!chdir("/"));rmdir(dir);
    puts("PASS: Ethernet fallback, Wi-Fi preference, validation, retry and stable process identity");
}
