/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screenmgr.h"
#include "simple_theme.h"
#include "screens.h"
#include "theme.h"
#include "theme_kit.h"
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include "textutil.h"
#include "zune_dial.h"
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <errno.h>


/* Weather via wttr.in (auto-geolocates by IP). Fetched on a detached thread so
 * the blocking wget never stalls the UI; the result is picked up on the main
 * thread by weather_poll() (LVGL is not thread-safe). */

/* FontAwesome 4 weather glyphs (UTF-8), rendered via font_weather16 fallback. */
#define WI_SUN   "\xEF\x86\x85"   /* f185 sun-o      */
#define WI_MOON  "\xEF\x86\x86"   /* f186 moon-o     */
#define WI_CLOUD "\xEF\x83\x82"   /* f0c2 cloud      */
#define WI_RAIN  "\xEF\x83\xA9"   /* f0e9 umbrella   */
#define WI_BOLT  "\xEF\x83\xA7"   /* f0e7 bolt       */
#define WI_SNOW  "\xEF\x8B\x9C"   /* f2dc snowflake-o*/

static char g_wbuf[160];
static char g_loc[160];               /* percent-encoded location (set on main thread).
                                       * config VLEN caps weather_loc at ~47 bytes raw, so
                                       * worst-case %-encoding (47*3=141) fits with margin. */
/* worker->main handoff is guarded by a mutex (volatile gives no cross-thread memory
 * ordering; on the dual-core X2000 the main thread could otherwise observe g_wready
 * before the g_wbuf writes are visible). */
static pthread_mutex_t g_wx_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_wready = 0;     /* a fresh result is waiting          (guarded) */
static int g_inflight = 0;   /* a fetch thread is running          (guarded) */
static int g_have = 0;       /* got weather at least once          (main thread only) */
static uint32_t g_last = 0;  /* tick of last fetch start           (main thread only) */
static int g_fails = 0;       /* failed fetches in a row before the first success (main thread only) */
static int g_wfail = 0;      /* last fetch returned no usable data (guarded) */
static int g_wgen = 0;       /* bumps when the location changes    (main thread only) */
static int g_wjobgen = 0;    /* g_wgen the in-flight fetch serves  (main thread only) */

/* percent-encode into a URL-safe AND shell-safe form (only [A-Za-z0-9-_.~] + %XX),
 * so g_loc can never break out of the single-quoted wget command. */
static void wx_urlenc(const char *s, char *out, int cap)
{
    static const char *hex = "0123456789ABCDEF";
    int o = 0;
    for (; *s && o < cap - 4; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' || c == ',')
            out[o++] = (char)c;
        else {
            out[o++] = '%';
            out[o++] = hex[c>>4];
            out[o++] = hex[c&15];
        }
    }
    out[o] = 0;
}

static void *weather_thread(void *arg)
{
    (void)arg;
    int fail = 1;    /* result of this fetch, published under the lock at the end */
    char result[160] = {0};   /* built here; copied into g_wbuf UNDER the lock at publish (no torn reads) */
    char line[256] = {0};
    char cmd[320];   /* fits "wget ... 'https://wttr.in/<g_loc≤141>?format=...' ..." */
    if (g_loc[0])
        snprintf(cmd, sizeof cmd, "wget -qO- -T 8 'https://wttr.in/%s?format=%%t~%%C~%%l' 2>/dev/null", g_loc);
    else
        snprintf(cmd, sizeof cmd, "wget -qO- -T 8 'https://wttr.in/?format=%%t~%%C~%%l' 2>/dev/null");
    FILE *f = popen(cmd, "r");
    if (f) {
        if (!fgets(line, sizeof line, f)) line[0] = 0;
        pclose(f);
    }
    else fprintf(stderr, "weather popen failed: %s\n", strerror(errno));
    if (line[0] && strchr(line, '~')) {
        char temp[32] = {0}, cond[128] = {0};
        char *t1 = strchr(line, '~');
        int tl = t1 - line;
        if (tl > 31) tl = 31;
        memcpy(temp, line, tl);
        temp[tl] = 0;
        char *c = t1 + 1;
        char *t2 = strchr(c, '~');
        int full = t2 ? (int)(t2 - c) : (int)strlen(c);
        while (full > 0 && (c[full-1] == '\n' || c[full-1] == '\r')) full--;
        /* lowercase the full condition phrase for icon matching */
        char low[128];
        int li = 0;
        for (int i = 0; i < full && li < 127; i++) {
            char ch = c[i];
            if (ch >= 'A' && ch <= 'Z') ch += 32;
            low[li++] = ch;
        }
        low[li] = 0;
        const char *ic = WI_CLOUD;
        if      (strstr(low, "thunder") || strstr(low, "storm"))                       ic = WI_BOLT;
        else if (strstr(low, "snow") || strstr(low, "sleet") || strstr(low, "blizzard") ||
                 strstr(low, "ice"))                                                  ic = WI_SNOW;
        else if (strstr(low, "rain") || strstr(low, "shower") || strstr(low, "drizzle")) ic = WI_RAIN;
        else if (strstr(low, "fog") || strstr(low, "mist") || strstr(low, "haze") ||
                 strstr(low, "cloud") || strstr(low, "overcast"))                      ic = WI_CLOUD;
        else if (strstr(low, "sun") || strstr(low, "clear"))                           ic = WI_SUN;
        /* display condition = first phrase (cut at comma) */
        int cl = full;
        char *comma = memchr(c, ',', cl);
        if (comma) cl = (int)(comma - c);
        if (cl > 120) cl = 120;
        memcpy(cond, c, cl);
        cond[cl] = 0;
        char *tp = temp;
        if (*tp == '+') tp++;   /* drop leading + on positive temps */
        text_format(result, sizeof result, "%s  %s  %s", ic, tp, cond);   /* into local; g_wbuf write is under the lock */
        {
            size_t n = strlen(result);                    /* the service can pad the condition: trailing blanks would
                                                         * count in the centred label's width and push it off centre */
            while (n && (result[n - 1] == ' ' || result[n - 1] == '\t' || result[n - 1] == '\r' || result[n - 1] == '\n')) result[--n] = 0;
        }
        fail = 0;
    }
    if (fail) fprintf(stderr, "weather: no usable data (resp='%.48s')\n", line);
    /* publish atomically: the lock release/acquire pairs with weather_poll so the
     * g_wbuf writes above are guaranteed visible once it observes g_wready. */
    pthread_mutex_lock(&g_wx_mu);
    if (!fail) memcpy(g_wbuf, result, sizeof g_wbuf);   /* g_wbuf written only under the lock */
    g_wfail = fail;
    g_wready = 1;
    g_inflight = 0;
    pthread_mutex_unlock(&g_wx_mu);
    return NULL;
}


