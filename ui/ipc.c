/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "ipc.h"
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <mqueue.h>
#include <sys/stat.h>
#include "jsmn.h"
#include "musicdb.h"
#include "monotime.h"

static mqd_t g_rx = (mqd_t)-1, g_tx = (mqd_t)-1;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static track_state_t g_state;

/* ---- player-restart recovery ---------------------------
 * The stock player can unlink+recreate /ui and /player on restart, orphaning any
 * descriptor we still hold (reads/writes on the old queue object keep succeeding, so
 * failure alone can't detect it). We detect recreation by comparing the fstat()
 * identity (dev,ino) of our descriptor against a fresh probe open - verified stable on
 * this device even though /dev/mqueue isn't mounted. All recovery actions are gated
 * behind positive identity-change evidence, so they are INERT during normal operation.
 * Only the RX thread may replace/close g_rx; the health timer only requests. */
/* g_recov_mu guards the RX-side state shared between the RX thread and the main thread
 * (identity + signal flags): dev_t/ino_t can be 64-bit (torn on 32-bit MIPS) and volatile
 * is not synchronization, so a real lock with defined ordering is required. The TX-side
 * state (g_tx, g_tx_dev/ino, g_tx_stale) is touched only on the main thread (both senders
 * and the health timer run there), so it needs no lock. g_rx itself is touched only by the
 * RX thread (+ single-threaded startup), so it too is unlocked. */
static pthread_mutex_t g_recov_mu = PTHREAD_MUTEX_INITIALIZER;
static dev_t g_rx_dev = 0;
static ino_t g_rx_ino = 0;   /* [g_recov_mu] identity of /ui g_rx consumes */
static int g_rx_ready    = 0;   /* [g_recov_mu] 1 once g_rx is open + being consumed */
static int g_rx_reopen   = 0;   /* [g_recov_mu] health timer -> RX thread: /ui recreated, reopen it */
static int g_reconnected = 0;   /* [g_recov_mu] RX thread -> main thread: recovery done, run resync */
static unsigned g_rx_frames = 0; /* [g_recov_mu] count of /ui frames received FROM the player. /ui is the
                                  * player->UI queue (we O_RDONLY it), so any frame proves the player is up
                                  * and responding - a positive-readiness signal that does not depend on the
                                  * cold-boot /ui reopen firing (see ipc_rx_frames / main.c initial apply). */
static unsigned g_generation = 0; /* [g_recov_mu] bumps each time /ui is (re)attached to a new player queue
                                   * (rx_do_reopen) = a new player generation. Lets the v2.40 work-mode
                                   * one-shot re-arm after a player restart. See ipc_generation(). */
static int g_player_mode = -1;   /* [g_recov_mu] last a607 external-mode announced by the player (8=LOCALPLAYER).
                                  * -1 = none received this player generation. NOTE (RE-verified vs v2.57): a607 is
                                  * not a reliable *solicited* readiness oracle - a 0607 query's reply goes to the
                                  * /player queue, not /ui; the player only announces a607 to /ui after a 0657 mode
                                  * CHANGE. Readiness is established by the a2 probe + settle (main.c); when an a607
                                  * does arrive here, mode==8 is a valid "LOCALPLAYER set" confirmation.
                                  * Reset to -1 on /ui reopen (new player generation). See ipc_player_mode(). */
static dev_t g_tx_dev = 0;
static ino_t g_tx_ino = 0;   /* [main-thread only] identity of /player g_tx sends to */
static int g_tx_stale    = 0;   /* [main-thread only] health -> sender: /player recreated, drop g_tx */
static unsigned g_nonlocal_seq;         /* a607 frames announcing any mode but local; RX thread adds, sender compares */
static int g_thread_started = 0;         /* idempotency for ipc_start (not g_rx, which recovery swaps) */

/* Record the (dev,ino) identity of an open queue descriptor. Returns 0 on success. */
static int mq_identity(mqd_t q, dev_t *dev, ino_t *ino) {
    struct stat s;
    if (q == (mqd_t)-1 || fstat((int)q, &s) != 0) return -1;
    *dev = s.st_dev;
    *ino = s.st_ino;
    return 0;
}

/* ---- helpers ---- */
static int tok_eq(const char *js, jsmntok_t *t, const char *s) {
    int n = t->end-t->start;
    return t->type == JSMN_STRING && (int)strlen(s) == n && strncmp(js+t->start, s, n) == 0;
}
static int find_val(const char *js, jsmntok_t *tk, int ntok, const char *key) {
    /* Match only OBJECT KEYS, not string values: in jsmn a key string has size!=0
     * (it owns its value), a plain value string has size==0 (same test jsmn itself
     * uses at parse time). Without this, a value like a song titled "seq"/"state"
     * could be mistaken for the key and return the wrong following token. */
    for (int i = 0; i+1 < ntok; i++) if (tk[i].size != 0 && tok_eq(js, &tk[i], key)) return i+1;
    return -1;
}
static void copy_tok(const char *js, jsmntok_t *t, char *dst, int dstsz) {
    int n = t->end-t->start;
    if (n >= dstsz) n = dstsz-1;
    memcpy(dst, js+t->start, n);
    dst[n] = 0;
}
static long tok_long(const char *js, jsmntok_t *t) {
    char b[32];
    copy_tok(js, t, b, sizeof b);
    return strtol(b, 0, 10);
}
static int tok_bool(const char *js, jsmntok_t *t) {
    char b[8];
    copy_tok(js, t, b, sizeof b);
    return (b[0] == 't' || b[0] == '1' || b[0] == 'T');
}
static int g_a2_library;   /* V2.73: a2 frames come from a JSON library (set once, before the threads start) */
void ipc_set_a2_library(int on) {
    g_a2_library = on ? 1 : 0;
}
/* JSON string unescape (handles \" \\ \/ \n \t \r and \uXXXX -> UTF-8 BMP).
 * Returns the decoded length on success, or -1 if the input did not fit dst
 * (truncated). A silently-truncated path can alias a DIFFERENT real file, so
 * callers that key off the result (e.g. song_file_path) must drop a -1. */
