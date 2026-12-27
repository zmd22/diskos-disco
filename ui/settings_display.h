/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Where every setting is: LAYOUT names its page and label, and the order here is the order on the page, in every theme.
 * What people use most comes first, the second most important row last (one flick away), and rows about the same thing
 * stand together. The rules: docs/SETTINGS_TEMPLATE.md. TABLE retains saved keys, defaults and handlers. */
typedef struct {
    const char *key;                /* the row's cfg key ... */
    void (*apply)(int);             /* ... or, for one without a key, what it opens ... */
    const char *info;               /* ... or, for a read-only row, its label in TABLE */
    const char *page, *label;       /* label NULL: the one in TABLE */
} display_entry_t;
static const display_entry_t LAYOUT[] = {
    {"brightness", NULL, NULL, "Display", NULL},
    {"outdoor", NULL, NULL, "Display", "Outdoor mode"},
    {"theme_variant", NULL, NULL, "Display", "Light / dark"},
    {NULL, apply_grp_textlayout, NULL, "Display", "Text & layout"},
    {NULL, apply_grp_immersive, NULL, "Display", "Lyrics & Immersive"},
    {NULL, apply_grp_screenstandby, NULL, "Display", "Screensaver & lock"},
    {NULL, apply_shared_navigation, NULL, "Display", "Menus & gestures"},
    {NULL, apply_theme_settings, NULL, "Display", NULL},                    /* "Dunkel settings": display_label */
    {"theme_preset", NULL, NULL, "Display", NULL},

    {"font_size", NULL, NULL, "Text & layout", "Text size"},
    {"anim", NULL, NULL, "Text & layout", "Screen transitions"},
    {"disco_scroll", NULL, NULL, "Text & layout", "List motion"},
    {"null_scroll", NULL, NULL, "Text & layout", "List motion"},
    {CTL_CFG_ROT, NULL, NULL, "Text & layout", "Screen rotation"},

    {"lyrics_progressive", NULL, NULL, "Lyrics & Immersive", NULL},
    {"lyrics_estimate_words", NULL, NULL, "Lyrics & Immersive", NULL},
    {"imm_lyrics", NULL, NULL, "Lyrics & Immersive", "Immersive lyrics"},
    {"imm_scrub", NULL, NULL, "Lyrics & Immersive", NULL},
    {"imm_scrub_action", NULL, NULL, "Lyrics & Immersive", NULL},
    {"imm_style", NULL, NULL, "Lyrics & Immersive", "Immersive style"},

    {"saver_idx", NULL, NULL, "Screensaver & lock", "Screensaver delay"},
    {SAVER_STYLE_KEY, NULL, NULL, "Screensaver & lock", "Screensaver style"},
    {"zlock_src", NULL, NULL, "Screensaver & lock", NULL},
    {"zlock_tint", NULL, NULL, "Screensaver & lock", NULL},
    {"saver_gif", NULL, NULL, "Screensaver & lock", NULL},
    {"saver_gif_clock", NULL, NULL, "Screensaver & lock", NULL},
    {"lock_on_timeout", NULL, NULL, "Screensaver & lock", "Lock on timeout"},
    {"screenoff_idx", NULL, NULL, "Screensaver & lock", "Screen-off delay"},

    {NULL, apply_disco_menu, NULL, "Menus & gestures", "Menu items"},
    {NULL, apply_disco_qs_items, NULL, "Menus & gestures", "Quick Settings items"},
    {"qs_style", NULL, NULL, "Menus & gestures", "Quick Settings style"},
    {"disco_qs_style", NULL, NULL, "Menus & gestures", "Quick Settings layout"},
    {"null_qs_layout", NULL, NULL, "Menus & gestures", "Quick Settings layout"},
    {NULL, apply_shortcuts, NULL, "Menus & gestures", NULL},
    {"disco_side_pick", NULL, NULL, "Menus & gestures", "Navigation side"},
    {"null_side", NULL, NULL, "Menus & gestures", "Navigation side"},
    {"null_autohide", NULL, NULL, "Menus & gestures", "Menu timeout"},
    {NULL, apply_grp_discolayout, NULL, "Menus & gestures", "Gestures"},

    {"zune_main", NULL, NULL, "Gestures", NULL},
    {"zune_double", NULL, NULL, "Gestures", NULL},
    {"zune_hold", NULL, NULL, "Gestures", NULL},
    {"disco_nav_double", NULL, NULL, "Gestures", "Menu double tap"},
    {"null_nav_double", NULL, NULL, "Gestures", "Menu double tap"},
    {"disco_nav_hold", NULL, NULL, "Gestures", "Menu hold"},
    {"null_nav_hold", NULL, NULL, "Gestures", "Menu hold"},
    {"zune_nav_hold", NULL, NULL, "Gestures", NULL},
    {"disco_title_hold", NULL, NULL, "Gestures", "Title hold"},
    {"null_title_hold", NULL, NULL, "Gestures", "Title hold"},
    {"swipe_thresh", NULL, NULL, "Gestures", "Back-swipe distance"},

    {NULL, apply_grp_discocolours, NULL, "Theme settings", "Colours"},
    {NULL, apply_grp_musicscreen, NULL, "Theme settings", "Music screen"},
    {"tide_colours", NULL, NULL, "Theme settings", NULL},
    {"tide_controls", NULL, NULL, "Theme settings", NULL},
    {"tide_waves", NULL, NULL, "Theme settings", NULL},
    {"peek_colours", NULL, NULL, "Theme settings", NULL},
    {"peek_screen", NULL, NULL, "Theme settings", NULL},
    {"peek_controls", NULL, NULL, "Theme settings", NULL},
    {"peek_moves", NULL, NULL, "Theme settings", NULL},
    {"ring_controls", NULL, NULL, "Theme settings", NULL},
    {"ring_day", NULL, NULL, "Theme settings", NULL},
    {"blink_blinks", NULL, NULL, "Theme settings", NULL},
    {"blink_cover", NULL, NULL, "Theme settings", NULL},
    {"braun2_controls", NULL, NULL, "Theme settings", NULL},
    {"braun_layout", NULL, NULL, "Theme settings", NULL},
    {"classic_backlight", NULL, NULL, "Theme settings", NULL},
    {"classic_bars", NULL, NULL, "Theme settings", NULL},

    {NULL, apply_open_colorpick, NULL, "Colours", "Accent colour"},
    {"disco_progress", NULL, NULL, "Colours", "Progress colour"},
    {"disco_vol", NULL, NULL, "Colours", "Volume colours"},
    {"disco_eq", NULL, NULL, "Colours", "Equalizer colours"},
    {"disco_sheen", NULL, NULL, "Colours", "Rim sheen"},
    {"null_palette", NULL, NULL, "Colours", "Colour scheme"},
    {"null_drawer_state_colours", NULL, NULL, "Colours", "Menu colours"},
    {"np_style", NULL, NULL, "Theme settings", "Now Playing style"},

    {"disco_controls", NULL, NULL, "Music screen", NULL},
    {"null_controls", NULL, NULL, "Music screen", NULL},
    {"simple_background", NULL, NULL, "Music screen", NULL},
    {"null_music_background", NULL, NULL, "Music screen", NULL},
    {"np_font", NULL, NULL, "Music screen", "Track font"},
    {"null_music_fonts", NULL, NULL, "Music screen", "Track font"},
    {"disco_title_al", NULL, NULL, "Music screen", "Text alignment"},
    {"null_text_align", NULL, NULL, "Music screen", "Text alignment"},
    {"disco_prog_shape", NULL, NULL, "Music screen", "Progress shape"},
    {NULL, apply_grp_musicinfo, NULL, "Music screen", "Show on screen"},

    {"disco_clock", NULL, NULL, "Show on screen", "Clock"},
    {"null_clock", NULL, NULL, "Show on screen", "Clock"},
    {"clock_weather", NULL, NULL, "Show on screen", NULL},
    {"disco_times", NULL, NULL, "Show on screen", "Track times"},
    {"disco_trackno", NULL, NULL, "Show on screen", "Track number"},
    {"null_trackno", NULL, NULL, "Show on screen", "Track number"},
    {"null_music_album", NULL, NULL, "Show on screen", "Album"},
    {"simple_play_state", NULL, NULL, "Show on screen", NULL},
    {"simple_play_mode", NULL, NULL, "Show on screen", NULL},

    {"work_mode", NULL, NULL, "Playback", NULL},
    {"memory_play", NULL, NULL, "Playback", NULL},
    {"folder_jump", NULL, NULL, "Playback", NULL},
    {"up_next", NULL, NULL, "Playback", NULL},
    {"songsphere", NULL, NULL, "Playback", NULL},
    {NULL, apply_sleep_settings, NULL, "Playback", NULL},
    {"sleep_idx", NULL, NULL, "Sleep timer", "Duration"},
    {"sleep_action", NULL, NULL, "Sleep timer", NULL},

    {NULL, apply_eq_custom, NULL, "Audio", NULL},
    {"max_vol", NULL, NULL, "Audio", NULL},
    {"audio_gain", NULL, NULL, "Audio", NULL},
    {"balance", NULL, NULL, "Audio", NULL},
    {"replay_gain", NULL, NULL, "Audio", NULL},
    {"gapless", NULL, NULL, "Audio", NULL},
    {"audio_filter", NULL, NULL, "Audio", NULL},
    {"audio_dre", NULL, NULL, "Audio", NULL},
    {NULL, NULL, "DSD Output", "Audio", NULL},
    {"spdif", NULL, NULL, "Audio", NULL},
    {NULL, apply_workmode, NULL, "Audio", NULL},

    {NULL, apply_rescan, NULL, "Library", NULL},
    {"rescan_charging", NULL, NULL, "Library", NULL},
    {NULL, apply_import_m3u, NULL, "Library", NULL},
    {NULL, apply_grp_smart, NULL, "Library", NULL},
    {"hide_dups", NULL, NULL, "Library", NULL},
    {"artist_class", NULL, NULL, "Library", NULL},
    {"library_seeking", NULL, NULL, "Library", NULL},
    {"track_numbers", NULL, NULL, "Library", "Album track numbers"},
    {"artcache", NULL, NULL, "Library", "Artwork cache"},
    {"album_view", NULL, NULL, "Library", NULL},

    {"smart_on", NULL, NULL, "Smart Playlists", "Use (experimental)"},
    {NULL, apply_sound_scan, NULL, "Smart Playlists", NULL},
    {"smart_charging", NULL, NULL, "Smart Playlists", NULL},
    {"smart_speed", NULL, NULL, "Smart Playlists", NULL},
    {"smart_len", NULL, NULL, "Smart Playlists", NULL},
    {"smart_count", NULL, NULL, "Smart Playlists", NULL},
    {"smart_follow", NULL, NULL, "Smart Playlists", NULL},

    {NULL, apply_wifi, NULL, "Connectivity", NULL},
    {NULL, apply_ma_group, NULL, "Connectivity", NULL},
    {DISCFW_CFG_MPD_NET, NULL, NULL, "Connectivity", NULL},
    {NULL, apply_grp_onlineextras, NULL, "Connectivity", "Online services"},
    {"bt_wifi_quiet", NULL, NULL, "Connectivity", NULL},
    {"bt_aptx", NULL, NULL, "Connectivity", NULL},
    {"bt_codec", NULL, NULL, "Connectivity", NULL},
    {"bt_codec_dfw", NULL, NULL, "Connectivity", NULL},
    {NULL, apply_bluetooth_connection, NULL, "Connectivity", NULL},

    {"ma_on", NULL, NULL, "Sendspin", NULL},
    {NULL, apply_ma_server, NULL, "Sendspin", NULL},
    {NULL, apply_ma_name, NULL, "Sendspin", NULL},
    {"ma_delay_ms", NULL, NULL, "Sendspin", NULL},
    {NULL, apply_ma_pair, NULL, "Sendspin", NULL},
    {NULL, apply_ma_token, NULL, "Sendspin", NULL},
    {"ma_unpaired", NULL, NULL, "Sendspin", NULL},
    {NULL, apply_ma_forget, NULL, "Sendspin", NULL},

    {"online_art", NULL, NULL, "Online services", "Online album art"},
    {"online_lyrics", NULL, NULL, "Online services", "Online lyrics"},
    {"autotag", NULL, NULL, "Online services", NULL},
    {"weather_on", NULL, NULL, "Online services", "Weather"},

    {NULL, apply_battery, NULL, "Battery & power", NULL},
    {"clock_batt_pct", NULL, NULL, "Battery & power", NULL},
    {"charge_protect", NULL, NULL, "Battery & power", NULL},
    {NULL, apply_grp_charging, NULL, "Battery & power", NULL},
    {"idle_off_idx", NULL, NULL, "Battery & power", NULL},
    {NULL, apply_restart, NULL, "Battery & power", NULL},
    {NULL, apply_shutdown, NULL, "Battery & power", NULL},

    {"charge_limit", NULL, NULL, "Charging", NULL},
    {CHARGE_ONCE, NULL, NULL, "Charging", NULL},
    {"charge_gentle", NULL, NULL, "Charging", NULL},
    {"charge_heat", NULL, NULL, "Charging", NULL},

#ifdef DISKOS_DISCFW
    {NULL, system_discfw_update_open, NULL, "System", NULL},
#else
    {NULL, system_update_sd_open, NULL, "System", NULL},
#endif
    {"language", NULL, NULL, "System", NULL},
    {NULL, apply_grp_datetime, NULL, "System", NULL},
    {NULL, apply_volkeys_group, NULL, "System", NULL},
    {"boot_default", NULL, NULL, "System", NULL},
    {NULL, apply_grp_help, NULL, "System", NULL},
    {NULL, apply_howto, NULL, "Help", NULL},                                /* in System itself where it would be Help's only row */
    {"disco_hints", NULL, NULL, "Help", "Interaction hints"},
    {NULL, apply_hints_reset, NULL, "Help", NULL},
    {NULL, apply_debug_mode, NULL, "System", NULL},
    {NULL, system_reset_open, NULL, "System", NULL},
    {NULL, apply_grp_about, NULL, "System", NULL},

    {"auto_time", NULL, NULL, "Date & Time", NULL},
    {"tz_idx", NULL, NULL, "Date & Time", NULL},
    {NULL, apply_open_datetime, NULL, "Date & Time", NULL},
    {"time_24h", NULL, NULL, "Date & Time", NULL},

    {"key_single", NULL, NULL, "Volume Keys", NULL},
    {"key_double", NULL, NULL, "Volume Keys", NULL},
    {"key_long", NULL, NULL, "Volume Keys", NULL},

    {NULL, NULL, "Version", "About", NULL},
    {NULL, NULL, "Temperature", "About", NULL},
    {NULL, system_about_open, NULL, "About", NULL},
};
#define N_LAYOUT ((int)(sizeof LAYOUT / sizeof *LAYOUT))