/* ---- forecast (for the dial) ----------------------------------------------------------------------------
 * wttr.in's JSON (?format=j1): the current condition, today's high/low, and 3-hourly slots for three days.
 * Fetched only when the Weather screen opens (and at most every 10 min), in its own thread, so the passive
 * home/saver weather costs nothing extra. Temperatures follow the units of the classic reading (C or F). */
typedef struct {
    int day, hour, t, code;
} fslot_t;
typedef struct {
    int ok, use_f, cur_t, cur_code, hi, lo, n;
    char loc[48], cond[40];
    fslot_t s[24];
} fc_t;
static pthread_mutex_t g_fc_mu = PTHREAD_MUTEX_INITIALIZER;
static fc_t g_fc, g_fc_pub;
static int g_fc_inflight, g_fc_ready, g_fc_have;
static int g_fc_jobgen;              /* g_wgen the running forecast fetch serves (main thread only) */
static uint32_t g_fc_last;
static char g_floc[160];

/* the value of "key":"value" (or "key":number) inside obj[0..end) */
static int jval(const char *obj, const char *end, const char *key, char *out, int cap) {
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = obj;
    size_t pl = strlen(pat);
    for (;;) {
        p = memmem(p, (size_t)(end - p), pat, pl);
        if (!p) return 0;
        const char *q = p + pl;
        while (q < end && (*q == ' ' || *q == ':')) q++;
        if (q >= end) return 0;
        int n = 0;
        if (*q == '"') {
            q++;
            while (q < end && *q != '"' && n < cap - 1) {
                if (*q == '\\' && q + 1 < end) q++;
                out[n++] = *q++;
            }
        }
        else {
            while (q < end && *q != ',' && *q != '}' && *q != ']' && n < cap - 1) out[n++] = *q++;
        }
        out[n] = 0;
        return n > 0;
    }
}
static int jint(const char *obj, const char *end, const char *key, int *out) {
    char b[24];
    if (!jval(obj, end, key, b, sizeof b)) return 0;
    char *e;
    long v = strtol(b, &e, 10);
    if (e == b) return 0;
    *out = (int)v;
    return 1;
}
/* the next top-level {...} at or after p (strings skipped); returns its start and sets *end past the closing brace */
static const char *jnext_obj(const char *p, const char *lim, const char **end) {
    while (p < lim && *p != '{') {
        if (*p == ']') return NULL;
        p++;
    }
    if (p >= lim) return NULL;
    int depth = 0, instr = 0;
    const char *q = p;
    for (; q < lim; q++) {
        if (instr) {
            if (*q == '\\') q++;
            else if (*q == '"') instr = 0;
            continue;
        }
        if (*q == '"') instr = 1;
        else if (*q == '{') depth++;
        else if (*q == '}') {
            if (--depth == 0) {
                *end = q + 1;
                return p;
            }
        }
    }
    return NULL;
}
/* "key":[ ... ] : pointer just after the '[' , or NULL */
static const char *jarray(const char *obj, const char *end, const char *key) {
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = memmem(obj, (size_t)(end - obj), pat, strlen(pat));
    if (!p) return NULL;
    p += strlen(pat);
    while (p < end && *p != '[') p++;
    return p < end ? p + 1 : NULL;
}
#ifndef WX_TEST
static
#endif
int wx_parse_j1(const char *js, fc_t *o, int use_f) {
    memset(o, 0, sizeof *o);
    o->use_f = use_f;
    const char *end = js + strlen(js);
    const char *tk = use_f ? "temp_F" : "temp_C";
    const char *cur = jarray(js, end, "current_condition"), *ce;
    if (!cur || !(cur = jnext_obj(cur, end, &ce))) return 0;
    if (!jint(cur, ce, tk, &o->cur_t)) return 0;
    jint(cur, ce, "weatherCode", &o->cur_code);
    const char *area = jarray(js, end, "nearest_area"), *ae;
    if (area && (area = jnext_obj(area, end, &ae))) {
        const char *an = jarray(area, ae, "areaName"), *ne;
        if (an && (an = jnext_obj(an, ae, &ne))) jval(an, ne, "value", o->loc, sizeof o->loc);
    }
    const char *days = jarray(js, end, "weather"), *de;
    for (int d = 0; days && d < 3 && (days = jnext_obj(days, end, &de)); d++, days = de) {
        if (d == 0) {
            jint(days, de, use_f ? "maxtempF" : "maxtempC", &o->hi);
            jint(days, de, use_f ? "mintempF" : "mintempC", &o->lo);
        }
        const char *hr = jarray(days, de, "hourly"), *he;
        for (; hr && o->n < 24 && (hr = jnext_obj(hr, de, &he)); hr = he) {
            fslot_t *s = &o->s[o->n];
            int tm = 0;
            if (!jint(hr, he, "time", &tm) || !jint(hr, he, use_f ? "tempF" : "tempC", &s->t)) continue;
            jint(hr, he, "weatherCode", &s->code);
            s->day = d;
            s->hour = tm / 100;
            o->n++;
        }
    }
    o->ok = o->n > 0;
    return o->ok;
}
static void *forecast_thread(void *arg) {
    int use_f = (int)(intptr_t)arg;
    char cmd[320];
    snprintf(cmd, sizeof cmd, "wget -qO- -T 10 'https://wttr.in/%s?format=j1' 2>/dev/null", g_floc);
    static char buf[48 * 1024];
    size_t n = 0;                   /* one fetch at a time: g_fc_inflight */
    FILE *f = popen(cmd, "r");
    if (f) {
        size_t r;
        while (n < sizeof buf - 1 && (r = fread(buf + n, 1, sizeof buf - 1 - n, f)) > 0) n += r;
        pclose(f);
    }
    buf[n] = 0;
    fc_t fc;
    int ok = n > 0 && wx_parse_j1(buf, &fc, use_f);
    pthread_mutex_lock(&g_fc_mu);
    if (ok) g_fc_pub = fc;
    g_fc_ready = ok ? 1 : 2;
    g_fc_inflight = 0;                 /* 1 = new data, 2 = failed */
    pthread_mutex_unlock(&g_fc_mu);
    return NULL;
}
static void forecast_fetch_async(void) {
    if (g_fc_have && lv_tick_elaps(g_fc_last) < 600000u) return;   /* fresh enough */
    int go = 0;
    pthread_mutex_lock(&g_fc_mu);
    if (!g_fc_inflight) {
        g_fc_inflight = 1;
        g_fc_ready = 0;
        go = 1;
    }
    pthread_mutex_unlock(&g_fc_mu);
    if (!go) return;
    wx_urlenc(simple_cfg_get_str("weather_loc", ""), g_floc, sizeof g_floc);   /* main thread: cfg isn't thread-safe */
    int use_f = 0;
    pthread_mutex_lock(&g_wx_mu);
    use_f = strstr(g_wbuf, "\xC2\xB0" "F") != NULL;
    pthread_mutex_unlock(&g_wx_mu);
    g_fc_jobgen = g_wgen;
    g_fc_last = lv_tick_get();
    pthread_t th;
    if (pthread_create(&th, NULL, forecast_thread, (void *)(intptr_t)use_f) == 0) pthread_detach(th);
    else {
        pthread_mutex_lock(&g_fc_mu);
        g_fc_inflight = 0;
        g_fc_ready = 2;
        pthread_mutex_unlock(&g_fc_mu);
    }
}