static int unescape(const char *s, int n, char *dst, int dstsz) {
    int o = 0, i = 0;
    for (; i < n && o < dstsz-4; i++) {
        if (s[i] != 2 && s[i] == 92 && i+1 < n) { /* backslash */
            char c = s[++i];
            if (c == 110) dst[o++] = 10;
            else if (c == 116) dst[o++] = 9;
            else if (c == 114) dst[o++] = 13;
            else if (c == 117 && i+4 < n) {
                char h[5] = {s[i+1], s[i+2], s[i+3], s[i+4], 0};
                i += 4;
                unsigned cp = strtoul(h, 0, 16);
                if (cp < 0x80) dst[o++] = cp;
                else if (cp < 0x800) {
                    dst[o++] = 0xC0|(cp>>6);
                    dst[o++] = 0x80|(cp&0x3F);
                }
                else {
                    dst[o++] = 0xE0|(cp>>12);
                    dst[o++] = 0x80|((cp>>6)&0x3F);
                    dst[o++] = 0x80|(cp&0x3F);
                }
            } else if (g_a2_library && c == 'b') dst[o++] = '\b';
            else if (g_a2_library && c == 'f') dst[o++] = '\f';
            else dst[o++] = c; /* \" \\ \/ and others -> literal */
        } else dst[o++] = s[i];
    }
    dst[o] = 0;
    return (i < n) ? -1 : o;   /* i<n -> stopped on the o limit, input left over = truncated */
}

/* Stock V2.57 sends the bare filename as song_name when its decoder wrapper reads no title, e.g. for Ogg Opus.
 * Swap in the scanner's tag TITLE (mdb_tag_title_by_path) as the track is PUBLISHED, so consumers never see the
 * title change mid-track (a title change reads as a new track to the play-start confirm and to Last.fm). One
 * lookup per path, cached whether or not it found a title. Caller must hold g_mu. */
static char g_tfix_path[256], g_tfix_title[160];
static int  g_tfix_ok;
static void fix_filename_title(char *title, int cap, const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (!base[0] || strcmp(title, base) != 0) return;            /* the player sent a real title */
    if (strcmp(path, g_tfix_path) != 0) {
        g_tfix_ok = mdb_tag_title_by_path(path, g_tfix_title, (int)sizeof g_tfix_title);
        snprintf(g_tfix_path, sizeof g_tfix_path, "%s", path);
    }
    if (g_tfix_ok) snprintf(title, cap, "%s", g_tfix_title);
}

/* Zero the current-track fields. Caller must hold g_mu. */
static void clear_track(void) {
    g_state.have_track = 0;
    g_state.title[0] = 0;
    g_state.artist[0] = 0;
    g_state.album[0] = 0;
    g_state.path[0] = 0;
    g_state.duration_ms = 0;
    g_state.position_ms = 0;
    g_state.pos_id = 0;
    g_state.sample_rate = 0;
    g_state.is_dsd = 0;
}

/* The stock player builds a2 with sprintf and does not escape the song's fields: a title, artist, album, genre or
 * path holding a double quote (an album tagged "Let's Rock", quotes included) breaks the JSON, the frame was
 * dropped and the previous song stayed on screen. a2_valid() says whether a frame parses as sent; a2_repair()
 * rebuilds a broken one from the player's fixed template (the key order below, from mq_player's format string),
 * escaping each string value, so it parses exactly like a well-formed frame. */
static const char *const A2_KEYS[] = { "id", "pos_id", "song_name", "song_duration_time", "song_file_path", "song_sample_rate",
    "song_encoding_rate", "song_bit_rate", "song_artist_name", "song_album_name", "song_style_name", "song_track",
    "song_channel", "is_sacd", "is_cue", "is_dsd", "is_m3u", "m3u_file_path" };
