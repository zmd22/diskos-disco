/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SS_MOOD_H
#define SS_MOOD_H
#include <stdint.h>
typedef struct {
    float r, g, b;
} rgbf;
rgbf sphere_mood(float x, float y);
void sphere_mood_rgb(float x, float y, uint8_t rgb[3]);
const char *sphere_mood_name(float x, float y);
#endif
