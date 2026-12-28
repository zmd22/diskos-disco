/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The themes that have a folder in ui/themes. The build writes the list (Makefile, THEMES). */
#include "theme_module.h"

#define THEME(name) extern const theme_module_t theme_##name;
#include "themes/list.inc"
#undef THEME
#define THEME(name) &theme_##name,
const theme_module_t *const theme_modules[] = {
#include "themes/list.inc"
    NULL
};
const theme_module_t *theme_module_id(int id) {
    for (int i = 0; theme_modules[i]; i++) if (theme_modules[i]->id == id) return theme_modules[i];
    return NULL;
}
