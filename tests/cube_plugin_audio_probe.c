/* On-device, silent plugin/Sendspin stream probe; never opens the microphone.
 * Link with audio_cube.c and statefile.c. Run only against an idle Cube helper. */
#include "audio.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
void wake_property(const char *name,int value){(void)name;(void)value;}
int main(int argc,char **argv){
    if(argc!=2||strcmp(argv[1],"--run")){fputs("Use --run on an idle Cube helper\n",stderr);return 2;}
    short silence[480]={0};int ok=0;
    if(music_open(48000,1)||plug_open(48000,1))goto done;
    for(int i=0;i<20;i++)if(music_write(silence,sizeof silence)||plug_write(silence,sizeof silence))goto done;
    long long before=plug_queued_us();usleep(250000);long long after=plug_queued_us();
    if(before<=0||after>=before)goto done;
    plug_close();
    for(int i=0;i<20;i++)if(music_write(silence,sizeof silence))goto done;
    ok=1;printf("PASS: plugin queue drained (%lld -> %lld us); Sendspin stream survives plugin close\n",before,after);
done:
    plug_close();music_close();return ok?0:1;
}