static int a2_valid(const char *payload, int len) {
    jsmn_parser p;
    jsmntok_t tk[64];
    jsmn_init(&p);
    int nt = jsmn_parse(&p, payload, len, tk, 64);
    if (nt < 1) return 0;
    int v = find_val(payload, tk, nt, "song");
    if (v < 0 || tk[v].type != JSMN_STRING || tk[v].end - tk[v].start <= 2) return 1;
    static char song[8192];
    unescape(payload + tk[v].start, tk[v].end - tk[v].start, song, sizeof song);
    jsmn_parser p2;
    jsmntok_t st[96];
    jsmn_init(&p2);
    return jsmn_parse(&p2, song, strlen(song), st, 96) > 0;
}
static const char *a2_find(const char *s, const char *end, const char *needle) {
    size_t n = strlen(needle);
    for (const char *q = s; q + n <= end; q++) if (!memcmp(q, needle, n)) return q;
    return NULL;
}
static int a2_repair(const char *payload, int len, char *out, int cap) {
    const char *end = payload + len, *head = "{\"song\":\"{";
    if (len < 12 || memcmp(payload, head, strlen(head))) return 0;
    const char *tail = NULL;                                   /* the last }","love": ends the song (a value may hold it) */
    for (const char *q = payload; (q = a2_find(q, end, "}\",\"love\":")); q++) tail = q;
    if (!tail) return 0;
    int o = snprintf(out, (size_t)cap, "%s", head), nk = (int)(sizeof A2_KEYS / sizeof *A2_KEYS);
    const char *at = payload + strlen(head);
    for (int k = 0; k < nk; k++) {
        char mark[48];
        snprintf(mark, sizeof mark, "%s\\\"%s\\\":", k ? "," : "", A2_KEYS[k]);
        const char *m = a2_find(at, tail, mark);
        if (!m) return 0;
        const char *vs = m + strlen(mark), *ve = tail;
        if (k + 1 < nk) {
            char next[48];
            snprintf(next, sizeof next, ",\\\"%s\\\":", A2_KEYS[k + 1]);
            ve = a2_find(vs, tail, next);
            if (!ve) return 0;
        }
        if (o + 8 >= cap) return 0;
        o += snprintf(out + o, (size_t)(cap - o), "%s", mark);
        if (ve - vs >= 4 && !memcmp(vs, "\\\"", 2) && !memcmp(ve - 2, "\\\"", 2)) {   /* a string: re-escape its raw bytes */
            vs += 2;
            ve -= 2;
            o += snprintf(out + o, (size_t)(cap - o), "\\\"");
            /* The player does escape what it escapes (a path's slashes arrive as \\\/): an escape sequence is kept as
             * sent. Only a bare double quote - the one it forgot - is escaped, twice: \" inside the song, \\\" here. */
            for (const char *c = vs; c < ve; c++) {
                if (o + 8 >= cap) return 0;
                if (*c == '\\' && c + 1 < ve) {
                    out[o++] = *c++;
                    out[o++] = *c;
                }
                else if (*c == '"') {
                    memcpy(out + o, "\\\\\\\"", 4);
                    o += 4;
                }
                else if ((unsigned char)*c < 0x20) out[o++] = ' ';
                else out[o++] = *c;
            }
            if (o + 3 >= cap) return 0;
            memcpy(out + o, "\\\"", 2);
            o += 2;
        } else {
            if (o + (ve - vs) + 1 >= cap) return 0;
            memcpy(out + o, vs, (size_t)(ve - vs));
            o += (int)(ve - vs);
        }
        at = ve;
    }
    if (o + (end - tail) + 1 >= cap) return 0;
    memcpy(out + o, tail, (size_t)(end - tail));
    o += (int)(end - tail);
    out[o] = 0;
    return o;
}
static void parse_a2_frame(const char *payload, int len);
/* A plain JSON integer, so a "state" of another type is never read as 0. */
static int tok_is_int(const char *js, const jsmntok_t *t) {
    int i = t->start, n = t->end;
    if (t->type != JSMN_PRIMITIVE) return 0;
    if (i < n && js[i] == '-') i++;
    if (i >= n || n - i > 9) return 0;
    for (; i < n; i++) if (js[i] < '0' || js[i] > '9') return 0;
    return 1;
}
static void parse_a2(const char *payload, int len) {
    if (g_a2_library) {   /* escaped by a JSON library: well-formed as sent, or not a frame to guess at */
        if (a2_valid(payload, len)) parse_a2_frame(payload, len);
        else fprintf(stderr, "ipc: unreadable a2 frame (%d bytes), track not updated\n", len);
        return;
    }
    if (!a2_valid(payload, len)) {
        static char fixed[16384];
        int n = a2_repair(payload, len, fixed, sizeof fixed);
        if (n > 0 && a2_valid(fixed, n)) {
            parse_a2_frame(fixed, n);
            return;
        }
        fprintf(stderr, "ipc: unreadable a2 frame (%d bytes), track not updated\n", len);
    }
    parse_a2_frame(payload, len);
}
static void parse_a2_frame(const char *payload, int len) {
    jsmn_parser p;
    jsmntok_t tk[64];
    jsmn_init(&p);
    int nt = jsmn_parse(&p, payload, len, tk, 64);
    if (nt < 1) return;
    if (g_a2_library) {
        int s = find_val(payload, tk, nt, "state");
        if (s >= 0 && !tok_is_int(payload, &tk[s])) {
            fprintf(stderr, "ipc: a2 frame with an unusable state, ignored\n");
            return;
        }
    }
    pthread_mutex_lock(&g_mu);
    char oldpath[256];
    snprintf(oldpath, sizeof oldpath, "%s", g_state.path);   /* detect a track-identity change */
    int v;
    v = find_val(payload, tk, nt, "state");
    if (v >= 0) g_state.state = (int)tok_long(payload, &tk[v]);
    v = find_val(payload, tk, nt, "playing_num");
    if (v >= 0) copy_tok(payload, &tk[v], g_state.playing_num, sizeof g_state.playing_num);
    v = find_val(payload, tk, nt, "work_mode");
    if (v >= 0) copy_tok(payload, &tk[v], g_state.work_mode, sizeof g_state.work_mode);
    v = find_val(payload, tk, nt, "love");
    if (v >= 0) g_state.is_favorite = tok_bool(payload, &tk[v]);
    v = find_val(payload, tk, nt, "song");
    if (v >= 0 && tk[v].type == JSMN_STRING && (tk[v].end-tk[v].start) > 2) {
        static char song[8192];   /* match the 8192 /player queue: a long escaped CJK/path song
                                    * JSON must not truncate here (truncation -> jsmn parse fail ->
                                    * track not updated -> the previous track stays on screen) */
        unescape(payload+tk[v].start, tk[v].end-tk[v].start, song, sizeof song);
        jsmn_parser p2;
        jsmntok_t st[96];
        jsmn_init(&p2);
        int n2 = jsmn_parse(&p2, song, strlen(song), st, 96);
        if (n2 > 0) {
            /* Parse into TEMP state and publish only when the song carries a complete IDENTITY (a valid
             * path). song_name alone must not make it a "track": an omitted song_file_path would otherwise
             * leave the PREVIOUS path (and path_seq) intact while the title changes, so the new song's
             * positions would bind to the old track and corrupt its bookmark. unescape (not copy_tok) every
             * string: the inner song JSON still carries \/ \" \uXXXX after the outer unescape. */
            char t_title[sizeof g_state.title] = {0}, t_artist[sizeof g_state.artist] = {0};
            char t_album[sizeof g_state.album] = {0}, t_path[sizeof g_state.path] = {0};
            long t_dur = -1, t_pos = -1;
            int t_sr = -1, t_dsd = -1, have_path = 0, sv;
            sv = find_val(song, st, n2, "song_name");
            if (sv >= 0) unescape(song+st[sv].start, st[sv].end-st[sv].start, t_title,  sizeof t_title);
            sv = find_val(song, st, n2, "song_artist_name");
            if (sv >= 0) unescape(song+st[sv].start, st[sv].end-st[sv].start, t_artist, sizeof t_artist);
            sv = find_val(song, st, n2, "song_album_name");
            if (sv >= 0) unescape(song+st[sv].start, st[sv].end-st[sv].start, t_album,  sizeof t_album);
            sv = find_val(song, st, n2, "song_file_path");
            /* a truncated path can alias a DIFFERENT real file -> unescape overflow means NO usable identity */
            if (sv >= 0 && unescape(song+st[sv].start, st[sv].end-st[sv].start, t_path, sizeof t_path) >= 0 && t_path[0]) have_path = 1;
            if (g_a2_library) {                              /* a missing field is printed as (null) */
                if (!strcmp(t_path, "(null)")) have_path = 0;
                if (!strcmp(t_artist, "(null)")) t_artist[0] = 0;
                if (!strcmp(t_album, "(null)")) t_album[0] = 0;
            }
            sv = find_val(song, st, n2, "song_duration_time");
            if (sv >= 0) t_dur = tok_long(song, &st[sv]);
            sv = find_val(song, st, n2, "song_sample_rate");
            if (sv >= 0) t_sr = (int)tok_long(song, &st[sv]);
            sv = find_val(song, st, n2, "is_dsd");
            if (sv >= 0) t_dsd = tok_bool(song, &st[sv]);
            sv = find_val(song, st, n2, "pos_id");
            if (sv >= 0) t_pos = tok_long(song, &st[sv]);
            if (have_path) {                 /* complete identity -> publish the whole track atomically */
                fix_filename_title(t_title, (int)sizeof t_title, t_path);
                if (g_a2_library && strcmp(t_path, g_state.path)) {   /* another track: a value it lacks is unknown, not the last song's */
                    g_state.duration_ms = 0;
                    g_state.sample_rate = 0;
                    g_state.is_dsd = 0;
                }
                snprintf(g_state.path,   sizeof g_state.path,   "%s", t_path);
                snprintf(g_state.title,  sizeof g_state.title,  "%s", t_title);
                snprintf(g_state.artist, sizeof g_state.artist, "%s", t_artist);
                snprintf(g_state.album,  sizeof g_state.album,  "%s", t_album);
                if (t_dur >= 0) g_state.duration_ms = t_dur;
                if (t_sr >= 0)  g_state.sample_rate = t_sr;
                if (t_dsd >= 0) g_state.is_dsd = t_dsd;
                g_state.pos_id = (t_pos > 0 && t_pos <= 0x7FFFFFFF) ? (int)t_pos : 0;   /* per track: never carried over from the previous one */
                g_state.have_track = 1;
            } else {
                /* a present song with NO usable path can't establish identity -> clear rather than bind new
                 * positions to the previous track (which would corrupt its bookmark). */
                clear_track();
            }
        }
    } else if (v >= 0 && tk[v].type == JSMN_STRING) {
        /* "song" present as an empty/short STRING ("{}"/"" -> len<=2): the player is
         * reporting no current track (playback stopped/ended) -> clear so the UI
         * doesn't keep showing the song that just ended.
         * Restricted to STRING tokens on purpose:
         *   - an ABSENT key (v<0) is a partial state update (love/work_mode change)
         *     and must not wipe the track (short frames like {"state":1} exist);
         *   - a bare-object "song":{...} (non-string) would be a VALID track in any
         *     encoder that doesn't stringify it, so we never clear on a non-string.
         * NB: this only handles the present-but-empty stop encoding. If the player
         * ever signals stop via a song-ABSENT short frame, that needs a captured
         * stop frame to confirm + a state-based oracle. */
        clear_track();
    }
    g_state.seq++;
    if (strcmp(oldpath, g_state.path) != 0) g_state.path_seq = g_state.seq;   /* track changed -> new identity epoch */
    pthread_mutex_unlock(&g_mu);
}

