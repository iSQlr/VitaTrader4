/* Headless Astro drawing backend for host tests: every shape and text call is
 * checked for sane arguments and counted, nothing is drawn. Replaces
 * as_gfx_sdl.c and as_app.c, so the tests need no SDL and no window. */
#include "astro/astro.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct AsImage { int w, h; };
static AsGfxStats g_stats;
static int g_clip_depth, g_alpha_depth;
long as_null_calls;   /* shapes + text, for tests */

static void check(float v) { assert(isfinite(v)); }
static void rect(AsRect r) { check(r.x); check(r.y); check(r.w); check(r.h); as_null_calls++; }

bool as_gfx_init(SDL_Renderer *r, const char *root) { (void)r; (void)root; return true; }
void as_gfx_shutdown(void) {}
void as_gfx_begin_frame(void) { memset(&g_stats, 0, sizeof g_stats); }
void as_gfx_end_frame(void) { assert(g_clip_depth == 0 && g_alpha_depth == 0); }
SDL_Renderer *as_gfx_renderer(void) { return NULL; }
void as_gfx_flush(void) {}
SDL_Texture *as_image_sdl(const AsImage *img) { (void)img; return NULL; }
float as_dev_scale(void) { return 1.f; }
int as_dev_px(float v) { return (int)lroundf(v); }
const AsGfxStats *as_gfx_stats(void) { return &g_stats; }
const char *as_asset(const char *rel) {
    static char buf[1024];
    const char *root = getenv("ASTRO_ASSETS");
    snprintf(buf, sizeof buf, "%s/%s", root ? root : ".", rel);
    return buf;
}
void as_clear(AsColor c) { (void)c; }
void as_fill(AsRect r, float radius, AsColor c) { (void)c; check(radius); rect(r); }
void as_fill_v(AsRect r, float radius, AsColor a, AsColor b) { (void)a; (void)b; check(radius); rect(r); }
void as_fill_4(AsRect r, float radius, AsColor a, AsColor b, AsColor c, AsColor d) {
    (void)a; (void)b; (void)c; (void)d; check(radius); rect(r);
}
void as_stroke(AsRect r, float radius, float w, AsColor c) { (void)c; check(radius); check(w); rect(r); }
void as_shadow(AsRect r, float radius, float blur, float spread, AsColor c) {
    (void)c; check(radius); check(blur); check(spread); rect(r);
}
void as_glow(float cx, float cy, float rx, float ry, AsColor c) { (void)c; check(cx); check(cy); check(rx); check(ry); as_null_calls++; }
void as_circle(float cx, float cy, float r, AsColor c) { (void)c; check(cx); check(cy); check(r); as_null_calls++; }
void as_ring(float cx, float cy, float r, float w, AsColor c) { (void)c; check(cx); check(cy); check(r); check(w); as_null_calls++; }
void as_arc(float cx, float cy, float r, float w, float t0, float t1, AsColor c) {
    (void)c; check(cx); check(cy); check(r); check(w); check(t0); check(t1); as_null_calls++;
}
void as_line(float x0, float y0, float x1, float y1, float w, AsColor c) {
    (void)c; check(x0); check(y0); check(x1); check(y1); check(w); as_null_calls++;
}
void as_tri(float x0, float y0, float x1, float y1, float x2, float y2, AsColor c) {
    (void)c; check(x0); check(y0); check(x1); check(y1); check(x2); check(y2); as_null_calls++;
}
void as_polyline(const float *xy, int n, float w, AsColor c, bool closed) {
    (void)c; (void)closed; check(w);
    for (int i = 0; i < 2 * n; i++) check(xy[i]);
    as_null_calls++;
}
bool as_font_load(AsWeight w, const char *path) { (void)w; (void)path; return true; }
float as_text_w(const char *s, int px, AsWeight w) { (void)w; assert(s); return (float)strlen(s) * px * 0.55f; }
float as_text(const char *s, float x, float y, int px, AsWeight w, AsColor c, AsAlign al) {
    (void)c; (void)al; check(x); check(y); assert(px > 0 && px < 200);
    as_null_calls++;
    return as_text_w(s, px, w);
}
float as_text_fit(const char *s, float x, float y, float max_w, int px, AsWeight w, AsColor c, AsAlign al) {
    check(max_w);
    float tw = as_text(s, x, y, px, w, c, al);
    return tw < max_w ? tw : max_w;
}
float as_line_h(int px, AsWeight w) { (void)w; return px * 1.25f; }
float as_cap_h(int px, AsWeight w) { (void)w; return px * 0.7f; }
float as_ascent(int px, AsWeight w) { (void)w; return px * 0.95f; }
float as_text_center_y(float cy, int px, AsWeight w) { return cy - as_line_h(px, w) / 2; }
float as_text_wrap(const char *s, float x, float y, float max_w, int px, AsWeight w, AsColor c,
                   float leading, AsAlign al, int max_lines) {
    (void)leading; (void)max_lines;
    float tw = as_text(s, x, y, px, w, c, al);
    int lines = (int)(tw / (max_w > 1 ? max_w : 1)) + 1;
    return lines * as_line_h(px, w);
}
static AsImage *image(int w, int h) { AsImage *i = malloc(sizeof *i); i->w = w; i->h = h; return i; }
AsImage *as_image_load(const char *path, int max_side) { (void)path; return image(max_side, max_side); }
AsImage *as_image_rgba(const uint8_t *rgba, int w, int h) { assert(rgba && w > 0 && h > 0); return image(w, h); }
AsImage *as_image_load_round(const char *p, int w, int h, float r, bool cover) { (void)p; (void)r; (void)cover; return image(w, h); }
void as_image_free(AsImage *img) { free(img); }
bool as_image_update(AsImage *img, const uint8_t *rgba, int w, int h) { (void)rgba; return img && img->w == w && img->h == h; }
void as_image_size(const AsImage *img, int *w, int *h) { *w = img ? img->w : 0; *h = img ? img->h : 0; }
void as_image_smooth(AsImage *img, bool smooth) { (void)img; (void)smooth; }
void as_image(const AsImage *img, AsRect dst, float alpha) { (void)img; (void)alpha; rect(dst); }
void as_image_tint(const AsImage *img, AsRect dst, AsColor tint) { (void)img; (void)tint; rect(dst); }
AsColor as_image_color(const AsImage *img) { (void)img; AsColor c = { 128, 128, 128, 255 }; return c; }
uint8_t *as_rgba_load(const char *p, int m, int *w, int *h) { (void)p; (void)m; *w = *h = 0; return NULL; }
uint8_t *as_rgba_load_mem(const void *d, size_t n, int m, int *w, int *h) { (void)d; (void)n; (void)m; *w = *h = 0; return NULL; }
uint8_t *as_rgba_resize(const uint8_t *rgba, int w, int h, int dw, int dh, bool cover) {
    (void)rgba; (void)w; (void)h; (void)cover; return calloc((size_t)dw * dh, 4);
}
void as_rgba_round_corners(uint8_t *rgba, int w, int h, float radius) { (void)rgba; (void)w; (void)h; (void)radius; }
AsColor as_rgba_average(const uint8_t *rgba, int w, int h) { (void)rgba; (void)w; (void)h; AsColor c = { 0, 0, 0, 255 }; return c; }
void as_clip_push(AsRect r) { rect(r); g_clip_depth++; }
void as_clip_pop(void) { assert(g_clip_depth > 0); g_clip_depth--; }
void as_alpha_push(float a) { check(a); g_alpha_depth++; }
void as_alpha_pop(void) { assert(g_alpha_depth > 0); g_alpha_depth--; }
bool as_screenshot(const char *png_path) { (void)png_path; return false; }

/* as_app.h, without a window */
int as_battery_percent(bool *charging) { if (charging) *charging = false; return 76; }
void as_local_time(int *hour, int *minute) { *hour = 21; *minute = 40; }
bool as_clock_24h(void) { return true; }
void as_set_clock_24h(int on) { (void)on; }
uint64_t as_ticks_us(void) { static uint64_t t; return t += 16667; }