void weather_fetch_async(void)
{
    int go = 0;
    pthread_mutex_lock(&g_wx_mu);
    if (!g_inflight) {
        g_inflight = 1;
        g_wready = 0;
        go = 1;
    }   /* claim slot + drop any stale unconsumed result */
    pthread_mutex_unlock(&g_wx_mu);
    if (!go) return;
    g_wjobgen = g_wgen;   /* this fetch serves the current location generation */
    /* read the configured location on the main thread (cfg is not thread-safe);
     * percent-encode it so it's URL-safe AND can't break out of the single-quoted
     * wget command. Empty => wttr.in auto-geolocates by IP. Set before pthread_create,
     * whose barrier publishes it to the worker. */
    wx_urlenc(simple_cfg_get_str("weather_loc", ""), g_loc, sizeof g_loc);
    g_last = lv_tick_get();
    pthread_t th;
    if (pthread_create(&th, NULL, weather_thread, NULL) == 0) pthread_detach(th);
    else {   /* no worker -> publish a failure so the app shows "unavailable", not a stuck "Fetching..." */
        pthread_mutex_lock(&g_wx_mu);
        g_inflight = 0;
        g_wfail = 1;
        g_wready = 1;
        pthread_mutex_unlock(&g_wx_mu);
    }
}

/* Main-thread tick: apply a finished fetch, and retry every 20s until the first
 * success (covers WiFi coming up after boot), then refresh every 10 min. */
static void weather_app_refresh(void);   /* fwd */

/* Enable/disable passive weather (home + screensaver display + the background fetch). Called from
 * Settings. Off = no wget, no display (battery); on = force a refetch on the next poll. */
void weather_set_enabled(int on)
{
    if (on) {
        g_last = 0;
        g_fails = 0;
    }
    else    {
        home_set_weather("");
        saver_set_weather("");
    }
}
/* the screensaver has just been built: the last reading, if there is one */
void weather_republish(void) {
    char w[sizeof g_wbuf];
    pthread_mutex_lock(&g_wx_mu);
    snprintf(w, sizeof w, "%s", g_wbuf);
    pthread_mutex_unlock(&g_wx_mu);
    if (g_have && simple_cfg_get_int("weather_on", 1)) saver_set_weather(w);
}