/* The setting's place in LAYOUT, or -1: a row in TABLE without one is not shown (settings_test_manifest reports it). */
static int layout_index(const setting_t *s) {
    for (int i = 0; i < N_LAYOUT; i++) {
        const display_entry_t *d = &LAYOUT[i];
        if (d->key ? s->cfg_key && !strcmp(d->key, s->cfg_key) :
            d->apply ? s->type == ST_ACTION && s->apply == d->apply :
            s->type == ST_READONLY && !strcmp(s->label, d->info)) return i;
    }
    return -1;
}
/* Interaction hints exist in these themes only */
static int has_hints(void) {
    return th_disco_family() || th_null();
}
/* A Gestures page of its own: the others have only the back-swipe, which then stands in Menus & gestures */
static int has_gestures(void) {
    return th_disco_family() || th_null() || th_zune();
}
/* Braun and Stone have two settings of their own, too few for pages; Zune has one, which stands in Display */
static int has_music_page(void) {
    return (th_disco_family() && !own_theme()) || th_null();
}
/* Tide and Blink: water or a tongue is the progress, the volume fills the screen, and the cover gives the colours. What only shapes the bars, arcs
 * and backgrounds of the other Disco themes has nothing to act on there. */
static int own_hidden(const setting_t *s) {
    static const char *const keys[] = {"disco_controls", "simple_background", "simple_play_state", "simple_play_mode", "np_font", "np_style",
        "disco_title_al", "disco_progress", "disco_prog_shape", "disco_sheen", "disco_eq", "disco_vol", "disco_side_pick", "disco_qs_style",
        "disco_scroll"};
    if (s->apply == apply_open_colorpick || s->apply == apply_grp_musicscreen ||
        s->apply == apply_grp_discocolours) return 1;
    if (s->cfg_key) for (size_t i = 0; i < sizeof keys/sizeof keys[0]; i++) if (!strcmp(s->cfg_key, keys[i])) return 1;
    return 0;
}
static int display_variant_hidden(const setting_t *s) {
    if (s->cfg_key && !strcmp(s->cfg_key, "saver_gif_clock") && !gif_saver_chosen()) return 1;   /* no GIF, nothing to put it on */
    if (own_theme() && own_hidden(s)) return 1;
    if (s->cfg_key && !strncmp(s->cfg_key, "tide_", 5) && !th_tide()) return 1;
    if (s->cfg_key && !strncmp(s->cfg_key, "peek_", 5) && !th_peek()) return 1;
    if (s->cfg_key && !strncmp(s->cfg_key, "ring_", 5) && !th_ring()) return 1;
    if (s->cfg_key && ((!strncmp(s->cfg_key, "blink_", 6) && !th_blink()) || (th_blink() && (!strcmp(s->cfg_key, "disco_times") || !strcmp(s->cfg_key, "disco_title_hold"))))) return 1;
    if (th_braun() && s->cfg_key && (!strcmp(s->cfg_key, "np_style") || !strcmp(s->cfg_key, "disco_qs_style"))) return 1;
    if (th_braun() && s->apply == apply_open_colorpick) return 1;   /* Braun: a fixed orange accent, so no picker */
    if (s->cfg_key && (!strcmp(s->cfg_key, "braun2_controls") || !strcmp(s->cfg_key, "braun_layout")) && !th_braun()) return 1;   /* Braun Music options, only there */
    if (s->cfg_key && !th_classic() && (!strcmp(s->cfg_key, "classic_backlight") || !strcmp(s->cfg_key, "classic_bars"))) return 1;
    if (th_classic() && (s->apply == apply_open_colorpick || s->apply == apply_grp_musicscreen)) return 1;   /* Classic: ink accent, one Music layout */
    if (th_classic() && s->cfg_key && (!strcmp(s->cfg_key, "np_style") || !strcmp(s->cfg_key, "qs_style"))) return 1;
    if (s->cfg_key && th_zune() && !strcmp(s->cfg_key, "np_style")) return 1;
    if (s->cfg_key && !th_zune() && !strncmp(s->cfg_key, "zune_", 5)) return 1;
    if (s->cfg_key && !th_zune() && (!strcmp(s->cfg_key, "zune_nav_hold") || !strncmp(s->cfg_key, "zlock_", 6))) return 1;
    static const struct{
        const char *common, *null_key;
    } pairs[] = {
        {"simple_background", "null_music_background"}, {"disco_controls", "null_controls"},
        {"np_font", "null_music_fonts"}, {"disco_title_al", "null_text_align"},
        {"disco_clock", "null_clock"}, {"disco_trackno", "null_trackno"},
        {"disco_qs_style", "null_qs_layout"}, {"disco_side_pick", "null_side"},
        {"disco_title_hold", "null_title_hold"}, {"disco_nav_double", "null_nav_double"},
        {"disco_nav_hold", "null_nav_hold"}, {"disco_scroll", "null_scroll"}
    };
    if (!s->cfg_key) return 0;
    for (size_t i = 0; i < sizeof pairs/sizeof pairs[0]; i++) if (!strcmp(s->cfg_key, th_null() ? pairs[i].common : pairs[i].null_key)) return 1;
    return 0;
}
static const char *display_disabled_reason(const setting_t *s) {
    const char *k = s->cfg_key ? s->cfg_key : "";
    if (s->apply == apply_sound_scan && !sonic_enabled()) return "Turn on Smart Playlists first.";
    if (!strcmp(k, "zune_nav_hold") && !th_zune()) return "This action belongs to the Zune main menu.";
    if (!strcmp(k, "imm_scrub_action") && !simple_cfg_get_int("imm_scrub", 0)) return "Enable Circular control first.";
    if (s->apply == apply_open_colorpick && (th_null() || th_braun())) return accent_disabled_reason();
    if (!strcmp(k, "disco_qs_style") && th_zune()) return "Zune uses six circular quick actions. Choose and reorder them in Items.";
    if (!strcmp(k, "theme_variant") && th_null()) return "Null uses a fixed dark appearance. Choose a colour scheme instead.";
    if (!strcmp(k, "null_side")) return "Null keeps its navigation on the right.";
    if ((!strcmp(k, "zlock_src") || !strcmp(k, "zlock_tint")) && !th_zune()) return "This option belongs to the Zune lock screen.";
    if (!strcmp(k, "null_palette") && !th_null()) return "Colour schemes are specific to Null. Use light/dark and accent settings for this theme.";
    if (!strncmp(k, "null_", 5) && !th_null()) return "This option is available in Null.";
    if (!strcmp(k, "simple_background") && !th_simple()) return "This theme uses its own artwork background.";
    if (!strncmp(k, "simple_play_", 12) && !th_simple()) return "These indicators belong to the Squash music screen.";
    if (!strcmp(k, SAVER_STYLE_KEY) && gif_saver_chosen()) return "A screensaver GIF is on. Turn it off to use a style.";
    if ((!strcmp(k, "np_style") || !strcmp(k, "disc_colour")) && (th_disco_family() || th_null())) return "This theme uses its own Music and startup design.";
    if (th_dunkel()) {
        if (!strcmp(k, "disco_sheen")) return "Dunkel draws no borders.";
        if (!strcmp(k, "disco_side_pick")) return "Dunkel keeps its menu at the bottom and Next up at the right edge.";
        if (!strcmp(k, "disco_qs_style")) return "Dunkel uses its own Quick settings layout.";
    }
    if (th_simple() && !th_dunkel()) {
        if (!strcmp(k, "disco_controls")) return "Squash uses gesture controls on its Music screen.";
        if (!strcmp(k, "disco_sheen")) return "Squash uses its own border styling.";
        if (!strcmp(k, "disco_side_pick")) return "Squash keeps its navigation on the right.";
        if (!strcmp(k, "disco_qs_style")) return "Squash uses its own fixed Quick settings layout.";
    }
    if (!th_disco_family() && !strncmp(k, "disco_", 6) && strcmp(k, "disco_hints")) return "This option controls the Disco and Squash layout.";
    if (!th_disco_family() && !th_null() && (s->apply == apply_disco_menu || !strcmp(k, "np_font"))) return "This option belongs to the Disco, Squash and Null music/navigation layouts.";
    if (!th_disco_family() && !th_null() && (s->apply == apply_hints_reset || !strcmp(k, "disco_hints"))) return "Interaction hints are available in Disco, Squash and Null.";
    return NULL;
}
static int display_blocked(const setting_t *s) {
    const char *reason = display_disabled_reason(s);
    if (reason) {
        ui_toast(reason);
        return 1;
    }
    return 0;
}
/* names of pages that were elsewhere before: a caller asking for one gets the page its rows are on now */
static const char *display_group_alias(const char *g) {
    static const struct {
        const char *old, *page;
    } aliases[] = {
        {"Network", "Connectivity"}, {"MA Sendspin", "Sendspin"}, {"Power", "Battery & power"},
        {"Appearance", "Colours"}, {"Navigation", "Menus & gestures"}, {"Standby", "Screensaver & lock"},
        {"Immersive", "Lyrics & Immersive"}, {"Library appearance", "Library"}, {"Maintenance", "System"}, {"Controls", "System"}
    };
    for (size_t i = 0; i < sizeof aliases/sizeof aliases[0]; i++) if (!strcmp(g, aliases[i].old)) return aliases[i].page;
    return g;
}

