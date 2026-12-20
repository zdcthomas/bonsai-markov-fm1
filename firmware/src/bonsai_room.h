/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the room the tree stands in, and the watering can: after the prototype's drawRoom, drawCan and
 * drawWater (PROTOTYPE-bonsai-markov.html), in integers, one row up (its y - 1 is ours), drawn through the clip
 * like everything else (bonsai_draw.h).
 *
 *   the wall, the table       darker at night
 *   the window, top right     the sky by the time of day, the sun and the moon on an arc, stars; the weather in it:
 *                             clouds that drift, rain on the glass, fog, snow and frost in the corners, leaves in
 *                             the wind, lightning; sunlight falling on the wall
 *   the can                   bronze, on the table; picked up (REC) it rises and opens: the notes are numbered drops
 *                             in it, and poured they fly to the pot one by one
 *
 * Time. A day is 16 bars while the transport plays (the sky's phase is the transport's step); stopped, the sky
 * stands still, and SEQ runs it on to the next morning in 1.8 s. What moves in the window moves by fm1_ms; the main
 * loop (dinghy.c) asks for the window alone to be drawn again a few times a second, and for the whole room only when
 * the light changes. Differs from the prototype: lightning lights the window only (not the room), and the drops'
 * numbers are in a 5 x 7 type of their own (Dinghy's 16 px font does not fit a drop). */

#define WX 142                                  /* the window's glass */
#define WY 23
#define WW 86
#define WH 76
#define PH_ONE 65536                            /* the sky's phase: 0 sunrise, 0.64 sunset, 1 the next sunrise */

static uint32_t sky_ph = 11796;                 /* 0.18: a morning */
static uint32_t sky_from, sky_span, sky_start;  /* SEQ: running on to the next morning (sky_start 0: not) */
static uint32_t can_start, drop_at;             /* ms | 1: the can was picked up, the last note fell in (pour_start: the pour began) */

static int32_t smooth8(int32_t a, int32_t b, int32_t x)   /* 0..256 between a and b, eased */
{
    int32_t t = x <= a ? 0 : x >= b ? 256 : (x - a) * 256 / (b - a);
    return (t * t * (768 - 2 * t)) >> 16;
}
static uint32_t sky_phase(void)
{
    if (clk_run) return (bd_step & 255u) << 8;
    if (sky_start) {
        int32_t e = smooth8(0, 1800, (int32_t)(fm1_ms - sky_start));
        return (sky_from + ((sky_span * (uint32_t)e) >> 8)) & 65535u;
    }
    return sky_ph;
}
static int32_t sky_night(uint32_t ph)           /* 0..256 */
{
    return (smooth8(38011, 45875, (int32_t)ph) * (256 - smooth8(60948, 65536, (int32_t)ph))) >> 8;   /* 0.58..0.7, 0.93..1 */
}
static const uint8_t OVERCAST[BN_NWEATHER] = {38, 0, 179, 77, 230, 90, 230};   /* of 256 */
static const uint8_t CLOUDS[BN_NWEATHER][2] = {{2, 5}, {1, 4}, {5, 7}, {3, 26}, {0, 0}, {2, 3}, {6, 14}};   /* how many, px a second */
static uint32_t room_night;                     /* the night now, for the colours below */
static uint32_t nt(uint32_t rgb) { return g_mix(rgb, 0x060a1e, room_night * 107u >> 8); }   /* night falls over the room: 0.42 */
static uint16_t ntc(uint32_t day, uint32_t night) { return g_rgb(nt(g_mix(day, night, room_night))); }

static int room_flash(void) { return bs.weather == BN_STORM && fm1_ms % 6500u < 130u; }

static void window_draw(uint32_t ph)
{
    static const uint32_t SKY[7][3] = {         /* phase, the sky's top, its horizon */
        {0, 0x3a3466, 0xe8956a}, {5243, 0x6fa7dc, 0xcfe3ef}, {32768, 0x5f9bd6, 0xbcd8ec}, {39322, 0x56508a, 0xf0a060},
        {45875, 0x151b3a, 0x2c2a50}, {61604, 0x0b1026, 0x1a1d3a}, {65536, 0x3a3466, 0xe8956a}};
    int32_t cx0 = gx0, cy0 = gy0, cx1 = gx1, cy1 = gy1, y, x;
    uint32_t w = bs.weather % BN_NWEATHER, oc = OVERCAST[w], night = room_night, i = 0, t, top, bot, grey, now = fm1_ms, k;
    g_clip(gx0 > WX ? gx0 : WX, gy0 > WY ? gy0 : WY, gx1 < WX + WW ? gx1 : WX + WW, gy1 < WY + WH ? gy1 : WY + WH);
    if (gx0 < gx1 && gy0 < gy1) {
        while (i < 5u && ph > SKY[i + 1u][0]) i++;
        t = (ph - SKY[i][0]) * 256u / (SKY[i + 1u][0] - SKY[i][0]);
        grey = g_mix(0x9aa3ab, 0x1c2028, night);
        top = nt(g_mix(g_mix(SKY[i][1], SKY[i + 1u][1], t), grey, oc * 205u >> 8));
        bot = nt(g_mix(g_mix(SKY[i][2], SKY[i + 1u][2], t), grey, oc * 205u >> 8));
        for (y = gy0; y < gy1; y++) {           /* the sky, dithered (two colours a row, in turn) */
            uint32_t c = g_mix(top, bot, (uint32_t)(y - WY) * 256u / WH), r = c >> 16, g = c >> 8 & 255u, b = c & 255u;
            uint32_t d0 = (y & 1) ? 3u : 0u, d1 = (y & 1) ? 1u : 2u;
            uint16_t c0 = RGB(r + 2u * d0 > 255u ? 255u : r + 2u * d0, g + d0 > 255u ? 255u : g + d0, b + 2u * d0 > 255u ? 255u : b + 2u * d0);
            uint16_t c1 = RGB(r + 2u * d1 > 255u ? 255u : r + 2u * d1, g + d1 > 255u ? 255u : g + d1, b + 2u * d1 > 255u ? 255u : b + 2u * d1);
            for (x = gx0; x < gx1; x++) cv_px[(uint32_t)y * G_W + (uint32_t)x] = swap16((x & 1) ? c1 : c0);
        }
        if (night > 51u && oc < 154u)           /* stars, twinkling */
            for (k = 0; k < 18u; k++) {
                int32_t a = (int32_t)(night * (256u - oc) >> 8) * (154 + ((sine(now * 1367130u + k * 683565276u) * 102) >> 15)) >> 8;
                g_px(WX + (int32_t)((k * 47u) % WW), WY + (int32_t)((k * 29u) % 45u), RGB(255, 255, 240), (uint32_t)(a > 255 ? 255 : a < 0 ? 0 : a) >> 3);
            }
        if (ph < 41943u) {                      /* the sun on its arc, until 0.64 */
            uint32_t p = ph * 256u / 41943u, a = 32u - (oc * 27u >> 8);
            int32_t sx = (WX + 10) * 16 + (WW - 20) * 16 * (int32_t)p / 256, sy = (WY + WH + 4) * 16 - ((sine(p << 23) * (WH * 16 * 82 / 100)) >> 15);
            g_disc4(sx, sy, 14 * 16, g_rgb(nt(0xffd25e)), a / 4u);
            g_disc4(sx, sy, 9 * 16, g_rgb(nt(0xffd25e)), a);
        } else {                                /* the moon: a disc with a bite of sky out of it */
            uint32_t p = (ph - 41943u) * 256u / 23593u, a = 32u - (oc * 26u >> 8);
            int32_t mx = (WX + 10) * 16 + (WW - 20) * 16 * (int32_t)p / 256, my = (WY + WH + 4) * 16 - ((sine(p << 23) * (WH * 16 * 82 / 100)) >> 15);
            int32_t dy, dx;
            for (dy = -7; dy <= 7; dy++)
                for (dx = -7; dx <= 7; dx++) {
                    int32_t ex = dx * 16 - 56, ey = dy * 16 + 32;
                    if (dx * dx + dy * dy <= 52 && ex * ex + ey * ey > 96 * 96) g_px((mx >> 4) + dx, (my >> 4) + dy, g_rgb(nt(0xece8d6)), a);
                }
        }
        {                                       /* clouds, drifting */
            uint32_t n = CLOUDS[w][0], speed = CLOUDS[w][1];
            uint16_t cc = g_rgb(nt(g_mix(w == BN_STORM || w == BN_RAIN ? 0x6f7983 : 0xf4f6f8, 0x2a2f3a, night * 218u >> 8)));
            for (k = 0; k < n; k++) {
                int32_t cx = (WX - 35) * 16 + (int32_t)((k * 61u * 16u + (now % 4000000u) * speed * 16u / 1000u) % ((WW + 70) * 16u));
                int32_t cy = (WY + 10 + (int32_t)((k * 23u) % 41u)) * 16, r = (7 + (int32_t)(k % 3u) * 3) * 16;
                g_ell4(cx, cy, r * 16 / 10, r * 8 / 10, 1 << 30, cc, 29);
                g_ell4(cx + r, cy - r / 2, r, r * 7 / 10, 1 << 30, cc, 29);
                g_ell4(cx - r, cy + 16, r * 11 / 10, r * 6 / 10, 1 << 30, cc, 29);
            }
        }
        if (w == BN_FOG) g_rect(WX, WY, WW, WH, g_rgb(nt(g_mix(0xc9ced2, 0x3a3f48, night))), 23);
        if (w == BN_RAIN || w == BN_STORM) {    /* rain on the glass */
            uint32_t n = w == BN_STORM ? 40u : 24u, fall = w == BN_STORM ? 35u : 22u;
            int32_t slant = w == BN_STORM ? 4 : 2;
            for (k = 0; k < n; k++) {
                int32_t rx = WX + (int32_t)((k * 37u + now / 20u) % WW), ry = WY + (int32_t)((k * 53u + (now % 1000000u) * fall / 100u) % WH);
                g_line4(rx * 16, ry * 16, (rx - slant) * 16, (ry + 7) * 16, 16, g_rgb(nt(0xbed2eb)), 18);
            }
        }
        if (w == BN_FROST)                      /* snow */
            for (k = 0; k < 22u; k++) {
                int32_t sx = (int32_t)(k * 41u) + ((sine(now * 759515u + k * 683565276u) * 6) >> 15);
                g_rect(WX + ((sx % WW) + WW) % WW, WY + (int32_t)((k * 31u + now * 12u / 1000u) % WH), 2, 2, g_rgb(nt(0xffffff)), 24);
            }
        if (w == BN_WIND)                       /* leaves blown past */
            for (k = 0; k < 6u; k++)
                g_rect(WX - 10 + (int32_t)((k * 43u + (now % 1000000u) * 11u / 100u) % (WW + 20)),
                       WY + 20 + (int32_t)((k * 17u) % (WH - 30)) + ((sine(now * 2278551u + k * 683565276u) * 6) >> 15), 3, 2,
                       g_rgb(nt(k & 1u ? 0x8bbf6a : 0xd9963a)), 32);
        if (room_flash()) g_rect(WX, WY, WW, WH, C_WHITE, 22);   /* lightning */
        if (w == BN_FROST) {                    /* frost in the corners */
            static const int8_t CR[4][4] = {{0, 0, 1, 1}, {1, 0, -1, 1}, {0, 1, 1, -1}, {1, 1, -1, -1}};
            for (k = 0; k < 4u; k++) {
                int32_t q[6], fx = (WX + CR[k][0] * WW) * 16, fy = (WY + CR[k][1] * WH) * 16;
                q[0] = fx; q[1] = fy; q[2] = fx + 16 * 16 * CR[k][2]; q[3] = fy; q[4] = fx; q[5] = fy + 16 * 16 * CR[k][3];
                g_poly4(q, 3, g_rgb(nt(0xebf5ff)), 19);
            }
        }
    }
    g_clip(cx0, cy0, cx1, cy1);
    {                                           /* the frame, the cross bars, the sill */
        uint16_t f = g_rgb(nt(0x6e4c32));
        g_rect(WX - 4, WY - 4, WW + 8, 4, f, 32); g_rect(WX - 4, WY + WH, WW + 8, 4, f, 32);
        g_rect(WX - 4, WY, 4, WH, f, 32); g_rect(WX + WW, WY, 4, WH, f, 32);
        g_rect(WX + WW / 2 - 1, WY, 3, WH, f, 32); g_rect(WX, WY + WH * 46 / 100, WW, 3, f, 32);
        g_rect(WX - 8, WY + WH + 2, WW + 16, 5, g_rgb(nt(0x7d5a3c)), 32);
    }
}

static void room_draw(void)
{
    uint32_t ph = sky_phase(), oc = OVERCAST[bs.weather % BN_NWEATHER];
    room_night = (uint32_t)sky_night(ph);
    g_rect(0, MAIN_Y, G_W, 167 - MAIN_Y, ntc(0x5b4838, 0x231d27), 32);     /* the wall */
    g_rect(0, 167, G_W, 46, ntc(0x4a3a2e, 0x1c1720), 32);
    g_rect(0, 166, G_W, 2, C_BLACK, 6);
    if (gy0 < WY + WH + 8 && gx1 > WX - 8) window_draw(ph);
    if (ph < 41943u) {                          /* sunlight through the window, on the wall */
        uint32_t vis = (256u - oc) * (256u - room_night) >> 8, a = vis * 4u >> 8;
        int32_t dx = (128 - (int32_t)(ph * 256u / 41943u)) * 70 / 256, q[8];
        q[0] = WX * 16; q[1] = (WY + WH + 7) * 16; q[2] = (WX + WW) * 16; q[3] = q[1];
        q[4] = (WX + WW + dx) * 16; q[5] = 213 * 16; q[6] = (WX + dx) * 16; q[7] = q[5];
        if (a) g_poly4(q, 4, RGB(255, 228, 160), a);
    }
    g_rect(0, 213, G_W, MAIN_Y1 - 213, ntc(0x6a4a33, 0x2e2228), 32);       /* the table */
    g_rect(0, 213, G_W, 1, C_WHITE, 2);
}

/* ---- the watering can. Its drawing is in the prototype's units around its own middle; can_at sets where that is,
 * how big, how far tipped */
static int32_t cn_x, cn_y, cn_s, cn_cos, cn_sin; /* 1/16 px; Q8 a unit; the tilt */
static void can_at(int32_t x4, int32_t y4, int32_t s8, int32_t tilt)   /* tilt: 1/65536 turn */
{
    cn_x = x4; cn_y = y4; cn_s = s8;
    cn_cos = sine(((uint32_t)tilt << 16) + 1073741824u); cn_sin = sine((uint32_t)tilt << 16);
}
static void can_pt(int32_t x, int32_t y, int32_t *o)   /* a point in tenths of a unit -> 1/16 px */
{
    o[0] = cn_x + ((x * cn_cos - y * cn_sin) >> 15) * cn_s / 160;
    o[1] = cn_y + ((x * cn_sin + y * cn_cos) >> 15) * cn_s / 160;
}
static void can_poly(const int16_t *p, uint32_t n, uint16_t c, uint32_t a)
{
    int32_t q[2 * 12];
    uint32_t i;
    for (i = 0; i < n && i < 12u; i++) can_pt(p[2u * i], p[2u * i + 1u], q + 2u * i);
    g_poly4(q, i, c, a);
}
static void can_box(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c, uint32_t a)
{
    int16_t p[8] = {(int16_t)x, (int16_t)y, (int16_t)(x + w), (int16_t)y, (int16_t)(x + w), (int16_t)(y + h), (int16_t)x, (int16_t)(y + h)};
    can_poly(p, 4, c, a);
}
static uint32_t can_bez(int32_t *q, const int16_t *b)   /* 9 points of a cubic curve */
{
    int32_t t;
    for (t = 0; t <= 8; t++) {
        int32_t u = 8 - t, a = u * u * u, bb = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        can_pt((a * b[0] + bb * b[2] + c * b[4] + d * b[6]) / 512, (a * b[1] + bb * b[3] + c * b[5] + d * b[7]) / 512, q + 2 * t);
    }
    return 9;
}
static void can_stroke(const int16_t *b, int32_t w, uint16_t c, uint32_t a)   /* a cubic curve, w tenths wide */
{
    int32_t q[18], t, w4 = w * cn_s / 160;
    can_bez(q, b);
    for (t = 0; t < 8; t++) g_line4(q[2 * t], q[2 * t + 1], q[2 * t + 2], q[2 * t + 3], w4 < 16 ? 16 : w4, c, a);
}
/* the drops' numbers: 5 x 7, the degrees' few characters */
static void drop_text(int32_t cx, int32_t cy, const char *s, uint16_t c)
{
    static const uint8_t G[10][7] = {
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F},   /* 1 2 */
        {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E}, {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},   /* 3 4 */
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},   /* 5 6 */
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E},   /* 7 b */
        {0x02, 0x02, 0x04, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x04}};  /* ' , */
    int32_t w = 0, x, r, k;
    const char *p;
    for (p = s; *p; p++) w += *p == '\'' || *p == ',' ? 4 : 6;
    x = cx - (w - 1) / 2;
    for (p = s; *p; p++) {
        int32_t g = *p >= '1' && *p <= '7' ? *p - '1' : *p == 'b' ? 7 : *p == '\'' ? 8 : 9, narrow = g >= 8;
        for (r = 0; r < 7; r++)
            for (k = 0; k < 5; k++)
                if (G[g][r] >> (4 - k) & 1) g_px(x + k - (narrow ? 1 : 0), cy - 3 + r, c, 32);
        x += narrow ? 4 : 6;
    }
}
static void drop_draw(int32_t x4, int32_t y4, int32_t r4, const char *label)
{
    g_disc4(x4, y4, r4 + 12, C_WHITE, 32);
    g_disc4(x4, y4, r4, g_rgb(0xbfe6ff), 32);
    if (r4 >= 100) drop_text(x4 >> 4, y4 >> 4, label, g_rgb(0x0e2a40));
}
static void can_slot(uint32_t j, int32_t *x, int32_t *y) { *x = -232 + 155 * (int32_t)(j % 4u); *y = 170 - 155 * (int32_t)(j / 4u); }