static int all_hex(const char *s, int n) {
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0;
    }
    return 1;
}

static void parse_frame(const char *buf, int n) {
    if (n < 8) return;
    if (buf[0] == 97 && buf[1] == 49) { /* "a1<type2><len4><payload>" position, e.g. a1030010 + 8-hex ms */
        if (n < 8) return;
        char lh[5] = {buf[4], buf[5], buf[6], buf[7], 0};
        if (!all_hex(lh, 4)) return;               /* no valid length field -> reject */
        int flen = (int)strtol(lh, 0, 16);           /* advertised TOTAL frame length (chars) */
        if (flen < 9 || n < flen) return;             /* TRUNCATED (fewer chars than advertised) -> keep last position,
                                                  * never publish a short/bogus value that could corrupt a bookmark */
        int pn = flen-8;
        if (pn > 15) return;         /* payload wider than a position value -> not a position frame */
        char h[16] = {0};
        memcpy(h, buf+8, pn);
        if (!all_hex(h, pn)) return;               /* malformed payload -> keep last position */
        errno = 0;
        long ms = strtol(h, 0, 16);
        if (errno == ERANGE || ms < 0) return;        /* overflow/negative -> reject, don't publish garbage */
        pthread_mutex_lock(&g_mu);
        g_state.position_ms = ms;
        g_state.seq++;
        g_state.pos_seq = g_state.seq;
        pthread_mutex_unlock(&g_mu);
    } else if (buf[0] == 97 && buf[1] == 50) { /* "a2" state/metadata JSON */
        parse_a2(buf+8, n-8);
    } else if (buf[0] == 'a' && buf[1] == '7' && buf[2] == '1' && buf[3] == '4' && n >= 12) {
        /* "a714000C00<VV><pos16>" - VV (hex chars 10-11) = volume level */
        char h[3] = {buf[10], buf[11], 0};
        if (!all_hex(h, 2)) return;    /* malformed -> keep last volume, don't reset to 0 */
        int v = (int)strtol(h, 0, 16);
        pthread_mutex_lock(&g_mu);
        g_state.volume = v;
        g_state.volume_seq++;
        pthread_mutex_unlock(&g_mu);
    } else if (buf[0] == 'a' && buf[1] == '6' && buf[2] == '0' && buf[3] == '7' && n >= 12) {
        /* "a607000C<MODE>" - the player's external/input mode, announced to /ui after a 0657 mode CHANGE.
         * (A 0607 query's reply goes to the /player queue, not here, so we do not rely on soliciting it - see
         * g_player_mode.) MODE 0008 = LOCALPLAYER; when this arrives, ==8 confirms LOCALPLAYER is set. VALUE is
         * the 4 hex chars after the 000C length (buf[8..11]). */
        char h[5] = {buf[8], buf[9], buf[10], buf[11], 0};
        if (!all_hex(h, 4)) return;
        int mode = (int)strtol(h, 0, 16);
        if (mode != 8) __atomic_fetch_add(&g_nonlocal_seq, 1, __ATOMIC_RELAXED);   /* left local mode: assert it again before a play */
        pthread_mutex_lock(&g_recov_mu);
        g_player_mode = mode;
        pthread_mutex_unlock(&g_recov_mu);
    }
    /* NB: for playback the player emits a1/a2/a714 to /ui (a2=state/love/work_mode/track, a1=position,
     * a714=volume) - no a622/a639/a704 completion replies. SEPARATELY, a 0657 mode CHANGE makes it announce
     * a607 (external/input mode) to /ui, parsed above (a bare 0607 query replies on /player, not /ui). */
}

static char  *g_rxbuf = NULL;
static size_t g_rxbufsz = 0;

/* RX thread only: reattach g_rx to the CURRENT named /ui after the player recreated it.
 * Open-before-close so there's never a descriptor-less gap; no O_CREAT (the player owns
 * recreation - if it's momentarily absent we retry on the next wake). */
/* Returns 0 once g_rx holds a fresh valid descriptor, -1 if the reopen could not complete
 * (queue transiently absent / new msgsize won't fit) - g_rx is then UNCHANGED and still
 * invalid, so the caller must back off rather than immediately re-receiving (else 100% CPU). */
