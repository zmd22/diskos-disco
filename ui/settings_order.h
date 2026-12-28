/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Hide irrelevant theme rows, but retain dependency-blocked controls. */
static int settings_hidden(const setting_t *s) {
    const char *k = s->cfg_key ? s->cfg_key : "";
    const char *reason = display_disabled_reason(s);
    if (reason && strcmp(k, "imm_scrub_action") && strcmp(k, CTL_CFG_ROT)) return 1;
    if (!strcmp(k, "outdoor") && th_zune()) return 1;                         /* theme.c: Zune never enters it */
    if (!strcmp(k, "theme_variant") && th_dunkel()) return 1;                  /* always dark, or the cover's own colours */
    if (!strcmp(k, "disco_times") && !th_disco_family()) return 1;
    if ((!strcmp(k, "clock_weather") || !strcmp(k, "clock_batt_pct")) && !has_hints()) return 1;
    /* Up Next: a button on these themes' Home, and holding Queue on their Now Playing */
    if (!strcmp(k, "up_next") && (has_hints() || th_zune() || th_braun())) return 1;
    if (s->apply == apply_theme_settings && th_zune()) return 1;                /* its one setting, the accent, is in Display */
    if (s->apply == apply_grp_discolayout && !has_gestures()) return 1;
    if (s->apply == apply_disco_menu && !has_hints()) return 1;
    if ((s->apply == apply_grp_musicscreen || s->apply == apply_grp_discocolours) && !has_music_page()) return 1;
    if (s->apply == apply_grp_musicinfo && !has_hints()) return 1;
    if (s->apply == apply_grp_help && !has_hints()) return 1;
    return 0;
}
static int setting_is_onoff(const setting_t *s) {
    return s->type == ST_TOGGLE || ((s->type == ST_CYCLER || s->type == ST_CHOICE) &&
        s->nopts == 2 && !strcmp(s->opts[0], "Off") && !strcmp(s->opts[1], "On"));
}
/* A page's rows in LAYOUT's order. Zune's accent colour takes the place of the "Zune settings" it stands in for. */
static int setting_rank(const setting_t *s) {
    if (th_zune() && s->apply == apply_open_colorpick)
        for (int i = 0; i < N_LAYOUT; i++) if (LAYOUT[i].apply == apply_theme_settings) return i;
    return layout_index(s);
}
static int settings_collect(const char *group, int indices[N_SETTINGS]) {
    int count = 0, rank[N_SETTINGS];
    for (int i = 0; i < settings_count(); i++) {
        const setting_t *s = setting_at(i);
        const char *page = settings_page(s);
        if (!page || strcmp(page, group) || display_variant_hidden(s) || settings_hidden(s)) continue;
        int r = setting_rank(s), at = count++;
        for (; at > 0 && r < rank[at-1]; at--) {
            indices[at] = indices[at-1];
            rank[at] = rank[at-1];
        }
        indices[at] = i;
        rank[at] = r;
    }
    return count;
}
