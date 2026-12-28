/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Charge cycles: see battcycle.h. */
#include "battcycle.h"
#include <string.h>

void bc_init(bcycle_t *c) {
    memset(c, 0, sizeof *c);
    c->magic = BC_MAGIC1;
    c->low = BC_NONE;
    c->last_pct = BC_NONE;
    c->rules = BC_RULES;
}
void bc_load(bcycle_t *c, const void *buf, unsigned len) {
    uint32_t magic;
    bc_init(c);
    if (len < 20) return;
    memcpy(&magic, buf, 4);
    if (magic != BC_MAGIC1) return;
    if (len < sizeof *c) {
        memcpy(c, buf, 20);                              /* a short (old) record: the totals */
        return;
    }
    bcycle_t t;
    memcpy(&t, buf, sizeof t);
    if (t.rules == BC_RULES) {
        *c = t;
        return;
    }
    c->full_at = t.full_at;                              /* other rules: keep the totals */
    c->play_min = t.play_min;
    c->scr_min = t.scr_min;
}
static void start(bcycle_t *c, const bc_reading_t *r) {
    c->pwr = 1;
    c->peak = (uint32_t)r->pct;
    c->peak_at = r->now;
    c->full_seen = 0;
    c->power_at = r->now;
}
int bc_step(bcycle_t *c, const bc_reading_t *r, int resume, int last_pct) {
    if (r->pct < 0 || r->pct > 100) return BC_EV_NONE;
    int ev = BC_EV_NONE, pct = r->pct;
    int top = r->limit ? r->limit - 1 : 95;                /* 95, not 90: a quick top-up unplugged at 90 is not a full charge */
    c->last_pct = (uint32_t)pct;
    if (r->powered) {
        if (!c->pwr) {
            c->low = resume && last_pct >= 0 && last_pct < pct ? (uint32_t)last_pct : (uint32_t)pct;   /* where it began */
            start(c, r);
            ev |= BC_EV_START;
        }
        c->power_at = r->now;
        if (pct > (int)c->peak) {
            c->peak = (uint32_t)pct;
            c->peak_at = r->now;
        }
        /* near the top without the charger's word: only if it really charged, not a cable plugged in for a moment */
        /* held well above a limit: it was plugged in like that, or the limit was lowered; nothing was charged up to it */
        int at_limit = !r->limit || pct <= r->limit + 1 || pct >= 80;
        if (!c->full_seen && ((r->done && at_limit && pct >= (r->limit ? r->limit - 5 : 80)) || pct == 100 || (pct >= top && at_limit && c->low != BC_NONE && pct >= (int)c->low + 2))) {
            c->full_seen = 1;
            ev |= BC_EV_FULL;
        }
        return ev;
    }
    if (resume && last_pct >= 0 && pct >= last_pct + 5) {      /* it charged while it was off */
        ev |= pct >= top ? BC_EV_END_FULL : BC_EV_END;
        c->power_at = r->now;
        c->pwr = 0;
        c->full_seen = pct >= top;
        c->low = (uint32_t)pct;
        return ev;
    }
    if (c->pwr) {
        ev |= c->full_seen ? BC_EV_END_FULL : BC_EV_END;
        c->pwr = 0;
        c->low = (uint32_t)pct;
    } else if (resume || c->low == BC_NONE || pct < (int)c->low) c->low = (uint32_t)pct;
    return ev;
}
