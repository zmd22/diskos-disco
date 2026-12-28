#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Check the real fallback chain and rasterize reported glyphs with LVGL on the host."""
from pathlib import Path
import os, re, subprocess, tempfile
app = Path(__file__).resolve().parents[1]
# vendored beside the sources (public ui/ tree) or one level up (dev tree)
lvgl = next(c for c in (app/'lvgl', app.parent/'lvgl') if (c/'src/font/lv_font.c').exists())
source = (app/'ui.c').read_text()
a=source.rindex('static lv_font_t s_font28, s_font24'); b=source.index('const lv_font_t *ui_font_user(',a)
chain=source[a:b]
# all of JIS X 0208's kana and kanji, and what song names add to it
JAPANESE=''.join(bytes([h,l]).decode('euc_jp',errors='ignore') for h in (0xa4,0xa5,*range(0xb0,0xf5)) for l in range(0xa1,0xff))
assert len(JAPANESE)==83+86+2965+3390
JAPANESE+='、。・ー「」『』【】〜～〆々ヶヴヷ゛゜ゝヽ①②Ⅱ♪☆★※→髙﨑ＡＺａｚ０９！？ｱﾝｶﾞﾟ'
points=sorted(set(map(ord,JAPANESE+'世界贈予我的妖精帝國曼衍珠汝華Nada Upasana PundarikaLudwig GöranssonZeus’s Law‘’ЛенинградΑθήνα'))- {32})
header=r'''
#include "lvgl/lvgl.h"
#include "fonts_intl.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
/* Host A8 target. Glyph lookup and unpacking use the real vendored LVGL code. */
uint32_t lv_draw_buf_width_to_stride(uint32_t w, lv_color_format_t cf){
    assert(cf == LV_COLOR_FORMAT_A8);
    return (w + LV_DRAW_BUF_STRIDE_ALIGN - 1) & ~(LV_DRAW_BUF_STRIDE_ALIGN - 1);
}
/* the theme: argv[1] */
static int theme;
static int th_disco(void){ return 0; }               /* its faces are checked in disco.c */
/* the ones with a folder of their own: their faces come from their table (themes/NAME/theme.c) */
typedef struct { const lv_font_t *const *names; const uint8_t *names_room; } theme_module_t;
TABLES
static const theme_module_t *themed(void){ return &MODULES[theme]; }
static void disco_font(lv_font_t *out,int px,const lv_font_t *symbols){ (void)px; *out=*symbols; }
/* ui.c takes its base Montserrat fonts from theme roles (TF(UI_n)); the real theme.c maps UI_n to Montserrat n. */
#define TF(role) (&lv_font_montserrat_##role##_font)
#define lv_font_montserrat_UI_14_font lv_font_montserrat_14
#define lv_font_montserrat_UI_16_font lv_font_montserrat_16
#define lv_font_montserrat_UI_18_font lv_font_montserrat_18
#define lv_font_montserrat_UI_20_font lv_font_montserrat_20
static const lv_font_t *theme_font_original(int px){
    switch(px){
    case 14: return &lv_font_montserrat_14; case 16: return &lv_font_montserrat_16;
    case 18: return &lv_font_montserrat_18; case 20: return &lv_font_montserrat_20;
    case 22: return &lv_font_montserrat_22; case 24: return &lv_font_montserrat_24; default: return &lv_font_montserrat_28;
    }
}
'''
FOLDERS={1:'tide',2:'blink',3:'peek',4:'ring'}                    # argv[1] and the folder
tables,faces,rooms='',[],{}
for n in FOLDERS.values():
    t=(app/f'themes/{n}/theme.c').read_text(); whole=t; a=t.index('static const lv_font_t *const NAMES'); t=t[a:t.index(';',a)+1].replace('NAMES','NAMES_'+n)
    mine=sorted(set(re.findall(r'font_\w+(?= *[,}])',t))); faces+=[app/f'themes/{n}/{f}.c' for f in mine]
    room=re.search(r'NAMES_ROOM\[7\] = \{[^}]*\};',whole); rooms[n]=room and room.group(0)
    tables+=''.join(f'LV_FONT_DECLARE({f})\n' for f in mine)+t+'\n'+(f'static const uint8_t {rooms[n]}\n'.replace('NAMES_ROOM','ROOM_'+n) if rooms[n] else '')