void weather_poll(lv_timer_t *t)
{
    (void)t;
    {   /* a finished forecast (only ever fetched while the Weather screen is open) */
        int r = 0;
        pthread_mutex_lock(&g_fc_mu);
        if (g_fc_ready) {
            r = g_fc_ready;
            g_fc_ready = 0;
            if (g_fc_jobgen != g_wgen) r = 3;                  /* for the place before: ask again */
            else if (r == 1) {
                g_fc = g_fc_pub;
                g_fc_have = 1;
            }
        }
        pthread_mutex_unlock(&g_fc_mu);
        if (r == 3) forecast_fetch_async();
        if (r) weather_app_refresh();
    }
    if (!simple_cfg_get_int("weather_on", 1)) {
        /* weather off -> no fetch, no display. But DRAIN any in-flight worker result so a fetch that
         * completes while disabled can't flash a stale reading the instant it's re-enabled. */
        pthread_mutex_lock(&g_wx_mu);
        g_wready = 0;
        pthread_mutex_unlock(&g_wx_mu);
        return;
    }
    int ready = 0, fail = 0, inflight;
    pthread_mutex_lock(&g_wx_mu);
    if (g_wready) {
        g_wready = 0;
        ready = 1;
        fail = g_wfail;
    }
    inflight = g_inflight;
    pthread_mutex_unlock(&g_wx_mu);
    if (ready) {
        if (g_wjobgen != g_wgen) {
            /* result is for a since-changed location -> discard + refetch the current one now */
            g_last = 0;
        } else if (fail) {
            if (!g_have && g_fails < 3) g_fails++;
        } else if (!fail) {        /* keep last-good on failure; only update on success.
                                    * g_wbuf safe here: worker set g_inflight=0 under the same
                                    * lock and the next fetch only starts below, after this use. */
            g_have = 1;
            g_fails = 0;
            home_set_weather(g_wbuf);
            saver_set_weather(g_wbuf);
            if (screen_current() == SCR_WEATHER) forecast_fetch_async();   /* Wi-Fi came back while it is open */
        }
        weather_app_refresh();     /* shows data, or "Weather unavailable" if none yet */
    }
    uint32_t now = lv_tick_get();
    /* Before the first reading: try after 20 s, then back off to 1 and 5 minutes while fetches keep failing
     * (wrong place name, no internet behind the Wi-Fi). Without Wi-Fi nothing is tried, so a reading follows
     * within seconds of Wi-Fi coming up. */
    static const uint32_t RETRY[4] = { 20000u, 20000u, 60000u, 300000u };
    uint32_t interval = g_have ? 600000u : RETRY[g_fails];
    if (!ui_net_up()) return;
    if (!inflight && (now - g_last) > interval) weather_fetch_async();
}

/* ---- the Weather screen -----------------------------------------------------------------------------------
 * One layout for every theme: the theme's own header, the place, a large picture with the temperature, the condition with
 * today's high and low, then the next six forecast hours over a temperature line. The theme gives it its colours (TC),
 * faces (TF) and header; the pictures are computed at the size they are shown, in pixels where the theme's type is
 * pixels, so nothing here belongs to a single theme. */
#define WX_N 6                    /* forecast hours shown */
#define WX_STEP 46                /* between two hours: the outer ones stay inside the glass */
#define WX_BIG 68
#define WX_SMALL 26
#define WX_LINE_W (WX_STEP * (WX_N - 1) + 16)
#define WX_LINE_H 32
enum { WK_NONE, WK_SUN, WK_MOON, WK_PARTLY, WK_PARTLY_NIGHT, WK_CLOUD, WK_FOG, WK_RAIN, WK_SNOW, WK_BOLT };
/* two masks, coloured when drawn, so a theme that changes its colours while running needs nothing from here */
typedef struct {
    int kind, size;
    uint8_t *px[2];
    lv_image_dsc_t dsc[2];
} wx_pic_t;
static uint8_t g_big_px[2][WX_BIG * WX_BIG], g_small_px[WX_N][2][WX_SMALL * WX_SMALL], g_line_px[WX_LINE_W * WX_LINE_H];
static wx_pic_t g_pic[WX_N + 1];                                     /* 0 = now, then the hours */
static lv_image_dsc_t g_line_dsc;
static lv_obj_t *g_wx_big, *g_wx_temp, *g_wx_cond, *g_wx_loc, *g_wx_hl, *g_wx_hint, *g_wx_line;
static lv_obj_t *g_wx_hour[WX_N], *g_wx_small[WX_N], *g_wx_deg[WX_N];

void weather_app_open(void) {
    screen_need(SCR_WEATHER);
    forecast_fetch_async();
    weather_app_refresh();
    screen_show(SCR_WEATHER);
}