static int rx_do_reopen(void) {
    pthread_mutex_lock(&g_recov_mu);
    g_rx_reopen = 0;
    pthread_mutex_unlock(&g_recov_mu);
    mqd_t nw = mq_open("/ui", O_RDONLY);
    if (nw == (mqd_t)-1) {   /* transient ENOENT (player mid-recreate) -> retry next wake */
        pthread_mutex_lock(&g_recov_mu);
        g_rx_reopen = 1;
        pthread_mutex_unlock(&g_recov_mu);
        return -1;
    }
    struct mq_attr at;
    if (mq_getattr(nw, &at) == 0 && at.mq_msgsize > 0 && (size_t)at.mq_msgsize > g_rxbufsz) {
        char *nb = malloc((size_t)at.mq_msgsize);
        if (nb) {
            free(g_rxbuf);
            g_rxbuf = nb;
            g_rxbufsz = (size_t)at.mq_msgsize;
        }
        else {   /* can't fit the new queue's msgsize: installing it would EMSGSIZE-loop and never
                  * drain. Keep the old descriptor, retry next wake. (Unreached on the 8192-byte
                  * queue vs the 8200 buffer floor, but must not silently install an unreadable fd.) */
            mq_close(nw);
            pthread_mutex_lock(&g_recov_mu);
            g_rx_reopen = 1;
            pthread_mutex_unlock(&g_recov_mu);
            return -1;
        }
    }
    mqd_t old = g_rx;
    g_rx = nw;                              /* g_rx is RX-thread-only; publish the fresh descriptor */
    dev_t d = 0;
    ino_t io = 0;
    mq_identity(nw, &d, &io);
    pthread_mutex_lock(&g_recov_mu);
    g_rx_dev = d;
    g_rx_ino = io;
    g_rx_ready = 1;
    g_reconnected = 1;
    g_player_mode = -1;
    g_generation++;  /* new player gen */
    pthread_mutex_unlock(&g_recov_mu);
    if (old != (mqd_t)-1 && old != nw) mq_close(old);   /* open-before-close, but never close a descriptor number
                                                    * the new mq_open reused (EBADF path: the old fd was dead,
                                                    * so its number can come back as nw - closing it kills the
                                                    * fresh queue and re-spins EBADF). */
    fprintf(stderr, "ipc: /ui reattached after player restart\n");
    return 0;
}

static void (*g_rx_notify)(void);   /* set once before the receive thread starts (pthread_create publishes it) */
void ipc_set_rx_notify(void (*cb)(void)) {
    g_rx_notify = cb;
}
static void *ipc_thread(void *arg) {
    (void)arg;
    /* Wait (up to 1s) for a /ui frame - mq_timedreceive instead of a permanent block so a
     * player-restart recovery request can't be starved by silence OR steady traffic (checked
     * before every receive). ~1 idle wake/sec, no busy-loop. Commands go out directly from
     * ipc_send_cmd() on the caller thread, so no command ring to drain here. The buffer must
     * be >= the queue's mq_msgsize or receive fails EMSGSIZE without removing the message. */
    for (;;) {
        pthread_mutex_lock(&g_recov_mu);
        int want = g_rx_reopen;
        pthread_mutex_unlock(&g_recov_mu);
        if (want) rx_do_reopen();
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 1;
        ssize_t n = mq_timedreceive(g_rx, g_rxbuf, g_rxbufsz, NULL, &ts);
        if (n >= 0) {
            pthread_mutex_lock(&g_recov_mu);
            g_rx_frames++;
            pthread_mutex_unlock(&g_recov_mu);
            parse_frame(g_rxbuf, (int)n);
            if (g_rx_notify) g_rx_notify();
        }
        else if (errno == ETIMEDOUT) continue;   /* normal idle wake */
        else if (errno == EINTR) continue;
        else if (errno == EBADF) {
            if (rx_do_reopen() != 0) usleep(50000);
        }  /* lost fd -> reattach now (we're on the RX thread); if the queue is still absent, back off 50ms instead of busy-spinning on the dead fd */
        else usleep(50000);                   /* unexpected error: back off rather than spin */
    }
    return 0;
}

int ipc_start(void) {
    if (g_thread_started) return 0;   /* idempotent: recovery swaps g_rx, so guard on the thread, not the fd */
    /* Prefer the player's /ui queue (so we inherit its exact attrs); but at cold
     * boot the player can be slow to create it, so create it ourselves if absent
     * - we're the receiver, the player just opens it O_WRONLY to send. */
    g_rx = mq_open("/ui", O_RDONLY);   /* blocking: thread sleeps until a frame arrives */
    if (g_rx == (mqd_t)-1) {
        struct mq_attr ca;
        ca.mq_flags = 0;
        ca.mq_maxmsg = 10;
        ca.mq_msgsize = 8192;
        ca.mq_curmsgs = 0;
        g_rx = mq_open("/ui", O_RDONLY|O_CREAT, 0666, &ca);
    }
    if (g_rx == (mqd_t)-1) {
        fprintf(stderr, "mq_open /ui fail: %s\n", strerror(errno));
        return -1;
    }
    struct mq_attr at;
    g_rxbufsz = (mq_getattr(g_rx, &at) == 0 && at.mq_msgsize > 0) ? (size_t)at.mq_msgsize : 8200;
    if (g_rxbufsz < 8200) g_rxbufsz = 8200;
    g_rxbuf = malloc(g_rxbufsz);
    if (!g_rxbuf) {
        fprintf(stderr, "ipc rxbuf alloc %zu failed\n", g_rxbufsz);
        mq_close(g_rx);
        g_rx = (mqd_t)-1;        /* don't leak the open /ui queue */
        return -1;
    }
    g_tx = mq_open("/player", O_WRONLY|O_NONBLOCK);
    if (g_tx == (mqd_t)-1) fprintf(stderr, "mq_open /player fail: %s\n", strerror(errno));
    else mq_identity(g_tx, &g_tx_dev, &g_tx_ino);
    mq_identity(g_rx, &g_rx_dev, &g_rx_ino);
    memset(&g_state, 0, sizeof g_state);
    pthread_t t;
    if (pthread_create(&t, 0, ipc_thread, 0) != 0) {   /* no rx thread -> tear down, don't half-init */
        fprintf(stderr, "ipc_thread create failed: %s\n", strerror(errno));
        mq_close(g_rx);
        g_rx = (mqd_t)-1;
        if (g_tx != (mqd_t)-1) {
            mq_close(g_tx);
            g_tx = (mqd_t)-1;
        }
        free(g_rxbuf);
        g_rxbuf = NULL;
        return -1;
    }
    pthread_detach(t);
    g_thread_started = 1;   /* main-thread-only (ipc_start caller) */
    pthread_mutex_lock(&g_recov_mu);
    g_rx_ready = 1;
    pthread_mutex_unlock(&g_recov_mu);
    return 0;
}
/* Health probe (main thread, ~30s): non-destructively compare the CURRENT named queues'
 * fstat identity to what g_rx/g_tx point at; a mismatch means the player recreated them.
 * We only REQUEST recovery here - the RX thread swaps g_rx; the next send swaps g_tx. */
