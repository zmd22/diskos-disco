/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Hide irrelevant theme rows, but retain dependency-blocked controls. */
static int settings_hidden(const setting_t *s) {
    const char *k = s->cfg_key ? s->cfg_key : "";
    const char *reason = display_disabled_reason(s);
    if (reason && strcmp(k, "imm_scrub_action") && strcmp(k, CTL_CFG_ROT)) return 1;
    if (ON_DISCFW) {                                           /* FiiO's own: there is nothing here for them to switch */
        static const char *const FIIO[] = { "boot_default",   /* no other interface to start */
            "audio_gain",                                      /* no player command for it */
            "gapless",                                         /* always on */
            "folder_jump" };                                   /* FiiO's player did it */
        for (unsigned i = 0; i < sizeof FIIO / sizeof *FIIO; i++) if (!strcmp(k, FIIO[i])) return 1;
        if (!strcmp(s->label, "DSD Output")) return 1;         /* no DSD */
    }
    if (!ON_DISCFW && !strcmp(k, DISCFW_CFG_MPD_NET)) return 1;   /* FiiO's player is not MPD */
    /* FiiO's player only has the 80 % switch; discfw has a page of charging settings */
    if (ON_DISCFW ? !strcmp(k, "charge_protect") : s->apply == apply_grp_charging || !strncmp(k, "charge_", 7) && strcmp(k, "charge_protect")) return 1;
    /* discfw has aptX built in, always quietens Wi-Fi, and picks the codec for each headphone */
    if (ON_DISCFW ? !strcmp(k, "bt_codec") || !strcmp(k, "bt_aptx") || !strcmp(k, "bt_wifi_quiet") : !strcmp(k, "bt_codec_dfw")) return 1;
    if (!strcmp(k, "outdoor") && th_zune()) return 1;                         /* theme.c: Zune never enters it */
    if (!strcmp(k, "theme_variant") && th_dunkel()) return 1;                  /* always dark, or the cover's own colours */
    if (!strcmp(k, "disco_times") && !th_disco_family()) return 1;
    if ((!strcmp(k, "clock_weather") || !strcmp(k, "clock_batt_pct")) && !has_hints()) return 1;
    if (!strcmp(k, "saver_style") && theme_preset() != THEME_PRESET_RING && theme_preset() != THEME_PRESET_STONE && !theme_custom_active()) return 1;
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
    for (int i = 0; i < N_SETTINGS; i++) {
        const setting_t *s = &TABLE[i];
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
