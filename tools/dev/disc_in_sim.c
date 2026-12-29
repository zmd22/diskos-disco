// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 diskOS contributors
/* The simulator's screen, touch and card for the Disc's own build (tools/disco sim start --disc). That one is static, so sim/shim.c can't be
 * preloaded: the same replacements are linked in with --wrap instead. */
#define _GNU_SOURCE
#include <asm/ioctl.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/ioctl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
static int fbfd=-1,tfd[8],nt;
int __real_open(const char*,int,...);FILE*__real_fopen(const char*,const char*);int __real_ioctl(int,int,...);
static const char*map(const char*p,char*b){const char*s=getenv("SIM");if(!s)return p;
 if(!strcmp(p,"/dev/fb0"))sprintf(b,"%s/fb",s);else if(!strcmp(p,"/dev/input/event1"))sprintf(b,"%s/touch%d",s,nt?1:0);
 else if(!strncmp(p,"/sys/class/backlight/backlight/",31))sprintf(b,"%s/bl/%s",s,p+31);
 else if(!strncmp(p,"/sys/class/power_supply/cw221X-bat/",35))sprintf(b,"%s/bat/%s",s,p+35);
 else if(!strcmp(p,"/proc/mounts"))sprintf(b,"%s/mounts",s);else return p;return b;}
int __wrap_open(const char*p,int fl,...){va_list a;va_start(a,fl);int m=va_arg(a,int);va_end(a);char b[512];const char*q=map(p,b);
 if(strstr(p,"event1"))fl=(fl&~O_ACCMODE)|O_RDWR;int fd=__real_open(q,fl,m);
 if(!strcmp(p,"/dev/fb0")&&fd>=0)fbfd=fd;if(strstr(p,"/dev/input/event1")&&fd>=0&&nt<8)tfd[nt++]=fd;return fd;}
FILE*__wrap_fopen(const char*p,const char*m){char b[512];return __real_fopen(map(p,b),m);}
int __wrap_ioctl(int fd,int r,...){va_list a;va_start(a,r);void*p=va_arg(a,void*);va_end(a);
 if(fd==fbfd){if(r==(int)FBIOGET_VSCREENINFO){struct fb_var_screeninfo*v=p;memset(v,0,sizeof*v);v->xres=v->yres=v->xres_virtual=v->yres_virtual=360;v->bits_per_pixel=32;return 0;}
  if(r==(int)FBIOGET_FSCREENINFO){struct fb_fix_screeninfo*f=p;memset(f,0,sizeof*f);f->smem_len=360*360*4;f->line_length=1440;return 0;}return 0;}
 for(int i=0;i<nt;i++)if(tfd[i]==fd){if(_IOC_NR(r)>=0x40&&_IOC_NR(r)<0x80&&_IOC_TYPE(r)=='E'){struct input_absinfo*ab=p;memset(ab,0,sizeof*ab);ab->maximum=359;return 0;}memset(p,0,_IOC_SIZE(r));return 0;}
 return __real_ioctl(fd,r,p);}