void ipc_health_check(void) {
    mqd_t p = mq_open("/ui", O_RDONLY);
    if (p != (mqd_t)-1) {
        struct stat s;
        if (fstat((int)p, &s) == 0) {
            pthread_mutex_lock(&g_recov_mu);
            /* (g_rx_dev||g_rx_ino): only compare when identity was actually captured - a failed
             * fstat at open leaves (0,0), and a real queue ino is nonzero, so this skips false
             * mismatches from a transient capture failure rather than forcing a spurious reopen. */
            if (g_rx_ready && (g_rx_dev || g_rx_ino) && (s.st_dev != g_rx_dev || s.st_ino != g_rx_ino)) g_rx_reopen = 1;
            pthread_mutex_unlock(&g_recov_mu);
        }
        mq_close(p);
    }
    mqd_t q = mq_open("/player", O_WRONLY|O_NONBLOCK);   /* TX state is main-thread-only: no lock */
    if (q != (mqd_t)-1) {
        struct stat s;
        if (g_tx != (mqd_t)-1 && (g_tx_dev || g_tx_ino) && fstat((int)q, &s) == 0 &&
           (s.st_dev != g_tx_dev || s.st_ino != g_tx_ino))
            g_tx_stale = 1;
        mq_close(q);
    }
}
/* 1 (and clears) once after a recovery reattach - main thread resyncs UI-owned state. */
int ipc_take_reconnected(void) {
    pthread_mutex_lock(&g_recov_mu);
    int r = g_reconnected;
    g_reconnected = 0;
    pthread_mutex_unlock(&g_recov_mu);
    return r;
}
/* Number of /ui frames received from the player so far (>0 => the player is up and responding). Used by
 * the main loop to guarantee the initial audio apply even if the cold-boot /ui reopen never fired. */
unsigned ipc_rx_frames(void) {
    pthread_mutex_lock(&g_recov_mu);
    unsigned r = g_rx_frames;
    pthread_mutex_unlock(&g_recov_mu);
    return r;
}
/* Last a607 external-mode reported by the player this generation: -1 = none yet (player not confirmed at
 * its command dispatcher), else the mode (8 = LOCALPLAYER). The v2.40 work-mode handshake oracle. */
int ipc_player_mode(void) {
    pthread_mutex_lock(&g_recov_mu);
    int r = g_player_mode;
    pthread_mutex_unlock(&g_recov_mu);
    return r;
}
/* Player generation: bumps on each /ui reattach (player restart). The v2.40 work-mode one-shot uses this
 * to re-arm after a restart (send the init once per generation). */
unsigned ipc_generation(void) {
    pthread_mutex_lock(&g_recov_mu);
    unsigned r = g_generation;
    pthread_mutex_unlock(&g_recov_mu);
    return r;
}
/* MA Sendspin: while Music Assistant plays through the Disc, its track replaces the player's (which only sees an
 * anonymous AirPlay stream). Position runs on from the last report at the reported speed. */
static struct {
    int on;
    char title[160], artist[160], album[160], path[256];
    long dur, pos;
    long long at_ms;
    int speed;
    unsigned bump, path_seq;
} g_ext;
void ipc_set_external(const char *title, const char *artist, const char *album, const char *path,
                      long dur_ms, long pos_ms, long long pos_at_ms, int speed) {
    pthread_mutex_lock(&g_mu);
    int changed = !g_ext.on || strcmp(g_ext.title, title) || strcmp(g_ext.artist, artist) || strcmp(g_ext.album, album)
                  || strcmp(g_ext.path, path) || g_ext.dur != dur_ms || g_ext.speed != speed;
    int newpath = !g_ext.on || strcmp(g_ext.path, path) || strcmp(g_ext.title, title);
    snprintf(g_ext.title, sizeof g_ext.title, "%s", title);
    snprintf(g_ext.artist, sizeof g_ext.artist, "%s", artist);
    snprintf(g_ext.album, sizeof g_ext.album, "%s", album);
    snprintf(g_ext.path, sizeof g_ext.path, "%s", path);
    g_ext.dur = dur_ms;
    g_ext.pos = pos_ms;
    g_ext.at_ms = pos_at_ms;
    g_ext.speed = speed;
    g_ext.on = 1;
    if (changed) g_ext.bump++;
    if (newpath) g_ext.path_seq = g_state.seq + g_ext.bump;
    pthread_mutex_unlock(&g_mu);
}
void ipc_clear_external(void) {
    pthread_mutex_lock(&g_mu);
    if (g_ext.on) {
        g_ext.on = 0;
        g_ext.bump++;
    }
    pthread_mutex_unlock(&g_mu);
}
int ipc_external_active(void) {
    return g_ext.on;
}
void ipc_get_state(track_state_t *out) {
    pthread_mutex_lock(&g_mu);
    *out = g_state;
    out->seq += g_ext.bump;
    if (g_ext.on) {
        snprintf(out->title, sizeof out->title, "%s", g_ext.title);
        snprintf(out->artist, sizeof out->artist, "%s", g_ext.artist);
        snprintf(out->album, sizeof out->album, "%s", g_ext.album);
        snprintf(out->path, sizeof out->path, "%s", g_ext.path);
        long long p = g_ext.pos + (g_ext.speed > 0 ? (mono_ms() - g_ext.at_ms) * g_ext.speed / 1000 : 0);
        if (p < 0) p = 0;
        if (g_ext.dur > 0 && p > g_ext.dur) p = g_ext.dur;
        out->duration_ms = g_ext.dur;
        out->position_ms = (long)p;
        out->have_track = g_ext.title[0] != 0;
        out->path_seq = g_ext.path_seq;
        out->pos_seq = out->seq;
        out->pos_id = 0;
        out->is_favorite = 0;
        out->state = g_ext.speed > 0 ? 2 : 1;
    }
    pthread_mutex_unlock(&g_mu);
}
/* Seed the track fields at startup (from the DB resume state) so the UI shows
 * the current song before the player sends its first a2 frame.  Guarded: a real
 * a2 frame (have_track already set) is never overwritten. */