/* the can itself; open: its side cut away, level 0..256 full of water, ndrops drops in their places (fall: the last
 * one still falling in, 0..256) */
static void can_body(uint32_t open, uint32_t level, uint32_t first, uint32_t ndrops, uint32_t fall)
{
    static const int16_t HANDLE[8] = {340, -240, 700, -340, 720, 160, 420, 200}, HLIGHT[8] = {400, -270, 660, -320, 700, -60, 660, 40};
    static const int16_t SPOUT[8] = {-360, 20, -880, -370, -950, -300, -400, 240}, SPOUTD[8] = {-400, 240, -950, -300, -930, -320, -400, 180};
    static const int16_t ROSE[8] = {-866, -412, -974, -268, -1002, -289, -894, -433};
    static const int16_t SIDE_R[8] = {380, -280, 480, -100, 480, 160, 400, 300}, SIDE_L[8] = {-400, 300, -480, 160, -480, -100, -380, -280};
    static const int16_t SHINE[8] = {-400, -180, -445, -60, -445, 100, -410, 220};
    uint16_t B = g_rgb(0x9a6a3a), L = g_rgb(0xcf9a5e), D = g_rgb(0x65401f);
    int32_t q[36], p[2];
    uint32_t i;
    char s[8];
    can_stroke(HANDLE, 60, D, 32);
    can_stroke(HLIGHT, 12, L, 32);
    can_poly(SPOUT, 4, B, 32); can_poly(SPOUTD, 4, D, 32); can_poly(ROSE, 4, L, 32);
    can_bez(q, SIDE_R); can_bez(q + 18, SIDE_L);
    g_poly4(q, 18, B, 32);
    can_stroke(SHINE, 20, RGB(255, 225, 170), 14);
    can_box(-400, -330, 800, 60, L, 32); can_box(-400, -280, 800, 12, D, 32);   /* the rim */
    can_box(-360, 300, 720, 35, D, 32);                                         /* the foot */
    if (!open) {
        can_box(-430, -150, 860, 20, D, 32); can_box(-430, 170, 860, 20, D, 32);
        for (i = 0; i < 3u; i++) { can_pt(-240 + 240 * (int32_t)i, 20, p); g_disc4(p[0], p[1], 60 * cn_s / 160, g_rgb(0x6f9c8a), 32); }
        return;
    }
    can_box(-330, -210, 660, 480, L, 32);       /* the cut-away side: a frame, the dark inside, the water */
    can_box(-315, -195, 630, 450, g_rgb(0x17110c), 32);
    if (level) {
        int32_t h = 450 * (int32_t)level / 256;
        can_box(-315, 255 - h, 630, h, g_rgb(0x3c82c3), 27);
        can_box(-315, 255 - h, 630, 12, g_rgb(0xbfe6ff), 32);
    }
    for (i = first; i < ndrops; i++) {
        int32_t x, y;
        can_slot(i, &x, &y);
        if (i + 1u == ndrops && fall < 256u) y = -660 + (y + 660) * (int32_t)(fall * fall >> 8) / 256;
        can_pt(x, y, p);
        bonsai_deg_name(s, bonsai_semi_to_deg(hand[i] - (int32_t)bs.root));
        drop_draw(p[0], p[1], 70 * cn_s / 160, s);
    }
}
#define CAN_SC 307                              /* the can in the hand: 1.2 times the prototype's (a drop holds its number) */
#define CAN_REST_X 192
#define CAN_REST_Y 201
#define CAN_UP_X 144
#define CAN_UP_Y 112
static void can_rest_draw(void)                 /* on the table, closed */
{
    if (gx1 <= CAN_REST_X - 40 || gy1 <= CAN_REST_Y - 20) return;
    can_at(CAN_REST_X * 16, CAN_REST_Y * 16, 92, 0);
    can_body(0, 0, 0, 0, 256);
}
static void can_draw(void)                      /* in the hand (REC): rising, filling, pouring; over the dimmed room */
{
    int32_t e = can_start ? smooth8(0, 450, (int32_t)(fm1_ms - can_start)) : 256, x, y, t = 0, k = 0, tip[2], q[2];
    uint32_t i, first = 0, fall = 256, n = nhand;
    char s[8];
    for (y = gy0; y < gy1; y++)                 /* the room dims: 0.52 toward the dark */
        for (x = gx0; x < gx1; x++) {
            uint16_t *p = cv_px + (uint32_t)y * G_W + (uint32_t)x;
            *p = swap16(g_blend(swap16(*p), RGB(8, 10, 14), (uint32_t)(e * 17) >> 8));
        }
    if (pour_start) {                           /* tips over in a quarter of a second, the drops leave one by one */
        t = (int32_t)(fm1_ms - pour_start);
        k = smooth8(0, 250, t);
        while (first < n && t >= 300 + (int32_t)first * 600 / (int32_t)n) first++;
    } else if (drop_at) fall = (uint32_t)((int32_t)(fm1_ms - drop_at) >= 280 ? 256 : (int32_t)(fm1_ms - drop_at) * 256 / 280);
    can_at((CAN_REST_X * 16 * (256 - e) + CAN_UP_X * 16 * e) / 256 + 14 * 16 * k / 256,
           (CAN_REST_Y * 16 * (256 - e) + CAN_UP_Y * 16 * e) / 256, 92 + (CAN_SC - 92) * e / 256, -6259 * k / 256);   /* 0.6 rad */
    can_pt(-920, -340, tip);
    if (pour_start && t > 300 && t < 1250) {    /* the stream from the spout to the pot */
        for (i = 0; i < 16u; i++) {
            int32_t a = (int32_t)i, u = 16 - a, b = a + 1, v = 15 - a;
            int32_t ax = (u * u * tip[0] + 2 * u * a * (tip[0] + 64) + a * a * ROOT_X * 16) / 256, ay = (u * u * tip[1] + 2 * u * a * 164 * 16 + a * a * 187 * 16) / 256;
            int32_t bx = (v * v * tip[0] + 2 * v * b * (tip[0] + 64) + b * b * ROOT_X * 16) / 256, by = (v * v * tip[1] + 2 * v * b * 164 * 16 + b * b * 187 * 16) / 256;
            g_line4(ax, ay, bx, by, 32, g_rgb(0x96d2fa), 18);
        }
    }
    can_body(1, (n - first) * 256u / BN_MAX_PHRASE, first, n, fall);
    for (i = 0; pour_start && i < n; i++) {     /* the drops in the air: from the spout down to the soil */
        int32_t u = (t - (300 + (int32_t)i * 600 / (int32_t)n)) * 256 / 350;
        if (u < 0 || u > 256) continue;
        q[0] = tip[0] + ((ROOT_X - 8 + (int32_t)(i % 3u) * 8) * 16 - tip[0]) * u / 256;
        q[1] = tip[1] + (185 * 16 - tip[1]) * (u * u >> 8) / 256;
        bonsai_deg_name(s, bonsai_semi_to_deg(hand[i] - (int32_t)bs.root));
        drop_draw(q[0], q[1], 104, s);
    }
}
