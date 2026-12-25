/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, drawing: the whole screen as one picture in RAM, and only what changed sent to the panel.
 *
 * Dinghy's canvas (gfx.c, cv_px, CV_MAX = 240 x 240 here) is used as a frame buffer that keeps the picture: the
 * scenes (bonsai_scene.h) draw into it through a clip rectangle, so "this corner changed" is: set the clip to the
 * corner, draw the scene again (everything outside the clip costs next to nothing), send the corner. A rectangle
 * narrower than the screen is copied to a side buffer first, because the panel takes one unbroken run of pixels.
 * The screen's rules (docs/RULES.md, docs/API.md): draw only what changed; the DMA of the last strip may still read
 * its buffer, so g_begin() waits for it (lcd_sync, which runs LCD_IDLE meanwhile) before anything is drawn.
 *
 * Shapes take whole pixels, or sixteenths of a pixel where a "4" is in the name (scaled drawings): a pixel is
 * painted when its centre is inside. Alpha is 0..32 (32: opaque). g_stip stipples whatever is drawn while it is set
 * (the tree's foliage). Integers only. */

#define G_W 240
#define G_H 240
static int32_t gx0, gy0, gx1 = G_W, gy1 = G_H;  /* the clip: x0 <= x < x1, y0 <= y < y1 */

static void g_clip(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    gx0 = x0 < 0 ? 0 : x0; gy0 = y0 < 0 ? 0 : y0;
    gx1 = x1 > G_W ? G_W : x1; gy1 = y1 > G_H ? G_H : y1;
}
static void g_begin(void)                       /* before drawing: the last transfer has left the buffers */
{
    lcd_sync();
    cv_w = G_W; cv_h = G_H;                     /* (gfx.c's own calls stay inside the same buffer) */
}
static uint16_t g_rgb(uint32_t c) { return RGB((c >> 16) & 255u, (c >> 8) & 255u, c & 255u); }   /* 0xRRGGBB */
static uint32_t g_mix(uint32_t a, uint32_t b, uint32_t t)   /* 0xRRGGBB from a to b, t 0..256 */
{
    uint32_t r = ((a >> 16 & 255u) * (256u - t) + (b >> 16 & 255u) * t) >> 8;
    uint32_t g = ((a >> 8 & 255u) * (256u - t) + (b >> 8 & 255u) * t) >> 8;
    uint32_t bl = ((a & 255u) * (256u - t) + (b & 255u) * t) >> 8;
    return r << 16 | g << 8 | bl;
}
static uint16_t g_blend(uint16_t d, uint16_t c, uint32_t a)   /* RGB565 d toward c */
{
    uint32_t x = (d | (uint32_t)d << 16) & 0x07E0F81Fu, y = (c | (uint32_t)c << 16) & 0x07E0F81Fu;
    x = ((x * (32u - a) + y * a) >> 5) & 0x07E0F81Fu;   /* (the three fields apart, five spare bits each) */
    return (uint16_t)(x | x >> 16);
}
static uint32_t g_stip;                         /* 1, 2: only every other pixel is painted, a checkerboard (its two phases;
                                                 * opaque): stippled foliage. Set it, draw, set it back to 0 */
static void g_span(int32_t x0, int32_t x1, int32_t y, uint16_t c, uint32_t a)   /* x0 <= x < x1 on row y */
{
    uint16_t *p, sc = swap16(c);
    if (y < gy0 || y >= gy1) return;
    if (x0 < gx0) x0 = gx0;
    if (x1 > gx1) x1 = gx1;
    if (x0 >= x1) return;
    p = cv_px + (uint32_t)y * G_W + (uint32_t)x0;
    if (g_stip) {
        if ((((uint32_t)(x0 + y)) ^ g_stip) & 1u) { x0++; p++; }
        for (; x0 < x1; x0 += 2, p += 2) *p = sc;
        return;
    }
    if (a >= 32u) for (; x0 < x1; x0++) *p++ = sc;
    else for (; x0 < x1; x0++, p++) *p = swap16(g_blend(swap16(*p), c, a));
}
static void g_px(int32_t x, int32_t y, uint16_t c, uint32_t a) { g_span(x, x + 1, y, c, a); }
static void g_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c, uint32_t a)
{
    int32_t y1 = y + h > gy1 ? gy1 : y + h;
    if (y < gy0) y = gy0;
    for (; y < y1; y++) g_span(x, x + w, y, c, a);
}
/* an ellipse, centre and radii in 1/16 px; only rows above ybot4 (the half ellipses of the garden) */
static void g_ell4(int32_t cx, int32_t cy, int32_t rx, int32_t ry, int32_t ybot4, uint16_t c, uint32_t a)
{
    int32_t y, y0 = (cy - ry + 7) >> 4, y1 = ((cy + ry + 7) >> 4);
    if (rx < 8) rx = 8;                         /* at least a pixel */
    if (ry < 8) ry = 8;
    if (y0 < gy0) y0 = gy0;
    if (y1 > gy1) y1 = gy1;
    for (y = y0; y < y1; y++) {
        int32_t dy = y * 16 + 8 - cy, hw;
        if (y * 16 + 8 >= ybot4) break;
        if (dy <= -ry || dy >= ry) { if (ry > 8) continue; dy = 0; }
        hw = rx * (int32_t)bn_isqrt((uint32_t)(ry * ry - dy * dy)) / ry;
        g_span((cx - hw + 7) >> 4, ((cx + hw + 7) >> 4), y, c, a);
    }
}
static void g_disc(int32_t x, int32_t y, int32_t r, uint16_t c, uint32_t a)   /* whole pixels */
{
    g_ell4(x * 16 + 8, y * 16 + 8, r * 16 + 8, r * 16 + 8, 1 << 30, c, a);
}
static void g_disc4(int32_t x4, int32_t y4, int32_t r4, uint16_t c, uint32_t a) { g_ell4(x4, y4, r4, r4, 1 << 30, c, a); }
/* a polygon (even-odd), n points x y x y ... in 1/16 px */
#define G_MAXPT 40
static void g_poly4(const int32_t *p, uint32_t n, uint16_t c, uint32_t a)
{
    int32_t ymin = p[1], ymax = p[1], y, y0, y1;
    uint32_t i;
    for (i = 1; i < n; i++) { if (p[2u * i + 1u] < ymin) ymin = p[2u * i + 1u]; if (p[2u * i + 1u] > ymax) ymax = p[2u * i + 1u]; }
    y0 = (ymin + 7) >> 4; y1 = (ymax + 7) >> 4;
    if (y0 < gy0) y0 = gy0;
    if (y1 > gy1) y1 = gy1;
    for (y = y0; y < y1; y++) {
        int32_t xs[16], yc = y * 16 + 8;
        uint32_t k = 0, j;
        for (i = 0; i < n && k < 16u; i++) {
            int32_t ax = p[2u * i], ay = p[2u * i + 1u], bx = p[2u * ((i + 1u) % n)], by = p[2u * ((i + 1u) % n) + 1u], x;
            if ((ay <= yc) == (by <= yc)) continue;
            x = ax + (yc - ay) * (bx - ax) / (by - ay);
            for (j = k++; j && xs[j - 1u] > x; j--) xs[j] = xs[j - 1u];
            xs[j] = x;
        }
        for (j = 0; j + 1u < k; j += 2u) g_span((xs[j] + 7) >> 4, (xs[j + 1u] + 7) >> 4, y, c, a);
    }
}
static void g_rect4(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c, uint32_t a)   /* at least a pixel each way */
{
    int32_t px0 = (x0 + 7) >> 4, px1 = (x1 + 7) >> 4, py0 = (y0 + 7) >> 4, py1 = (y1 + 7) >> 4;
    if (px1 <= px0) { px0 = (x0 + x1) >> 5; px1 = px0 + 1; }
    if (py1 <= py0) { py0 = (y0 + y1) >> 5; py1 = py0 + 1; }
    g_rect(px0, py0, px1 - px0, py1 - py0, c, a);
}
/* a line w4 wide with round ends, 1/16 px */
static void g_line4(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w4, uint16_t c, uint32_t a)
{
    int32_t dx = x1 - x0, dy = y1 - y0, len, nx, ny, q[8];
    if (w4 <= 24) {                             /* a pixel wide: Bresenham */
        int32_t ax = x0 >> 4, ay = y0 >> 4, bx = x1 >> 4, by = y1 >> 4;
        int32_t ex = bx > ax ? bx - ax : ax - bx, sx = ax < bx ? 1 : -1, ey = by > ay ? ay - by : by - ay, sy = ay < by ? 1 : -1;
        int32_t err = ex + ey, guard = 700;
        while (guard--) {
            int32_t e2 = 2 * err;
            g_px(ax, ay, c, a);
            if (ax == bx && ay == by) break;
            if (e2 >= ey) { err += ey; ax += sx; }
            if (e2 <= ex) { err += ex; ay += sy; }
        }
        return;
    }
    len = (int32_t)bn_isqrt((uint32_t)(dx * dx + dy * dy));
    if (a >= 32u) { g_disc4(x0, y0, w4 / 2, c, a); g_disc4(x1, y1, w4 / 2, c, a); }   /* (see-through lines: square ends, no double paint) */
    if (!len) return;
    nx = -dy * (w4 / 2) / len; ny = dx * (w4 / 2) / len;
    q[0] = x0 + nx; q[1] = y0 + ny; q[2] = x1 + nx; q[3] = y1 + ny;
    q[4] = x1 - nx; q[5] = y1 - ny; q[6] = x0 - nx; q[7] = y0 - ny;
    g_poly4(q, 4, c, a);
}
static void g_ring(int32_t x, int32_t y, int32_t r, int32_t w, uint16_t c)   /* a circle's line, w wide, whole pixels */
{
    int32_t dy, ro = r * 16 + w * 8, ri = r * 16 - w * 8;
    for (dy = -(r + w); dy <= r + w; dy++) {
        int32_t d = dy * 16, ho, hi;
        if (d <= -ro || d >= ro) continue;
        ho = (int32_t)bn_isqrt((uint32_t)(ro * ro - d * d)) >> 4;
        hi = d <= -ri || d >= ri ? -1 : (int32_t)bn_isqrt((uint32_t)(ri * ri - d * d)) >> 4;
        if (hi < 0) g_span(x - ho, x + ho + 1, y + dy, c, 32);
        else { g_span(x - ho, x - hi, y + dy, c, 32); g_span(x + hi + 1, x + ho + 1, y + dy, c, 32); }
    }
}
/* text, blended onto what is there (gfx.c's cv_text blends onto black only); returns the end x */
static int32_t g_text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    for (; *s; s++) {
        uint32_t gi = glyph(f, (uint8_t)*s), gx, gy, w = f->bw[gi], bpr = (w + 1u) / 2u;
        const uint8_t *gd = f->data + f->off[gi];
        if (x + (int32_t)w >= gx0 && x - (int32_t)f->pad < gx1)
            for (gy = 0; gy < f->h; gy++) {
                if (y + (int32_t)gy < gy0 || y + (int32_t)gy >= gy1) continue;
                for (gx = 0; gx < w; gx++) {
                    uint32_t v = gd[gy * bpr + gx / 2u];
                    v = (gx & 1u) ? (v & 15u) : (v >> 4);
                    if (v) g_px(x - f->pad + (int32_t)gx, y + (int32_t)gy, c, v == 15u ? 32u : 2u * v + 1u);
                }
            }
        x += f->adv[gi];
    }
    return x;
}
static void g_text_c(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, uint16_t c) { g_text(cx - text_w(f, s) / 2, y, f, s, c); }