/* wttr.in weather codes -> picture */
static int wx_kind(int code, int night) {
    switch (code) {
        case 113:
            return night ? WK_MOON : WK_SUN;
        case 116:
            return night ? WK_PARTLY_NIGHT : WK_PARTLY;
        case 143:
        case 248:
        case 260:
            return WK_FOG;
        case 200:
        case 386:
        case 389:
        case 392:
        case 395:
            return WK_BOLT;
        case 179:
        case 182:
        case 185:
        case 227:
        case 230:
        case 317:
        case 320:
        case 323:
        case 326:
        case 329:
        case 332:
        case 335:
        case 338:
        case 350:
        case 362:
        case 365:
        case 368:
        case 371:
        case 374:
        case 377:
            return WK_SNOW;
        case 176:
        case 263:
        case 266:
        case 281:
        case 284:
        case 293:
        case 296:
        case 299:
        case 302:
        case 305:
        case 308:
        case 311:
        case 314:
        case 353:
        case 356:
        case 359:
            return WK_RAIN;
        default:
            return WK_CLOUD;
    }
}
/* the same from the reading Home shows, which has its glyph and the condition in words */
static int wx_kind_text(const char *glyph, const char *cond, int night) {
    if (strstr(cond, "artly")) return night ? WK_PARTLY_NIGHT : WK_PARTLY;
    if (strstr(cond, "og") || strstr(cond, "ist") || strstr(cond, "aze")) return WK_FOG;
    if (!strncmp(glyph, WI_SUN, 3)) return night ? WK_MOON : WK_SUN;
    if (!strncmp(glyph, WI_RAIN, 3)) return WK_RAIN;
    if (!strncmp(glyph, WI_BOLT, 3)) return WK_BOLT;
    if (!strncmp(glyph, WI_SNOW, 3)) return WK_SNOW;
    return WK_CLOUD;
}

static int wx_pixels(void) {                                 /* the theme's type is made of pixels: so are the pictures */
    return th_null() || th_classic();
}

/* ---- the pictures: distances to simple shapes on a 24 x 24 grid ---- */
static float sd_circle(float x, float y, float cx, float cy, float r) {
    return sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r;
}
static float sd_seg(float x, float y, float ax, float ay, float bx, float by, float r) {
    float dx = bx - ax, dy = by - ay, t = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return sd_circle(x, y, ax + t * dx, ay + t * dy, r);
}
static float sd_sun(float x, float y, float cx, float cy, float s) {
    float d = sd_circle(x, y, cx, cy, 4.6f * s);
    static const float RX[8] = { 1, .707f, 0, -.707f, -1, -.707f, 0, .707f }, RY[8] = { 0, .707f, 1, .707f, 0, -.707f, -1, -.707f };
    for (int i = 0; i < 8; i++)
        d = fminf(d, sd_seg(x, y, cx + RX[i] * 7.7f * s, cy + RY[i] * 7.7f * s, cx + RX[i] * 10.3f * s, cy + RY[i] * 10.3f * s, .95f * s));
    return d;
}
static float sd_moon(float x, float y, float cx, float cy, float s) {
    return fmaxf(sd_circle(x, y, cx, cy, 8.4f * s), -sd_circle(x, y, cx + 4.6f * s, cy - 3.4f * s, 7.2f * s));
}
static float sd_cloud(float x, float y, float dy) {          /* 2 to 22 wide, 5 to 19 high */
    y -= dy;
    float d = fminf(sd_circle(x, y, 6.6f, 14.4f, 4.6f), sd_circle(x, y, 11.6f, 11.2f, 6.2f));
    d = fminf(d, sd_circle(x, y, 17.7f, 14.7f, 4.3f));
    return fminf(d, sd_seg(x, y, 6.6f, 16.0f, 17.7f, 16.0f, 3.0f));
}
/* d[0]: what falls or shines, d[1]: the cloud */
static void wx_shape(int kind, float x, float y, float d[2]) {
    d[0] = d[1] = 99;
    switch (kind) {
        case WK_SUN:
            d[0] = sd_sun(x, y, 12, 12, 1);
            break;
        case WK_MOON:
            d[0] = sd_moon(x, y, 12, 12, 1.1f);
            break;
        case WK_PARTLY:
        case WK_PARTLY_NIGHT:
            d[1] = sd_cloud(x * 1.18f - .1f, y * 1.18f - .1f, 6.6f) / 1.18f;
            d[0] = kind == WK_PARTLY ? sd_sun(x, y, 15.4f, 8.4f, .8f) : sd_moon(x, y, 15.6f, 8.2f, .82f);
            d[0] = fmaxf(d[0], 1.5f - d[1]);                                     /* a gap where the cloud is in front */
            break;
        case WK_CLOUD:
            d[1] = sd_cloud(x, y, 0);
            break;
        case WK_FOG:
            d[1] = fminf(sd_cloud(x, y, -3.6f), fminf(sd_seg(x, y, 4, 18.6f, 20, 18.6f, .95f), sd_seg(x, y, 7, 22, 17, 22, .95f)));
            break;
        case WK_RAIN:
            d[1] = sd_cloud(x, y, -3.6f);
            for (int i = 0; i < 3; i++) d[0] = fminf(d[0], sd_seg(x, y, 7.6f + i * 5, 18.4f, (wx_pixels() ? 7.6f : 6.2f) + i * 5, 22, 1.0f));
            break;
        case WK_SNOW:
            d[1] = sd_cloud(x, y, -3.6f);
            for (int i = 0; i < 3; i++) d[0] = fminf(d[0], sd_circle(x, y, 7 + i * 5, i == 1 ? 21.6f : 19, 1.35f));
            break;
        case WK_BOLT:
            d[0] = fminf(sd_seg(x, y, 13.2f, 12.4f, 10, 17.4f, 1.0f), fminf(sd_seg(x, y, 10, 17.4f, 14, 17.4f, 1.0f), sd_seg(x, y, 14, 17.4f, 11.2f, 22, 1.0f)));
            d[1] = fmaxf(sd_cloud(x, y, -3.6f), 1.4f - d[0]);
            break;
        default:
            break;
    }
}
static uint8_t wx_cover(float d, float px) {                 /* how much of a pixel is inside, d on the grid, px pixels per unit */
    float a = .5f - d * px;
    return a <= 0 ? 0 : a >= 1 ? 255 : (uint8_t)(a * 255);
}
static void wx_mask(lv_image_dsc_t *dsc, uint8_t *px, int w, int h) {
    lv_image_cache_drop(dsc);
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_A8;
    dsc->header.w = dsc->header.stride = (uint32_t)w;
    dsc->header.h = (uint32_t)h;
    dsc->data = px;
    dsc->data_size = (uint32_t)(w * h);
}
static void wx_pic_set(lv_obj_t *o, int i, int kind) {
    wx_pic_t *p = &g_pic[i];
    if (p->kind == kind) return;
    p->kind = kind;
    int n = p->size, cell = wx_pixels() ? (n >= 48 ? 4 : 2) : 1;
    float k = (float)n / 24;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float d[2];
        wx_shape(kind, (x / cell * cell + cell * .5f) / k, (y / cell * cell + cell * .5f) / k, d);
        for (int l = 0; l < 2; l++) p->px[l][y * n + x] = cell > 1 ? (d[l] < 0 ? 255 : 0) : wx_cover(d[l], k);
    }
    for (int l = 0; l < 2; l++) wx_mask(&p->dsc[l], p->px[l], n, n);
    lv_obj_invalidate(o);
}
static void wx_blit(lv_event_t *e, const lv_image_dsc_t *src, lv_color_t col) {
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = src;
    d.recolor = col;
    d.recolor_opa = LV_OPA_COVER;
    d.opa = lv_obj_get_style_opa_recursive(lv_event_get_target_obj(e), LV_PART_MAIN);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    lv_draw_image(lv_event_get_layer(e), &d, &a);
}
static void wx_pic_draw(lv_event_t *e) {
    const wx_pic_t *p = &g_pic[(int)(intptr_t)lv_event_get_user_data(e)];
    if (p->kind == WK_NONE) return;
    wx_blit(e, &p->dsc[1], TC(TEXT_SECONDARY));
    wx_blit(e, &p->dsc[0], p->kind == WK_RAIN ? TC(WEATHER_RAIN) : p->kind == WK_SNOW ? TC(TEXT_PRIMARY) :
                           p->kind == WK_MOON || p->kind == WK_PARTLY_NIGHT ? TC(WEATHER_MOON) : TC(WEATHER_SUN));
}
static void wx_line_draw(lv_event_t *e) {
    if (g_line_dsc.data) wx_blit(e, &g_line_dsc, TC(ACCENT_PRIMARY));
}
/* the temperatures as one soft line with a dot at each hour; y[] in pixels from the top of the line's box */
static void wx_line_set(const float *y, int n) {
    int cell = wx_pixels() ? 2 : 1;
    memset(g_line_px, 0, sizeof g_line_px);
    for (int py = 0; py < WX_LINE_H; py++) for (int px = 0; px < WX_LINE_W; px++) {
        float x = px / cell * cell + cell * .5f, yy = py / cell * cell + cell * .5f, t = (x - 8) / WX_STEP, d = 99;
        if (t >= 0 && t <= n - 1) {
            int i = t >= n - 1 ? n - 2 : (int)t;
            float f = t - i, dy = y[i + 1] - y[i];
            float at = y[i] + dy * f * f * (3 - 2 * f), slope = dy * 6 * f * (1 - f) / WX_STEP;
            d = fabsf(yy - at) / sqrtf(1 + slope * slope) - 1.1f;
        }
        for (int i = 0; i < n; i++) d = fminf(d, sd_circle(x, yy, 8 + i * WX_STEP, y[i], i ? 3.4f : 4.8f));
        g_line_px[py * WX_LINE_W + px] = cell > 1 ? (d < 0 ? 255 : 0) : wx_cover(d, 1);
    }
    wx_mask(&g_line_dsc, g_line_px, WX_LINE_W, WX_LINE_H);
    lv_obj_invalidate(g_wx_line);
}