static const char *settings_page_title(const char *page) {
    if (strcmp(page, "Theme settings")) return page;
    if (th_disco()) return "Disco settings";
    if (th_tide()) return "Tide settings";
    if (th_blink()) return "Blink settings";
    if (th_peek()) return "Peek settings";
    if (th_ring()) return "Ring settings";
    if (th_dunkel()) return "Dunkel settings";
    if (th_simple()) return "Squash settings";
    if (th_null()) return "Null settings";
    if (th_zune()) return "Zune settings";
    if (th_classic()) return "Graphite settings";
    if (th_braun()) return "Braun settings";
    return theme_custom_active() ? "Custom settings" : "Stone settings";
}
/* The page's name in the header line, where the round glass leaves room for about 14 letters. */
static const char *settings_page_heading(const char *page) {
    static const char *const SHORT[][2] = {
        {"Screensaver & lock", "Screensaver"}, {"Menus & gestures", "Menus"},
        {"Lyrics & Immersive", "Lyrics"}, {"Show on screen", "On screen"}, {"Online services", "Online"}, {"Smart Playlists", "Smart lists"}, {"Battery & power", "Battery"}};
    for (size_t i = 0; i < sizeof SHORT / sizeof SHORT[0]; i++) if (!strcmp(page, SHORT[i][0])) return SHORT[i][1];
    return settings_page_title(page);
}
/* The page a row is on, NULL when it has none. LAYOUT's, except where that page would hold just this one row. */
static const char *settings_page(const setting_t *s) {
    int at = layout_index(s);
    if (at < 0) return NULL;
    const char *page = LAYOUT[at].page;
    if (!strcmp(page, "Colours") && !has_music_page()) return th_zune() ? "Display" : "Theme settings";
    if (s->apply == apply_grp_musicinfo && own_theme()) return "Theme settings";
    if (s->apply == apply_howto && !has_hints()) return "System";
    if (!strcmp(page, "Gestures") && !has_gestures()) return "Menus & gestures";
    return page;
}
static const char *display_label(const setting_t *s) {
    if (s->apply == apply_theme_settings) return settings_page_title("Theme settings");
    int at = layout_index(s);
    return at >= 0 && LAYOUT[at].label ? LAYOUT[at].label : s->label;
}
