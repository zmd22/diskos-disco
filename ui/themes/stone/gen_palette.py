#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Generate palette.inc: Stone's dark and light palette. They start from the default palettes in theme.c, take the design
colours below, then foregrounds move until every contrast rule passes with no waivers. Edit this file, not palette.inc.

Usage: python3 themes/stone/gen_palette.py [--check]    (--check: exit 1 if palette.inc is stale)
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP = HERE.parent.parent                    # the UI source directory (theme.c lives here)
OUT = HERE / 'palette.inc'


def seed(bg, surf, rais, strong, txt, sec, muted, acc, on_acc, border, texture, decor1, decor2, key_sel, knob=None,
         selected=None, connected=None, track=None, placeholder=None, sw_knob=None, sw_off=None):
    """A full palette override from a theme's few design colours (the rest follow from them, then get fitted)."""
    return dict(CANVAS=bg, SURFACE=surf, SURFACE_RAISED=rais, SURFACE_STRONG=strong,
                SURFACE_SELECTED=selected if selected is not None else rais, ART_PLACEHOLDER=rais,
                LIST_PRESSED=rais, SURFACE_PRESSED=rais, RAISED_PRESSED=strong, BORDER=border, BORDER_STRONG=strong,
                CONNECTED_SURFACE=connected if connected is not None else rais,
                CONTROL_TRACK=track if track is not None else strong, CONTROL_TRACK_STRONG=track if track is not None else strong,
                CONTROL_FILL=acc, CONTROL_KNOB=knob if knob is not None else txt, CONTROL_OFF=rais, GRABBER=muted,
                PAGE_DOT_ACTIVE=txt, PAGE_DOT_INACTIVE=strong, PAGE_DOT_DIM=border, KEY_SURFACE=rais,
                KEY_PRESSED=strong, KEY_SELECTED=key_sel, KEY_TEXT=txt, TEXT_PRIMARY=txt, TEXT_SECONDARY=sec,
                TEXT_MUTED=muted, ACCENT_PRIMARY=acc, ACCENT_EMPHASIS=acc, ACCENT_IDLE=acc, ON_ACCENT=on_acc,
                SWITCH_ON=acc, SWITCH_OFF=sw_off if sw_off is not None else strong, SWITCH_KNOB=sw_knob if sw_knob is not None else txt, ACTION_SURFACE=acc, WIDGET_PRIMARY=acc, SIGNAL_ACTIVE=txt,
                SIGNAL_INACTIVE=muted, DOT_GRID=texture, DECOR_1=decor1, DECOR_2=decor2, IMAGE_TINT=bg,
                INPUT_PLACEHOLDER=muted, FOLDER_ICON=sec, ART_WALL_FRONT=rais, ART_WALL_SIDE=surf)


# soft and tactile: raised rounded surfaces, mint / terracotta
DESIGN = {
    'dark': seed(0x1C1F22, 0x2A2F34, 0x353B41, 0x40474E, 0xEEF1F4, 0xC7CED6, 0xA3ADB8, 0x7FE0B0, 0x0E2A1E,
                 0x2A2F34, 0x111315, 0x7FE0B0, 0x111315, 0x2D5A45, sw_knob=0x1C1F22, sw_off=0xA3ADB8),
    'light': seed(0xEFEDE8, 0xFFFFFF, 0xE4E1DA, 0xD6D2C9, 0x2B2F36, 0x4B5260, 0x6B7280, 0xD2603F, 0xFFFFFF,
                  0xE4E1DA, 0xD6D2C9, 0xD2603F, 0xD6D2C9, 0xF4D3C8),
}


def lum(x):
    def ch(v):
        v /= 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(x >> 16 & 255) + 0.7152 * ch(x >> 8 & 255) + 0.0722 * ch(x & 255)