static void set_if(lv_obj_t *l, const char *t) {
    if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}
static void show_if(lv_obj_t *o, int on) {
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static int wx_night(int hour) {
    return hour >= 20 || hour < 6;
}
static void weather_app_refresh(void)
{
    if (!g_wx_temp) return;
    char snap[160];
    int wfail;
    pthread_mutex_lock(&g_wx_mu);                     /* the worker can be mid-write: snapshot under the lock */
    snprintf(snap, sizeof snap, "%s", g_wbuf);
    wfail = g_wfail;
    pthread_mutex_unlock(&g_wx_mu);
    fc_t fc;
    int have_fc, fc_state;
    pthread_mutex_lock(&g_fc_mu);
    fc = g_fc;
    have_fc = g_fc_have && g_fc.ok;
    fc_state = g_fc_inflight;
    pthread_mutex_unlock(&g_fc_mu);
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    int net = ui_net_up();
    /* now: "<icon>  <temp>  <condition>", the reading Home shows */
    char temp[32] = "", cond[64] = "";
    int kind = WK_NONE;
    char *t1 = g_have ? strstr(snap, "  ") : NULL, *t2 = t1 ? strstr(t1 + 2, "  ") : NULL;
    if (t2) {
        snprintf(temp, sizeof temp, "%.*s", (int)(t2 - t1 - 2), t1 + 2);
        size_t n = strlen(temp);
        if (n && (temp[n - 1] == 'C' || temp[n - 1] == 'F')) temp[n - 1] = 0;
        snprintf(cond, sizeof cond, "%.60s", t2 + 2);
        kind = wx_kind_text(snap, cond, wx_night(lt.tm_hour));
    }
    else if (have_fc) {                                /* passive weather is off (or late): the forecast has a "now" too */
        static const char *const NAME[] = { [WK_NONE] = "", [WK_SUN] = "Sunny", [WK_MOON] = "Clear", [WK_PARTLY] = "Partly cloudy", [WK_PARTLY_NIGHT] = "Partly cloudy",
            [WK_CLOUD] = "Cloudy", [WK_FOG] = "Fog", [WK_RAIN] = "Rain", [WK_SNOW] = "Snow", [WK_BOLT] = "Thunderstorm" };
        kind = wx_kind(fc.cur_code, wx_night(lt.tm_hour));
        snprintf(temp, sizeof temp, "%d\xC2\xB0", fc.cur_t);
        snprintf(cond, sizeof cond, "%s", NAME[kind]);
    }
    else snprintf(cond, sizeof cond, "%s", !net ? "No Wi-Fi" : wfail ? "Weather unavailable" : "Fetching...");
    show_if(g_wx_big, kind != WK_NONE);
    wx_pic_set(g_wx_big, 0, kind);
    set_if(g_wx_temp, temp[0] ? temp : "--");
    set_if(g_wx_cond, cond);
    const char *l = simple_cfg_get_str("weather_loc", "");
    char b[64];
    snprintf(b, sizeof b, "%.60s", (l && l[0]) ? l : (have_fc && fc.loc[0] ? fc.loc : "Auto (by IP)"));
    set_if(g_wx_loc, b);
    b[0] = 0;
    if (have_fc) snprintf(b, sizeof b, "H %d\xC2\xB0   L %d\xC2\xB0", fc.hi, fc.lo);
    set_if(g_wx_hl, b);
    /* the next 3-hourly slots after "now" (the device's clock) */
    int now_abs = lt.tm_hour * 60 + lt.tm_min, first = 0, n = 0;
    if (have_fc) {
        while (first < fc.n && fc.s[first].day * 1440 + fc.s[first].hour * 60 <= now_abs) first++;
        n = fc.n - first < WX_N ? fc.n - first : WX_N;
    }
    int lo = 999, hi = -999;
    for (int k = 0; k < n; k++) {
        if (fc.s[first + k].t < lo) lo = fc.s[first + k].t;
        if (fc.s[first + k].t > hi) hi = fc.s[first + k].t;
    }
    float y[WX_N] = { 0 }, span = hi - lo < 5 ? 5 : hi - lo;               /* a degree or two is no mountain */
    int h24 = simple_cfg_get_int("time_24h", 1);
    lv_point_t sz;                                                         /* a wide face gets the hour alone */
    lv_text_get_size(&sz, h24 ? "00:00" : "12pm", lv_obj_get_style_text_font(g_wx_hour[0], 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int wide = sz.x > WX_STEP - 6;
    for (int k = 0; k < WX_N; k++) {
        int on = n > 1 && k < n;
        show_if(g_wx_hour[k], on);
        show_if(g_wx_small[k], on);
        show_if(g_wx_deg[k], on);
        if (!on) continue;
        const fslot_t *s = &fc.s[first + k];
        if (h24) snprintf(b, sizeof b, wide ? "%02d" : "%02d:00", s->hour);
        else snprintf(b, sizeof b, wide ? "%d%.1s" : "%d%s", s->hour % 12 ? s->hour % 12 : 12, s->hour < 12 ? "am" : "pm");
        set_if(g_wx_hour[k], b);
        wx_pic_set(g_wx_small[k], k + 1, wx_kind(s->code, wx_night(s->hour)));
        snprintf(b, sizeof b, "%d\xC2\xB0", s->t);
        set_if(g_wx_deg[k], b);
        y[k] = 6 + (WX_LINE_H - 12) * ((hi + lo) * .5f + span * .5f - s->t) / span;
        lv_obj_set_y(g_wx_deg[k], lv_obj_get_y(g_wx_line) + (int)y[k] - 5 - lv_font_get_line_height(lv_obj_get_style_text_font(g_wx_deg[k], 0)));
    }
    show_if(g_wx_line, n > 1);
    if (n > 1) wx_line_set(y, n);
    set_if(g_wx_hint, n > 1 ? "" : fc_state ? "Loading forecast..." : !net ? "Connect to Wi-Fi\nfor the forecast" : "Forecast unavailable");
}
/* host renders only: a fixed reading + forecast (never called on the Disc) */
void weather_demo(void) {
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    pthread_mutex_lock(&g_wx_mu);
    snprintf(g_wbuf, sizeof g_wbuf, "%s  %s\xC2\xB0" "C  %s", WI_SUN, getenv("WX_TEMP") ? getenv("WX_TEMP") : "18", getenv("WX_COND") ? getenv("WX_COND") : "Partly cloudy");
    g_wfail = 0;
    pthread_mutex_unlock(&g_wx_mu);
    g_have = 1;
    static const int CODE[10] = { 113, 116, 116, 119, 176, 176, 113, 113, 116, 119 }, T[10] = { 18, 19, 17, 15, 14, 13, 12, 12, 14, 16 };
    pthread_mutex_lock(&g_fc_mu);
    memset(&g_fc, 0, sizeof g_fc);
    g_fc.ok = 1;
    g_fc.hi = 21;
    g_fc.lo = 11;
    g_fc.n = 10;
    for (int i = 0; i < 10; i++) {
        int h = (lt.tm_hour / 3 + 1 + i) * 3;
        g_fc.s[i].day = h / 24;
        g_fc.s[i].hour = h % 24;
        g_fc.s[i].t = T[i];
        g_fc.s[i].code = getenv("WX_CODE") ? atoi(getenv("WX_CODE")) : CODE[i];
    }
    g_fc_have = 1;
    pthread_mutex_unlock(&g_fc_mu);
    simple_cfg_set_str("weather_loc", getenv("WX_PLACE") ? getenv("WX_PLACE") : "Amsterdam");
    weather_app_refresh();
}
#ifdef WX_TEST
void wx_test_refresh(void) {
    weather_app_refresh();
}
#endif

/* another place ("" = by IP): what is shown belongs to the one before */
static void loc_set(const char *text) {
    simple_cfg_set_str("weather_loc", text);
    g_wgen++;                   /* invalidate any in-flight fetch for the old location */
    g_have = 0;                 /* force a fresh fetch + show "Fetching" */
    g_last = 0;
    g_fails = 0;
    g_fc_have = 0;
    weather_fetch_async();
    forecast_fetch_async();
    weather_app_refresh();
}
static void loc_done(const char *text) {
    if (text) loc_set(text);
}
static void set_loc_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED && lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
    kbinput_open("City / location", simple_cfg_get_str("weather_loc", ""), loc_done);
}

static void loc_tap_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SHORT_CLICKED) set_loc_cb(e);                  /* tap the place: type a city */
    else if (c == LV_EVENT_LONG_PRESSED) {
        loc_set("");
        ui_toast("Location: automatic");
    }   /* hold: by IP */
}
static lv_obj_t *wlabel(lv_obj_t *root, const lv_font_t *f, lv_color_t col, int cx, int y, int w) {
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (w) lv_obj_set_width(l, w);
    lv_obj_align(l, LV_ALIGN_TOP_MID, cx - 180, y);
    if (th_zune()) zune_retype(l);
    kit_keep(l);
    return l;
}
static lv_obj_t *wbox(lv_obj_t *root, int x, int y, int w, int h, lv_event_cb_t draw, int i) {
    lv_obj_t *o = lv_obj_create(root);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    if (draw) lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)i);
    kit_keep(o);
    return o;
}
static void wx_pic_init(int i, int size, uint8_t *a, uint8_t *b) {
    g_pic[i] = (wx_pic_t){ .kind = WK_NONE, .size = size, .px = { a, b } };
}
/* the temperature: the largest face the theme has of its own */
static const lv_font_t *wx_figure(void) {
    const theme_def_t *d = theme_def();
    if (!d || d->font[THEME_FONT_UI_48]) return TF(UI_48);
    return d->font[THEME_FONT_UI_36] ? TF(UI_36) : d->font[THEME_FONT_UI_46] ? TF(UI_46) : TF(UI_48);
}
void weather_app_create(lv_obj_t *root)
{
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    ui_header(root, th_zune() ? "weather" : "Weather");
    int low = th_zune() ? 14 : th_classic() ? 5 : 0, top = low > 10 ? 10 : low;   /* a heading that reaches further down */
    g_wx_loc = wlabel(root, TF(USER_16), TC(TEXT_SECONDARY), 180, 69 + low, 230);   /* tap = change, hold = automatic */
    lv_label_set_long_mode(g_wx_loc, LV_LABEL_LONG_DOT);
    lv_obj_set_height(g_wx_loc, lv_font_get_line_height(TF(USER_16)));
    lv_obj_add_flag(g_wx_loc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(g_wx_loc, 13);
    lv_obj_add_event_cb(g_wx_loc, loc_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_wx_loc, loc_tap_cb, LV_EVENT_LONG_PRESSED, NULL);
    /* now: the picture and the figure, centred together */
    lv_obj_t *row = wbox(root, 40, 95 + top, 280, WX_BIG, NULL, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);
    g_wx_big = wbox(row, 0, 0, WX_BIG, WX_BIG, wx_pic_draw, 0);
    g_wx_temp = wlabel(row, wx_figure(), TC(TEXT_PRIMARY), 0, 0, 0);
    g_wx_cond = wlabel(root, TF(USER_16), TC(TEXT_PRIMARY), 180, 167 + top, 250);
    lv_label_set_long_mode(g_wx_cond, LV_LABEL_LONG_SCROLL_CIRCULAR);
    g_wx_hl = wlabel(root, TF(UI_14), TC(TEXT_SECONDARY), 180, 188 + top, 0);
    /* the next hours */
    wx_pic_init(0, WX_BIG, g_big_px[0], g_big_px[1]);
    g_line_dsc.data = NULL;
    g_wx_line = wbox(root, 180 - WX_LINE_W / 2, 277 + top, WX_LINE_W, WX_LINE_H, wx_line_draw, 0);
    for (int k = 0; k < WX_N; k++) {
        int cx = 180 - WX_STEP * (WX_N - 1) / 2 + k * WX_STEP;
        wx_pic_init(k + 1, WX_SMALL, g_small_px[k][0], g_small_px[k][1]);
        g_wx_hour[k] = wlabel(root, TF(UI_12), TC(TEXT_SECONDARY), cx, 213 + top, 0);
        g_wx_small[k] = wbox(root, cx - WX_SMALL / 2, 231 + top, WX_SMALL, WX_SMALL, wx_pic_draw, k + 1);
        g_wx_deg[k] = wlabel(root, TF(UI_14), TC(TEXT_PRIMARY), cx, 262 + top, 0);
    }
    g_wx_hint = wlabel(root, TF(UI_16), TC(TEXT_SECONDARY), 180, 238 + top, 230);
    weather_app_refresh();
}
