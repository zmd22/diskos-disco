#!/usr/bin/env python3
"""Starting programs from the interface (command_spawn.c) and the lock that keeps a second interface away (ui_instance.c)."""
from pathlib import Path
import subprocess,tempfile
app=Path(__file__).resolve().parents[1]
command_test=r'''
#include "command_spawn.h"
#include <assert.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <fcntl.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include "ui_instance.h"
static int run(char *const *argv){pid_t p;if(command_spawn(&p,argv)!=0)return -1;int st;assert(waitpid(p,&st,0)==p);return WIFEXITED(st)?WEXITSTATUS(st):-1;}
int main(int argc,char **argv){
 if(argc>1 && argv[1][0]=='c')return ui_instance_acquire()?1:0;
 assert(ui_instance_acquire());
 pid_t p=fork();assert(p>=0);if(!p){execl(argv[0],argv[0],"child",NULL);_exit(99);}int status;assert(waitpid(p,&status,0)==p);assert(WIFEXITED(status)&&WEXITSTATUS(status)==0);
 puts("PASS: independent second UI cannot acquire lifetime lock");
 char *ok[]={"/bin/sh","-c","exit 0",NULL};assert(run(ok)==0);
 char *bad[]={"/bin/sh","-c","exit 7",NULL};assert(run(bad)==7);
 char *missing[]={"/no/such/command",NULL};assert(run(missing)!=0);
 int fd=open("/dev/null",O_RDONLY);assert(fd>=3);int high=fcntl(fd,F_DUPFD,300);assert(high>=300);
 char text[160];snprintf(text,sizeof text,"test ! -e /proc/self/fd/%d && test ! -e /proc/self/fd/%d",fd,high);
 char *closed[]={"/bin/sh","-c",text,NULL};assert(run(closed)==0);
 close(fd);close(high);puts("PASS: spawn success and failure, low/high descriptor cleanup");
}
'''
with tempfile.TemporaryDirectory(prefix='disco-spawn-') as td:
 t=Path(td);(t/'commands.c').write_text(command_test)
 subprocess.run(['gcc','-D_GNU_SOURCE','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(app),'-DUI_INSTANCE_LOCK="'+str(t/'instance.lock')+'"',str(t/'commands.c'),str(app/'command_spawn.c'),str(app/'ui_instance.c'),'-o',str(t/'commands')],check=True)
 subprocess.run([str(t/'commands')],check=True)