/* ---- what changed, and sending it */
typedef struct { int16_t x0, y0, x1, y1; } g_rect_t;
#define G_NDIRTY 6u
static g_rect_t g_dirty[G_NDIRTY];
static uint32_t g_ndirty;
static uint16_t g_side[240u * 64u] __attribute__((section(".pool")));   /* a narrow rectangle's pixels in one run */

static void g_touch(int32_t x0, int32_t y0, int32_t x1, int32_t y1)   /* this rectangle has to be drawn again */
{
    uint32_t i;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > G_W) x1 = G_W;
    if (y1 > G_H) y1 = G_H;
    if (x0 >= x1 || y0 >= y1) return;
    for (i = 0; i < g_ndirty; i++) {            /* one that touches it already: grow that one */
        g_rect_t *r = &g_dirty[i];
        if (x0 <= r->x1 && x1 >= r->x0 && y0 <= r->y1 && y1 >= r->y0) break;
    }
    if (i >= g_ndirty && g_ndirty < G_NDIRTY) {
        g_rect_t *r = &g_dirty[g_ndirty++];
        r->x0 = (int16_t)x0; r->y0 = (int16_t)y0; r->x1 = (int16_t)x1; r->y1 = (int16_t)y1;
        return;
    }
    if (i >= g_ndirty) i = 0;                   /* (the list is full: the first one takes it) */
    if (x0 < g_dirty[i].x0) g_dirty[i].x0 = (int16_t)x0;
    if (y0 < g_dirty[i].y0) g_dirty[i].y0 = (int16_t)y0;
    if (x1 > g_dirty[i].x1) g_dirty[i].x1 = (int16_t)x1;
    if (y1 > g_dirty[i].y1) g_dirty[i].y1 = (int16_t)y1;
}
static void g_send(int32_t x0, int32_t y0, int32_t x1, int32_t y1)   /* the buffer's rectangle to the panel */
{
    int32_t w = x1 - x0, rows = w == G_W ? 64 : (240 * 64) / w, y;
    for (y = y0; y < y1; y += rows) {
        int32_t h = y1 - y < rows ? y1 - y : rows, i, j;
        if (w == G_W) { lcd_blit(0, (uint32_t)y, G_W, (uint32_t)h, cv_px + (uint32_t)y * G_W); continue; }
        lcd_sync();                             /* (the last run may still be read from g_side) */
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++) g_side[j * w + i] = cv_px[(uint32_t)(y + j) * G_W + (uint32_t)(x0 + i)];
        lcd_blit((uint32_t)x0, (uint32_t)y, (uint32_t)w, (uint32_t)h, g_side);
    }
}
static void g_flush(void (*scene)(void))        /* draw each changed rectangle again and send it */
{
    uint32_t i, n = g_ndirty;
    g_rect_t r[G_NDIRTY];
    for (i = 0; i < n; i++) r[i] = g_dirty[i];
    g_ndirty = 0;
    for (i = 0; i < n; i++) {
        g_begin();
        g_clip(r[i].x0, r[i].y0, r[i].x1, r[i].y1);
        scene();
        g_send(r[i].x0, r[i].y0, r[i].x1, r[i].y1);
    }
    g_clip(0, 0, G_W, G_H);
}