void ipc_seed_state(const track_state_t *s) {
    if (!s) return;
    pthread_mutex_lock(&g_mu);
    if (!g_state.have_track) {
        snprintf(g_state.title,  sizeof g_state.title,  "%s", s->title);
        snprintf(g_state.artist, sizeof g_state.artist, "%s", s->artist);
        snprintf(g_state.album,  sizeof g_state.album,  "%s", s->album);
        snprintf(g_state.path,   sizeof g_state.path,   "%s", s->path);
        g_state.duration_ms = s->duration_ms;
        g_state.position_ms = s->position_ms;
        g_state.state       = s->state;
        g_state.is_favorite = s->is_favorite;
        g_state.have_track  = 1;
        g_state.seq++;
    }
    pthread_mutex_unlock(&g_mu);
}
/* Send a command frame straight to /player. g_tx is O_NONBLOCK so this can never
 * stall the caller or the player; mq_send is thread-safe. */
static volatile int g_send_err = 0;   /* sticky until ipc_take_send_error() reads it */

/* One delivery attempt: 0 sent, 1 /player is full (EAGAIN: the player is busy - booting, rebuilding a list), -1 no
 * player / another error. g_tx is O_NONBLOCK, so this never blocks the UI. */
static int tx_open(void) {
    if (g_tx_stale && g_tx != (mqd_t)-1) {
        mq_close(g_tx);
        g_tx = (mqd_t)-1;
    }  /* health saw /player recreated */
    g_tx_stale = 0;
    if (g_tx == (mqd_t)-1) {
        g_tx = mq_open("/player", O_WRONLY|O_NONBLOCK);  /* (re)open if absent/healed */
        g_tx_dev = 0;
        g_tx_ino = 0;   /* clear first: a failed capture must not leave a stale identity */
        if (g_tx != (mqd_t)-1) mq_identity(g_tx, &g_tx_dev, &g_tx_ino);
    }
    return g_tx != (mqd_t)-1;
}
static int tx_raw(const char *frame, int *err) {
    if (!tx_open()) {
        *err = ENOENT;
        return -1;
    }
    if (mq_send(g_tx, frame, strlen(frame), 0) == 0) return 0;
    *err = errno;
    if (*err == EAGAIN) return 1;
    mq_close(g_tx);
    g_tx = (mqd_t)-1;   /* the player went away: reopen the CURRENT named /player next time */
    return -1;
}
/* V2.73: a 0100 play is opened as a network stream while the player's input mode is DLNA, which a phone can switch on at
 * any time. So before a play, this exact /player queue must have been put in local mode (0657 0008, or 06d5, which ends
 * in it) with no other mode sent or announced since; if it wasn't, that command goes first. Done at delivery, not when
 * the play is queued, so a player restart in between is covered. Caller holds g_txmu. */
#define TX_LOCAL "0657000C0008"
static int g_local_guard;
static struct {
    int ok;
    dev_t dev;
    ino_t ino;
    unsigned seq;
} g_local;
void ipc_set_local_guard(int on) {
    g_local_guard = on ? 1 : 0;
}
static int tx_try(const char *frame, int *err) {
    if (!g_local_guard) return tx_raw(frame, err);
    unsigned seq = __atomic_load_n(&g_nonlocal_seq, __ATOMIC_RELAXED);   /* read before the send: a late one only repeats it */
    if (!strncmp(frame, "0100", 4)) {
        if (!tx_open()) {
            *err = ENOENT;
            return -1;
        }
        if (!g_local.ok || g_local.dev != g_tx_dev || g_local.ino != g_tx_ino || g_local.seq != seq) {
            struct mq_attr a;                                /* room for both, or neither: a lone 0657 stops the song */
            if (mq_getattr(g_tx, &a) == 0 && a.mq_maxmsg - a.mq_curmsgs < 2) {
                *err = EAGAIN;
                return 1;
            }
            int r = tx_raw(TX_LOCAL, err);
            if (r != 0) return r;
            g_local.ok = 1;
            g_local.dev = g_tx_dev;
            g_local.ino = g_tx_ino;
            g_local.seq = seq;
        }
        return tx_raw(frame, err);
    }
    int r = tx_raw(frame, err);
    if (r == 0 && (!strncmp(frame, "0657", 4) || !strncmp(frame, "06d5", 4))) {
        g_local.ok = !strcmp(frame, TX_LOCAL) || !strcmp(frame, "06d5000C0006");
        g_local.dev = g_tx_dev;
        g_local.ino = g_tx_ino;
        g_local.seq = seq;
    }
    return r;
}
/* How many frames are waiting in /player right now (-1 unknown). The player reads it serially; a deep queue means
 * it is busy, and more probes would only fill it up for the frames that matter. */
static long tx_depth(void) {
    struct mq_attr a;
    if (!tx_open() || mq_getattr(g_tx, &a) != 0) return -1;
    return a.mq_curmsgs;
}

/* ---- the outbound line --------------------------------------------------------------------------------------------
 * /player holds 20 frames. While the player is busy (cold boot, a playlist rebuild) it stops reading, and a send used to
 * be dropped after ~15 ms of EAGAIN: "Player didn't respond", or - worse - half of a play sequence (0666 route sent,
 * 0657 work-mode or 0100 play dropped), which leaves the player unable to start playback. Now a frame that doesn't fit
 * waits here, IN ORDER (every later frame queues behind it, so a sequence is never reordered or split), and goes out as
 * soon as the player reads again. Only a frame that still can't be delivered after TX_HOLD_MS fails (and toasts). */
#define TX_MAX 48
#define TX_HOLD_MS 6000
#define TX_HOLD_BOOT_MS 30000                                          /* before the player has ever answered (cold boot) */
/* At cold boot the player creates /player only after a while: until then there is no mailbox at all (ENOENT). That is
 * "not yet", not "gone": such a frame waits too, for up to 30 s while the player has never answered this session. */
static int tx_not_yet(int err) {
    return err == ENOENT;
}
static uint32_t tx_hold(void) {
    return ipc_rx_frames() ? TX_HOLD_MS : TX_HOLD_BOOT_MS;
}
typedef struct {
    char f[448];
    uint32_t t0;
    int quiet;
    unsigned gen;
} txe_t;   /* a play frame is up to ~420 */
/* N01 (Bluetooth findings, 21 Oct): a frame that only makes sense in the player session it was made for - play/pause,
 * the output route and work mode, Bluetooth init and codec - is dropped instead of delivered when the player has
 * restarted while it waited. Settings (volume, EQ...) still go out: they are wanted in any session. */