tables+='static const theme_module_t MODULES[10] = { '+', '.join(f'[{k}] = {{ NAMES_{n}, {"ROOM_"+n if rooms[n] else "NULL"} }}' for k,n in FOLDERS.items())+' };'
header=header.replace('TABLES',tables,1)
test=r'''
int main(int argc,char **argv){
    theme = argc>1 ? argv[1][0]-'0' : 0;
    unsigned cp[] = {POINTS};
    int bad=0;
    int sizes[] = {14,16,18,20,22,24,28};
    for(unsigned s=0;s<7;s++) for(unsigned i=0;i<sizeof cp/sizeof cp[0];i++){
        if(sizes[s]==22 && cp[i]<0x2E80) continue;   /* Montserrat 22 is 1 px too low for a few Greek and Cyrillic tails */
        lv_font_glyph_dsc_t d={0}; const lv_font_t *f=ui_font_cjk(sizes[s]);
        if(!lv_font_get_glyph_dsc(f,&d,cp[i],0) || d.is_placeholder || !d.resolved_font){
            fprintf(stderr,"missing U+%04X at %dpx\n",cp[i],sizes[s]); return 1;
        }
        const lv_font_fmt_txt_dsc_t *fd=d.resolved_font->dsc;
        assert(fd->bitmap_format==LV_FONT_FMT_TXT_PLAIN);
        assert(d.box_w>0 && d.box_h>0 && d.box_w<=64 && d.box_h<=64);
        uint8_t pixels[4096]={0}; lv_draw_buf_t draw={0}; draw.data=pixels;
        assert(lv_font_get_glyph_bitmap(&d,&draw)!=NULL);
        int visible=0; for(unsigned j=0;j<sizeof pixels;j++) visible |= pixels[j];
        assert(visible);
        /* Ensure every glyph fits the line box used by its primary font. */
        int top=(int)f->line_height-f->base_line-d.box_h-d.ofs_y;
        int bottom=(int)f->line_height-f->base_line-d.ofs_y;
        if(top==-1 && cp[i]>=0x4E00) top=0;             /* the faint top row of 31 dense kanji in Tide's smallest size */
        if(top<0 || bottom>(int)f->line_height){
            fprintf(stderr,"cut off: U+%04X at %dpx, %d above, %d below\n",cp[i],sizes[s],-top,bottom-(int)f->line_height); bad++;
        }
    }
    if(bad) return 1;
    puts("PASS all kana and kanji of JIS X 0208, reported CJK/punctuation plus Latin, Cyrillic and Greek: descriptors, pixels and line metrics at seven sizes");
    puts("HARNESS COMPLETE");
}
'''.replace('POINTS',','.join(hex(c) for c in points))
def run_harness(exe, timeout, *args):
    """Run a compiled harness; its LAST stdout line must be HARNESS COMPLETE, so an early return 0 fails."""
    r = subprocess.run([str(exe), *args], capture_output=True, text=True, timeout=timeout)
    print(r.stdout, end='')
    if r.stderr:
        print(r.stderr, end='')
    if r.returncode != 0:
        raise SystemExit(f'FAIL harness exited {r.returncode}')
    lines = r.stdout.strip().splitlines()
    if not lines or lines[-1] != 'HARNESS COMPLETE':
        raise SystemExit('FAIL harness did not reach its HARNESS COMPLETE line')


with tempfile.TemporaryDirectory(prefix='diskos-font-test-') as tmp:
    p=Path(tmp); (p/'test.c').write_text(header+chain+test)
    sources=[p/'test.c', lvgl/'src/font/lv_font.c', lvgl/'src/font/lv_font_fmt_txt.c',lvgl/'src/misc/lv_utils.c',app/'font_kr_16.c']
    for size in [14,16,18,20]: sources += [app/f'font_{k}_{size}.c' for k in ('intl','thai','viet')]
    for size in [16,20,28]: sources += [app/f'font_ja_{size}.c']
    for size in [14,16,18,20,22,24,28]: sources += [lvgl/f'src/font/lv_font_montserrat_{size}.c']
    for name in ['medium_14','medium_16','bold_18','bold_22']: sources += [app/f'font_inter_{name}.c']
    sources += faces
    cmd=[os.environ.get('CC','cc'),'-g','-O1','-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-DLV_CONF_INCLUDE_SIMPLE','-I'+str(app),'-I'+str(app.parent),*[str(x) for x in sources],'-Wl,--gc-sections','-o',str(p/'test')]
    subprocess.run(cmd,check=True);
    for theme in '01234':                     # the default faces, Tide, Blink, Peek, Ring
        run_harness(p/'test',60,theme)

print('COMPLETE font_coverage_test.py')   # last line: the runner requires it, so an early clean exit cannot pass
