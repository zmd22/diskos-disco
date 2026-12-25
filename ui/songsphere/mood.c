/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The mood map: a colour and a name for every spot (x: Dark -1 .. Bright +1, y: Calm -1 .. Energetic +1). */
#include "mood.h"
#include <math.h>

/* N Energetic coral, S Calm sky blue, E Bright gold, W Dark violet; corners blend; the middle softens to grey */
rgbf sphere_mood(float x, float y) {
    static const rgbf N = { 255, 86, 64 }, S = { 40, 170, 245 }, E = { 255, 206, 40 }, W = { 120, 60, 235 }, C = { 200, 196, 214 };
    const rgbf NE = { 255, 146, 52 }, NW = { 207, 63, 150 }, SE = { 70, 215, 160 }, SWc = { 60, 70, 200 };
    float u = (x + 1) / 2, v = (y + 1) / 2;
    rgbf top = { NW.r + (NE.r - NW.r) * u, NW.g + (NE.g - NW.g) * u, NW.b + (NE.b - NW.b) * u };
    rgbf bot = { SWc.r + (SE.r - SWc.r) * u, SWc.g + (SE.g - SWc.g) * u, SWc.b + (SE.b - SWc.b) * u };
    rgbf c = { bot.r + (top.r - bot.r) * v, bot.g + (top.g - bot.g) * v, bot.b + (top.b - bot.b) * v };
    float ax = fabsf(x) > fabsf(y) ? fabsf(x) - fabsf(y) : 0, ay = fabsf(y) > fabsf(x) ? fabsf(y) - fabsf(x) : 0;
    const rgbf *px = x > 0 ? &E : &W, *py = y > 0 ? &N : &S;
    c.r += (px->r - c.r) * ax * 0.6f + (py->r - c.r) * ay * 0.6f;
    c.g += (px->g - c.g) * ax * 0.6f + (py->g - c.g) * ay * 0.6f;
    c.b += (px->b - c.b) * ax * 0.6f + (py->b - c.b) * ay * 0.6f;
    float r = sqrtf(x * x + y * y), k = (1 - r) * (1 - r) * 0.55f;
    c.r += (C.r - c.r) * k;
    c.g += (C.g - c.g) * k;
    c.b += (C.b - c.b) * k;
    float gr = (c.r + c.g + c.b) / 3;
    c.r = fminf(255, fmaxf(0, gr + (c.r - gr) * 1.3f));
    c.g = fminf(255, fmaxf(0, gr + (c.g - gr) * 1.3f));
    c.b = fminf(255, fmaxf(0, gr + (c.b - gr) * 1.3f));
    return c;
}
void sphere_mood_rgb(float x, float y, uint8_t rgb[3]) {
    rgbf c = sphere_mood(x, y);
    rgb[0] = (uint8_t)c.r;
    rgb[1] = (uint8_t)c.g;
    rgb[2] = (uint8_t)c.b;
}
const char *sphere_mood_name(float x, float y) {
    if (sqrtf(x * x + y * y) < 0.25f) return "Balanced";
    float a = atan2f(y, x) * 57.29578f;
    if (a < 0) a += 360;
    static const char *const N8[8] = { "Bright", "Euphoric", "Energetic", "Intense", "Dark", "Melancholic", "Calm", "Relaxed" };
    return N8[((int)((a + 22.5f) / 45)) % 8];
}