static int tx_session_bound(const char *f) {
    static const char *const p[] = { "0201", "0666", "0657", "0642", "06c1", "06b3", "06d5", NULL };
    for (int i = 0; p[i]; i++) if (!strncmp(f, p[i], 4)) return 1;
    return 0;
}
static txe_t g_txq[TX_MAX];
static int g_txh, g_txn;
static pthread_mutex_t g_txmu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t tx_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}
static void tx_fail(const txe_t *e, int err) {
    if (!e->quiet) {
        g_send_err = 1;
        fprintf(stderr, "ipc_send_cmd '%s' failed: %s\n", e->f, strerror(err));
    }
}
/* deliver as much of the line as the player takes now (caller holds g_txmu) */
static void tx_drain_locked(void) {
    while (g_txn > 0) {
        txe_t *e = &g_txq[g_txh];
        int err = 0;
        if (e->gen != g_generation && tx_session_bound(e->f)) {           /* made for a player session that is gone */
            fprintf(stderr, "ipc: dropped '%.12s' from an earlier player session\n", e->f);
            g_txh = (g_txh + 1) % TX_MAX;
            g_txn--;
            continue;
        }
        int r = tx_try(e->f, &err);
        if (r == 1 || (r < 0 && tx_not_yet(err))) {                         /* still full, or no player yet */
            if (tx_ms() - e->t0 < tx_hold()) return;
            r = -1;
            if (!err) err = EAGAIN;
        }
        if (r < 0) tx_fail(e, err);
        g_txh = (g_txh + 1) % TX_MAX;
        g_txn--;
    }
}
/* quiet=1 -> never set the user-facing error flag (background state-sync / health probes). */
static int ipc_send_internal(const char *frame, int quiet) {
    if (strlen(frame) >= sizeof g_txq[0].f) {
        if (!quiet) g_send_err = 1;
        return -1;
    }
    pthread_mutex_lock(&g_txmu);
    tx_drain_locked();
    int rc = 0;
    if (g_txn == 0) {                                                        /* nothing waiting: straight out */
        int err = 0, r = tx_try(frame, &err);
        for (int a = 0; r == 1 && a < 3; a++) {
            usleep(2000);
            r = tx_try(frame, &err);
        }   /* a brief wait first */
        if (r == 0) {
            pthread_mutex_unlock(&g_txmu);
            return 0;
        }
        if (r < 0 && !tx_not_yet(err)) {
            txe_t e;
            snprintf(e.f, sizeof e.f, "%s", frame);
            e.quiet = quiet;
            tx_fail(&e, err);
            pthread_mutex_unlock(&g_txmu);
            return -1;
        }
    }
    if (g_txn >= TX_MAX) {
        txe_t e;
        snprintf(e.f, sizeof e.f, "%s", frame);
        e.quiet = quiet;
        tx_fail(&e, EAGAIN);
        rc = -1;
    }
    else {
        txe_t *e = &g_txq[(g_txh + g_txn) % TX_MAX];
        snprintf(e->f, sizeof e->f, "%s", frame);
        e->t0 = tx_ms();
        e->quiet = quiet;
        e->gen = g_generation;
        g_txn++;
        fprintf(stderr, "ipc: player busy, '%.12s' waits (%d in line)\n", frame, g_txn);
    }
    pthread_mutex_unlock(&g_txmu);
    return rc;                                                             /* accepted: it goes out in order */
}
/* main loop, every pass: cheap when the line is empty */
void ipc_tx_pump(void) {
    if (!g_txn) return;
    pthread_mutex_lock(&g_txmu);
    tx_drain_locked();
    pthread_mutex_unlock(&g_txmu);
}
int ipc_tx_waiting(void) {
    return g_txn;
}
/* Withdraw waiting frames that start with prefix (e.g. a cancelled Bluetooth codec switch's "06b3"): a cancelled
 * operation must not act later just because its frame was still in line. Order of the rest is kept. */
int ipc_drop_queued(const char *prefix) {
    int dropped = 0;
    size_t n = strlen(prefix);
    pthread_mutex_lock(&g_txmu);
    txe_t keep[TX_MAX];
    int k = 0;
    for (int i = 0; i < g_txn; i++) {
        txe_t *e = &g_txq[(g_txh + i) % TX_MAX];
        if (!strncmp(e->f, prefix, n)) {
            dropped++;
            continue;
        }
        keep[k++] = *e;
    }
    for (int i = 0; i < k; i++) g_txq[(g_txh + i) % TX_MAX] = keep[i];
    g_txn = k;
    pthread_mutex_unlock(&g_txmu);
    if (dropped) {
        fprintf(stderr, "ipc: withdrew %d waiting '%s' frame(s)\n", dropped, prefix);
        fflush(stderr);
    }
    return dropped;
}
/* A quiet window (UI thread): sends inside it never raise the toast; failures are counted for the caller instead
 * (the settings re-sync after a player (re)start floods a just-woken player whose queue can be briefly full). */
static int g_quiet_n, g_quiet_fails;
void ipc_quiet_begin(void) {
    g_quiet_n++;
}
int  ipc_quiet_end(void) {
    if (g_quiet_n > 0) g_quiet_n--;
    int f = g_quiet_fails;
    if (!g_quiet_n) g_quiet_fails = 0;
    return f;
}
/* user-action send: a real failure raises the toast flag. */
int ipc_send_cmd(const char *frame) {
    if (g_quiet_n > 0) {
        int r = ipc_send_internal(frame, 1);
        if (r < 0) g_quiet_fails++;
        return r;
    }
    return ipc_send_internal(frame, 0);
}
/* a background command that retries itself (e.g. the idle power-off takeover): it waits in line like any command
 * when the player is busy or not up yet, but a failure is silent - its owner sends it again. */
int ipc_send_quiet(const char *frame) {
    return ipc_send_internal(frame, 1);
}
/* background send (state-sync / health probe): silent, never toasts. A probe only asks "what's playing?": if the player
 * already has unread frames (or our own line is waiting) it adds nothing - it would only fill /player while the
 * player is busy, and push out the frames that matter (the boot re-sync, a play). */
int ipc_send_probe(const char *frame) {
    long d = tx_depth();
    if (g_txn > 0 || d >= 2) return 0;
    return ipc_send_internal(frame, 1);
}
/* 1 once the /ui receive queue is open (i.e. ipc_start() succeeded). */
int ipc_is_ready(void) {
    pthread_mutex_lock(&g_recov_mu);
    int r = g_rx_ready;
    pthread_mutex_unlock(&g_recov_mu);
    return r;
}
/* 1 (and clears) if a command send failed since the last call - UI surfaces a toast. */
int ipc_take_send_error(void) {
    int e = g_send_err;
    g_send_err = 0;
    return e;
}