def ratio(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def rules():
    """(foreground, background, minimum ratio). A background 'ROLE@pct/UNDER' is ROLE at pct% alpha over UNDER."""
    r = []
    for fg in ('TEXT_PRIMARY', 'TEXT_SECONDARY', 'TEXT_MUTED'):
        r += [(fg, bg, 4.5) for bg in ('CANVAS', 'SURFACE', 'SURFACE_RAISED')]
    for fg in ('TEXT_DISABLED', 'TEXT_FOOTNOTE', 'TEXT_HINT', 'TEXT_SEPARATOR'):
        r += [(fg, bg, 3.0) for bg in ('CANVAS', 'SURFACE')]
    for fg in ('STATUS_INFO', 'STATUS_SUCCESS', 'STATUS_DANGER', 'STATUS_WARNING', 'ACCENT_PRIMARY'):
        r += [(fg, bg, 3.0) for bg in ('CANVAS', 'SURFACE', 'SURFACE_RAISED')]
    r += [('TEXT_PRIMARY', 'SURFACE_SELECTED', 4.5), ('TEXT_PRIMARY', 'CONNECTED_SURFACE', 4.5),
          ('TEXT_PRIMARY', 'SURFACE_STRONG', 4.5), ('KEY_TEXT', 'KEY_SURFACE', 4.5), ('KEY_TEXT', 'KEY_SELECTED', 4.5),
          ('KEY_TEXT', 'KEY_PRESSED', 4.5), ('STATUS_DANGER', 'DANGER_SURFACE', 4.5),
          ('STATUS_DANGER', 'DANGER_BUTTON_SURFACE', 4.5), ('STATUS_DANGER', 'DANGER_SURFACE_PRESSED', 4.5),
          ('ON_ACCENT', 'ACCENT_PRIMARY', 3.0), ('ON_ACCENT', 'ACCENT_EMPHASIS', 3.0),
          ('CONTROL_FILL', 'CONTROL_TRACK', 3.0), ('CONTROL_KNOB', 'CONTROL_TRACK', 3.0),
          ('ACCENT_PRIMARY', 'CONTROL_TRACK', 3.0), ('ON_CONTROL', 'CONTROL_FILL', 3.0),
          ('PAGE_DOT_ACTIVE', 'CANVAS', 3.0), ('OUTLINE_BRIGHT', 'CANVAS', 3.0), ('TEXT_PRIMARY', 'CONTROL_OFF', 3.0),
          ('FOLDER_ICON', 'CANVAS', 3.0), ('GRABBER', 'SURFACE', 3.0), ('SWITCH_OFF', 'SURFACE', 3.0),
          ('SWITCH_ON', 'SURFACE', 3.0), ('INPUT_PLACEHOLDER', 'SURFACE', 4.5), ('INPUT_CURSOR', 'SURFACE', 3.0),
          ('ON_ACTION', 'ACTION_SURFACE', 4.5), ('SIGNAL_ACTIVE', 'SURFACE', 3.0),
          ('SWITCH_KNOB', 'SWITCH_OFF', 3.0), ('SWITCH_KNOB', 'SWITCH_ON', 3.0),
          ('SIGNAL_ACTIVE', 'SURFACE@50/CANVAS', 3.0), ('SIGNAL_INACTIVE', 'SURFACE@50/CANVAS', 3.0),
          ('SIGNAL_ACTIVE', 'CONNECTED_SURFACE', 3.0), ('SIGNAL_INACTIVE', 'CONNECTED_SURFACE', 3.0),
          ('TEXT_PRIMARY', 'SURFACE@50/CANVAS', 4.5)]
    return r


def bgval(p, bg):
    if '@' not in bg:
        return p[bg]
    top, rest = bg.split('@')
    pct, under = rest.split('/')
    a = int(pct) / 100.0
    return sum(round((p[top] >> sh & 255) * a + (p[under] >> sh & 255) * (1 - a)) << sh for sh in (16, 8, 0))


def palette(src, name):
    b = src[src.index(name + '[THEME_CLR_COUNT]'):]
    b = b[:b.index('};')]
    return {k: int(v, 16) for k, v in re.findall(r'\[THEME_CLR_([A-Z0-9_]+)\]\s*=\s*0x([0-9A-Fa-f]{6})', b)}


def toward(rgb, target, k):
    """rgb moved k steps of 4% toward target (0x000000 or 0xFFFFFF), channel-wise."""
    out = 0
    for sh in (16, 8, 0):
        c, t = rgb >> sh & 255, target >> sh & 255
        c = t + (c - t) * (0.96 ** k)
        out |= min(255, max(0, round(c))) << sh
    return out


def failing(p):
    return [(fg, bg, mn) for fg, bg, mn in rules() if ratio(p[fg], bgval(p, bg)) + 1e-9 < mn]


def fit(p):
    """Deterministic: for each foreground that fails, pick the SMALLEST move (k steps toward white or black) that
    makes all of ITS rules pass, holding everything else. Repeat over the failing foregrounds in a fixed order until
    nothing fails; a foreground that cannot be satisfied either way, or a cycle, fails loudly."""
    for _ in range(len(p) + 1):
        bad = failing(p)
        if not bad:
            return p
        fg = sorted({f for f, _, _ in bad})[0]
        mine = [(f, b, m) for f, b, m in rules() if f == fg]
        best = None
        for k in range(1, 120):
            for target in (0xFFFFFF, 0x000000):
                cand = toward(p[fg], target, k)
                if all(ratio(cand, bgval(p, b)) + 1e-9 >= m for _, b, m in mine):
                    best = cand
                    break
            if best is not None:
                break
        if best is None:
            raise SystemExit('cannot fit %s against %s' % (fg, [b for _, b, _ in mine]))
        p[fg] = best
    raise SystemExit('fit did not settle: %s' % failing(p))


# (role, the fitted role it copies), in this order
FOLLOW = [('VOLUME_TRACK', 'CONTROL_TRACK_STRONG'), ('VOLUME_BADGE', 'SURFACE'),
          ('VOLUME_TICK_MAJOR', 'TEXT_PRIMARY'), ('VOLUME_TICK_MINOR', 'TEXT_DISABLED'),
          ('VOLUME_DIGITS', 'TEXT_PRIMARY'), ('VOLUME_CAPTION', 'TEXT_SECONDARY'),
          ('PAGE_DOT_QUIET', 'PAGE_DOT_INACTIVE'), ('SAVER_TITLE', 'TEXT_PRIMARY'),
          ('SAVER_SUBTITLE', 'TEXT_SECONDARY'), ('SAVER_ARTIST', 'TEXT_MUTED'), ('SAVER_RING', 'CONTROL_TRACK'),
          ('SAVER_DISC', 'ART_PLACEHOLDER'), ('EQ_ZERO', 'BORDER'), ('EQ_SLOT', 'CONTROL_TRACK'),
          ('EQ_CAP_DISABLED', 'TEXT_DISABLED'), ('EQ_FADER', 'CONTROL_FILL'),
          ('EQ_FADER_DISABLED', 'CONTROL_FILL_MUTED'), ('EQ_READONLY', 'TEXT_DISABLED'),
          ('EQ_CHIP', 'SURFACE_RAISED'), ('BOOK_HEARD', 'CONTROL_FILL_MUTED'), ('WEATHER_SUN', 'STATUS_WARNING'),
          ('WEATHER_MOON', 'TEXT_SECONDARY'), ('WEATHER_RAIN', 'STATUS_INFO'), ('WEATHER_BORDER', 'BORDER'),
          ('TOAST_SURFACE', 'SURFACE_RAISED'), ('TOAST_BORDER', 'BORDER'), ('TOAST_ORB', 'TEXT_DISABLED'),
          ('ORBIT_PRESSED', 'SURFACE_PRESSED'), ('ORBIT_SHADOW', 'ACTION_SHADOW'), ('ORBIT_POINTER', 'GRABBER'),
          ('ORBIT_HUB', 'SURFACE_STRONG'), ('USAGE_GRID', 'BORDER'), ('USAGE_TEXT', 'TEXT_PRIMARY'),
          ('USAGE_AMBER', 'STATUS_WARNING'), ('USAGE_FAINT', 'BORDER'), ('QUEUE_DRAG', 'SURFACE_SELECTED'),
          ('QUEUE_HANDLE', 'TEXT_DISABLED'), ('PRIMARY_PRESSED', 'ACCENT_EMPHASIS'),
          ('SWITCH_SELECTED', 'SWITCH_ON'), ('DANGER_DIALOG', 'DANGER_BUTTON_SURFACE'),
          ('POSTER_SUBTITLE', 'TEXT_SECONDARY'), ('POSTER_SIDE', 'TEXT_PRIMARY'),
          ('USAGE_CHARGE_BAND', 'STATUS_SUCCESS'), ('USAGE_BAND', 'SURFACE_STRONG')]


def build(src):
    out = {}
    for var, base in (('dark', 'DEFAULT_DARK'), ('light', 'DEFAULT_LIGHT')):
        p = palette(src, base)
        unknown = set(DESIGN[var]) - set(p)
        if unknown:
            raise SystemExit('%s: unknown roles %s' % (var, sorted(unknown)))
        p.update(DESIGN[var])
        fit(p)
        for role, other in FOLLOW:
            p[role] = p[other]
        out[var] = p
    return out


def render(pals):
    lines = ['/* GENERATED by gen_palette.py: edit that script, not this file. Dark, then light. */',
             'static uint32_t g_pal[2][THEME_CLR_COUNT] = {']
    for var in ('dark', 'light'):
        lines.append('    {')
        lines += ['        %-35s= 0x%06X,' % ('[THEME_CLR_%s]' % role, v) for role, v in pals[var].items()]
        lines.append('    },')
    return '\n'.join(lines + ['};', ''])


def main():
    text = render(build((APP / 'theme.c').read_text()))
    if '--check' in sys.argv[1:]:
        if not OUT.exists() or OUT.read_text() != text:
            raise SystemExit('palette.inc is stale: rerun gen_palette.py')
        return
    OUT.write_text(text)


if __name__ == '__main__':
    main()
