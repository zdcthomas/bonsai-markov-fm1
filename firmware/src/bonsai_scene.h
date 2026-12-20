/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the screens, drawn from the model and the panel's state (dinghy.c) into the frame buffer
 * (bonsai_draw.h), each through the clip that is set: scene() is the whole picture, whatever the clip lets through.
 *
 *   rows 0..17     a status line          rows 18..221   the tree in its room (bonsai_room.h), the pot, or the can
 *   rows 222..239  a line for the selected branch or stone, or a notice
 *
 * After the prototype's drawTree / drawPot / drawObject (PROTOTYPE-bonsai-markov.html), its 240 x 240 picture one row
 * up (its y - 1 is ours), its 9 px and 7 px type replaced by Dinghy's 16 px font: so the pot's labels sit in rows of
 * their own, a stone's material is written under it only where there is room (it is the stone's colour anyway), and
 * the selected stone is named in two lines. */

#define C_TXT RGB(216, 220, 217)
#define C_OFF RGB(120, 120, 120)
#define C_ACC RGB(180, 140, 255)                /* lilac: the weather */
#define C_RULE RGB(52, 52, 52)
#define C_WATER RGB(150, 215, 255)
#define C_ARMED RGB(255, 106, 74)
#define MAIN_Y 18
#define MAIN_Y1 222
#define ROOT_X 96                               /* the tree stands left of centre; it forks at ROOT_Y, the soil is at TRUNK_Y */
#define ROOT_Y 159
#define TRUNK_Y 188
#define TOP_LIMIT 23

static const char *const NOTE_NAME[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
static const uint32_t MAT_RGB[BN_NMAT] = {0xa19f97, 0xb2703f, 0x6f9c4c, 0x4fae8e, 0xddb54e, 0x62666e};
static const char *const MAT_SHORT[BN_NMAT] = {"GRAN", "CEDAR", "MOSS", "JADE", "GOLD", "IRON"};

/* ---- the tree's layout (the prototype's layoutAt, in integers): where each branch ends, 1/16 px */
static int32_t lx[BN_MAX_NODES], ly[BN_MAX_NODES], la[BN_MAX_NODES];   /* la: its angle, 1/65536 turn */
static uint8_t lorder[BN_MAX_NODES];
static uint32_t ln;
static g_rect_t tree_box;                       /* all of the tree, its leaves, rings and graft arcs */

static void layout_at(int32_t f)                /* f: the size, Q8 */
{
    static const uint16_t LEN[BN_MAX_DEPTH] = {394, 347, 305, 269, 236, 208, 183, 161};   /* 28 * 0.88^depth, 1/16 px */
    int32_t lean = bs.weather == BN_WIND ? 1356 : bs.weather == BN_STORM ? 2086 : 0;      /* 0.13, 0.2 rad */
    uint32_t j, i;
    lx[0] = ROOT_X * 16; ly[0] = ROOT_Y * 16; la[0] = -16384;   /* straight up */
    for (j = 1; j < ln; j++) {
        uint32_t id = lorder[j], p = bs.n[id].parent, k = bs.n[p].nkids, depth = bs.n[id].depth;
        int32_t spread = 7510 - (int32_t)bs.n[p].depth * 730, a, len, c2 = bs.n[id].c > 7 ? 14 : bs.n[id].c * 2;
        for (i = 0; i < k; i++)
            if (bs.n[p].kids[i] == id) break;
        if (spread < 2503) spread = 2503;       /* 0.72 - 0.07 depth, at least 0.24 rad */
        a = la[p] + spread * (2 * (int32_t)i - ((int32_t)k - 1)) / 2;
        a += ((int32_t)((id * 2654435761u) % 100u) - 50) * 25;   /* each branch its own small bend, +-0.12 rad */
        a += lean * (int32_t)depth / 3;
        len = ((LEN[(depth ? depth : 1u) - 1u] + c2 * 16) * f) >> 8;
        la[id] = a;
        lx[id] = lx[p] + ((sine(((uint32_t)a << 16) + 1073741824u) * len) >> 15);   /* cos */
        ly[id] = ly[p] + ((sine((uint32_t)a << 16) * len) >> 15);
    }
}
static void tree_layout(void)                   /* after the tree or the weather changed; a big tree shrinks to fit */
{
    int32_t f = 256, g, x0 = ROOT_X - 46, x1 = ROOT_X + 46, y0 = ROOT_Y;
    uint32_t j;
    ln = bonsai_dfs(&bs, lorder);
    layout_at(f);
    for (j = 1; j < ln; j++) {
        int32_t x = lx[lorder[j]], y = ly[lorder[j]];
        if (y < TOP_LIMIT * 16) { g = (ROOT_Y - TOP_LIMIT) * 16 * 256 / (ROOT_Y * 16 - y); if (g < f) f = g; }
        if (x < 8 * 16) { g = (ROOT_X - 8) * 16 * 256 / (ROOT_X * 16 - x); if (g < f) f = g; }
        if (x > 232 * 16) { g = (232 - ROOT_X) * 16 * 256 / (x - ROOT_X * 16); if (g < f) f = g; }
    }
    if (f < 256) layout_at(f);
    for (j = 0; j < ln; j++) {
        int32_t x = lx[lorder[j]] >> 4, y = ly[lorder[j]] >> 4;
        if (x - 12 < x0) x0 = x - 12;
        if (x + 13 > x1) x1 = x + 13;
        if (y - 12 < y0) y0 = y - 12;
    }
    tree_box.x0 = (int16_t)(x0 < 0 ? 0 : x0); tree_box.x1 = (int16_t)(x1 > G_W ? G_W : x1);
    tree_box.y0 = (int16_t)(y0 - 24 < MAIN_Y ? MAIN_Y : y0 - 24);   /* (a graft's arc rises 22 px over its ends) */
    tree_box.y1 = 216;
}
static int32_t branch_w4(int32_t c, uint32_t depth)   /* a branch's width by its count, 1/16 px (0: the trunk) */
{
    int32_t s = (int32_t)bn_isqrt((uint32_t)(c < 0 ? 0 : c > 400 ? 400 : c) << 8) * 13 / 10, w;   /* 1.3 sqrt(c) */
    if (!depth) return 64 + (s > 96 ? 96 : s);
    w = 13 + s + (8 - (int32_t)depth) * 3;
    return w < 16 ? 16 : w;
}

/* ---- the tree in its pot */
static void room_draw(void);                    /* what is behind it, and the can (bonsai_room.h) */
static void can_rest_draw(void);
static void can_draw(void);
static uint32_t pour_start;
static void tree_draw(uint32_t ring)
{
    uint8_t mark[BN_MAX_NODES];                 /* 1: on the last walk, 2: just watered, 4: a graft landed there */
    uint32_t j, d, k;
    uint16_t leaf = g_rgb(bs.water < 15 ? 0xa88c4e : bs.weather == BN_FROST ? 0xa9c7cf : 0x5fa86a);
    uint16_t wood = g_rgb(0x8b6a4e), path = g_rgb(0xe0963a);
    int32_t q[8];
    for (j = 0; j < BN_MAX_NODES; j++) mark[j] = 0;
    for (j = 0; j < bs.walk.npath; j++) mark[bs.walk.path[j]] |= 1u;
    for (j = 0; j < bs.walk.ngraft; j++) mark[bs.walk.graft[j][1]] |= 4u;
    for (j = 0; glow_until && j < bs.nwatered; j++)
        if (bs.n[bs.watered[j]].alive) mark[bs.watered[j]] |= 2u;
    /* the pot on the table */
    g_ell4(ROOT_X * 16, 214 * 16, 40 * 16, 3 * 16, 1 << 30, C_BLACK, 9);
    q[0] = (ROOT_X - 40) * 16; q[1] = 194 * 16; q[2] = (ROOT_X + 40) * 16; q[3] = 194 * 16;
    q[4] = (ROOT_X + 30) * 16; q[5] = 213 * 16; q[6] = (ROOT_X - 30) * 16; q[7] = 213 * 16;
    g_poly4(q, 4, g_rgb(0x6b3f2a), 32);
    g_rect(ROOT_X - 44, 189, 88, 6, g_rgb(0x8a5236), 32);
    g_rect(ROOT_X - 38, 186, 76, 4, g_rgb(bs.water > 70 ? 0x1f1913 : bs.water > 25 ? 0x2e241c : 0x5a4a36), 32);
    /* the trunk, then thin twigs over thick boughs */
    g_line4(ROOT_X * 16, TRUNK_Y * 16, lx[0], ly[0], branch_w4(bs.n[0].c, 0), mark[0] & 1u ? path : wood, 32);
    for (d = 1; d <= BN_MAX_DEPTH; d++)
        for (j = 1; j < ln; j++) {
            uint32_t id = lorder[j], p = bs.n[id].parent;
            if (bs.n[id].depth != d) continue;
            g_line4(lx[p], ly[p], lx[id], ly[id], branch_w4(bs.n[id].c, d),
                    (mark[id] & 1u) && (mark[p] & 5u) ? path : bs.n[id].dream ? g_rgb(0x8d7a9e) : wood, 32);
        }
    if (glow_until) {                           /* the path just watered glows light blue, and fades in its last 0.7 s */
        int32_t left = (int32_t)(glow_until - fm1_ms);
        uint32_t a = left >= 700 ? 30u : left <= 0 ? 0u : (uint32_t)left * 30u / 700u;
        for (j = 0; j < ln && a; j++) {
            uint32_t id = lorder[j], p = bs.n[id].parent;
            int32_t w = branch_w4(bs.n[id].c, bs.n[id].depth) + 16;
            int32_t px = id ? lx[p] : ROOT_X * 16, py = id ? ly[p] : TRUNK_Y * 16;
            if (!(mark[id] & 2u)) continue;
            g_line4(px, py, lx[id], ly[id], w + 64, g_rgb(0x78c8ff), a / 5u);   /* its halo */
            g_line4(px, py, lx[id], ly[id], w, g_rgb(0xa5deff), a);
        }
    }
    for (j = 0; j < bs.walk.ngraft; j++) {      /* the last walk's grafts: dashed green arcs from branch to branch */
        uint32_t a = bs.walk.graft[j][0], b = bs.walk.graft[j][1];
        int32_t cx, cy;
        if (!bs.n[a].alive || !bs.n[b].alive) continue;
        cx = (lx[a] + lx[b]) / 2; cy = (ly[a] < ly[b] ? ly[a] : ly[b]) - 22 * 16;
        for (k = 0; k <= 48u; k++) {
            int32_t t = (int32_t)k, u = 48 - t;
            int32_t x = (u * u * lx[a] + 2 * u * t * cx + t * t * lx[b]) / 2304, y = (u * u * ly[a] + 2 * u * t * cy + t * t * ly[b]) / 2304;
            if ((k / 3u) & 1u) continue;
            g_rect((x >> 4) - 1, (y >> 4) - 1, 2, 2, g_rgb(0x6fd08c), 32);
        }
    }
    for (j = 1; j < ln; j++) {                  /* leaves on the tips, bigger with the count; a dream's are lilac */
        uint32_t id = lorder[j];
        int32_t r = 32 + (bs.n[id].c > 5 ? 80 : bs.n[id].c * 14);
        uint16_t c = bs.n[id].dream ? g_rgb(0xc4a3ea) : leaf;
        if (bs.n[id].nkids) continue;
        for (k = 0; k < 4u; k++) {
            uint32_t a = k * 1162029568u + id * 683565276u;   /* 1.7 k + id rad */
            g_disc4(lx[id] + ((sine(a + 1073741824u) * r) >> 15), ly[id] + ((sine(a) * r * 7 / 10) >> 15), r * 3 / 4, c, 32);
        }
    }
    if (ring && bs.n[bs.selected].alive) {      /* the selected branch: a white ring; red and bigger while the trim is armed */
        int32_t x = lx[bs.selected] >> 4, y = ly[bs.selected] >> 4;
        if (arm_until) g_ring(x, y, 8, 2, C_ARMED);
        else g_ring(x, y, 6, 2, C_WHITE);
    }
    if (sounding < BN_MAX_NODES && bs.n[sounding].alive)   /* the branch that sounds now */
        g_disc4(lx[sounding], ly[sounding], 72, g_rgb(0xffd28a), 32);
}

/* ---- the pot screen: the chord loop as a garden tray, seen from the side */
#define POT_X0 16
#define POT_W 208
#define POT_GY 118                              /* the tray's rim; the stones stand on POT_GY - 3 */
#define POT_TX 12                               /* the loop strip */
#define POT_TW 216
#define POT_TY 182
#define POT_TH 10
static const uint8_t OBJ_H[7] = {33, 18, 44, 41, 55, 26, 29};   /* the objects' heights at scale 1 */
static int32_t ob_x, ob_y, ob_s;                /* where an object stands (1/16 px) and its size (Q8) */
#define OBX(t) (ob_x + (t) * ob_s / 160)        /* t: tenths of the prototype's units */
#define OBY(t) (ob_y + (t) * ob_s / 160)
#define OBR(t) ((t) * ob_s / 160)
static void o_rc(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { g_rect4(OBX(x), OBY(y), OBX(x + w), OBY(y + h), c, 32); }
static void o_el(int32_t x, int32_t y, int32_t rx, int32_t ry, uint16_t c) { g_ell4(OBX(x), OBY(y), OBR(rx), OBR(ry), 1 << 30, c, 32); }
static void o_po(const int16_t *p, uint32_t n, uint16_t c)
{
    int32_t q[2 * 8];
    uint32_t i;
    for (i = 0; i < n && i < 8u; i++) { q[2u * i] = OBX(p[2u * i]); q[2u * i + 1u] = OBY(p[2u * i + 1u]); }
    g_poly4(q, i, c, 32);
}
static uint32_t o_quad(int32_t *q, int32_t x0, int32_t y0, int32_t cx, int32_t cy, int32_t x1, int32_t y1)   /* 7 points of a curve */
{
    int32_t t;
    for (t = 0; t <= 6; t++) {
        int32_t u = 6 - t;
        q[2 * t] = OBX((u * u * x0 + 2 * u * t * cx + t * t * x1) / 36);
        q[2 * t + 1] = OBY((u * u * y0 + 2 * u * t * cy + t * t * y1) / 36);
    }
    return 7;
}
static void o_band(const int16_t *a, const int16_t *b, uint16_t c)   /* between a curve and the curve back */
{
    int32_t q[28];
    o_quad(q, a[0], a[1], a[2], a[3], a[4], a[5]);
    o_quad(q + 14, b[0], b[1], b[2], b[3], b[4], b[5]);
    g_poly4(q, 14, c, 32);
}
static void o_curve(int32_t x0, int32_t y0, int32_t cx, int32_t cy, int32_t x1, int32_t y1, int32_t w, uint16_t c)
{
    int32_t q[14], t;
    o_quad(q, x0, y0, cx, cy, x1, y1);
    for (t = 0; t < 6; t++) g_line4(q[2 * t], q[2 * t + 1], q[2 * t + 2], q[2 * t + 3], OBR(w) < 16 ? 16 : OBR(w), c, 32);
}
static void object_draw(uint32_t deg, int32_t cx, int32_t ground, int32_t sc, uint32_t rgb, uint32_t glow)
{
    uint16_t c = g_rgb(rgb), d = g_rgb(g_mix(rgb, 0, 97)), l = g_rgb(g_mix(rgb, 0xffffff, 82));
    uint32_t i;
    ob_x = cx * 16; ob_y = ground * 16; ob_s = sc;
    if (glow) { c = g_rgb(g_mix(rgb, 0xffe2a0, 70)); l = g_rgb(g_mix(rgb, 0xffffff, 130)); }   /* the stone that sounds: lit */
    switch (deg % 7u) {
    case 0: {                                   /* 1: Zen stones, a small cairn */
        static const int16_t S[4][4] = {{0, -60, 150, 60}, {10, -165, 100, 50}, {-10, -250, 65, 40}, {0, -310, 32, 24}};
        for (i = 0; i < 4u; i++) {
            o_el(S[i][0], S[i][1], S[i][2], S[i][3], d);
            o_el(S[i][0] - 6, S[i][1] - 8, S[i][2] - 9, S[i][3] - 10, c);
            o_el(S[i][0] - S[i][2] * 3 / 10, S[i][1] - S[i][3] * 45 / 100, S[i][2] * 36 / 100, S[i][3] / 5, l);
        }
        break;
    }
    case 1:                                     /* 2: Moss mound */
        g_ell4(OBX(110), OBY(0), OBR(90), OBR(90), ob_y, d, 32);
        g_ell4(OBX(-20), OBY(0), OBR(160), OBR(180), ob_y, c, 32);
        o_el(-70, -100, 34, 16, l); o_el(20, -140, 36, 16, l); o_el(-10, -60, 26, 12, l); o_el(70, -70, 24, 11, l);
        o_el(-110, -30, 18, 10, d); o_el(50, -25, 20, 10, d); o_el(-40, -150, 14, 8, d);
        break;
    case 2: {                                   /* b3: Stone lantern */
        static const int16_t ROOF[12] = {-150, -315, -120, -300, 120, -300, 150, -315, 50, -390, -50, -390};
        o_rc(-90, -30, 180, 30, d); o_rc(-30, -170, 60, 140, c); o_rc(-12, -170, 12, 140, l);
        o_rc(-100, -200, 200, 30, c); o_rc(-100, -180, 200, 10, d);
        o_rc(-65, -300, 130, 100, c); o_rc(-30, -280, 60, 60, glow ? g_rgb(0xfff2c0) : d);
        o_po(ROOF, 6, c); o_po(ROOF, 4, d);
        o_el(0, -415, 26, 28, c); o_el(-8, -423, 10, 10, l);
        break;
    }
    case 3: {                                   /* 4: Torii gate */
        static const int16_t A1[6] = {-200, -350, 0, -310, 200, -350}, B1[6] = {200, -330, 0, -295, -200, -330};
        static const int16_t A2[6] = {-220, -410, 0, -360, 220, -410}, B2[6] = {205, -355, 0, -315, -205, -355};
        o_rc(-130, -350, 40, 350, c); o_rc(90, -350, 40, 350, c); o_rc(-130, -350, 13, 350, l); o_rc(90, -350, 13, 350, l);
        o_rc(-145, -30, 70, 30, d); o_rc(75, -30, 70, 30, d);
        o_rc(-170, -270, 340, 35, c); o_rc(-170, -243, 340, 10, d); o_rc(-15, -330, 30, 60, c);
        o_band(A1, B1, d); o_band(A2, B2, c);
        o_curve(-215, -406, 0, -356, 215, -406, 10, l);
        break;
    }
    case 4: {                                   /* 5: Pagoda */
        static const int16_t R1[8] = {-170, -115, 170, -115, 90, -170, -90, -170}, R2[8] = {-140, -255, 140, -255, 70, -310, -70, -310};
        static const int16_t R3[6] = {-110, -385, 110, -385, 0, -470};
        o_rc(-120, -20, 240, 20, d);
        o_rc(-80, -110, 160, 90, c); o_rc(-15, -80, 30, 60, d); o_po(R1, 4, d); o_rc(-170, -123, 340, 10, l);
        o_rc(-60, -250, 120, 80, c); o_po(R2, 4, d); o_rc(-140, -263, 280, 10, l);
        o_rc(-45, -380, 90, 70, c); o_po(R3, 3, d); o_rc(-110, -393, 220, 10, l);
        o_rc(-7, -550, 14, 90, l); o_el(0, -495, 18, 14, l);
        break;
    }
    case 5: {                                   /* 6: Arched bridge */
        static const int16_t A[6] = {-200, 0, 0, -360, 200, 0}, B[6] = {110, 0, 0, -170, -110, 0};
        static const uint8_t T[5] = {12, 31, 50, 69, 88};
        o_band(A, B, c);
        o_curve(-110, 0, 0, -170, 110, 0, 16, d);
        for (i = 0; i < 5u; i++) {
            int32_t t = T[i], x = (-200 * (100 - t) * (100 - t) + 200 * t * t) / 10000, y = -720 * (100 - t) * t / 10000;
            g_line4(OBX(x), OBY(y), OBX(x), OBY(y - 80), OBR(15) < 16 ? 16 : OBR(15), d, 32);
        }
        o_curve(-190, -60, 0, -450, 190, -60, 16, l);
        break;
    }
    default: {                                  /* b7: Water basin with a bamboo spout */
        static const int16_t SP[8] = {-180, -270, -30, -215, -30, -188, -180, -235};
        static const int16_t BA[8] = {-100, -110, 150, -110, 125, 0, -75, 0}, BD[8] = {60, -110, 150, -110, 125, 0, 80, 0};
        o_rc(-170, -290, 32, 290, l); o_rc(-170, -100, 32, 10, d); o_rc(-170, -200, 32, 10, d);
        o_po(SP, 4, l);
        o_rc(-42, -190, 13, 80, g_rgb(0xa9dcff));
        o_po(BA, 4, c); o_po(BD, 4, d);
        o_el(25, -110, 120, 24, l); o_el(25, -108, 100, 17, g_rgb(0x6fb0d8));
        break;
    }
    }
}
static uint32_t pot_slots(int32_t *sw, int32_t *sc)   /* how many places (the stones and the "+"), a place's width, the scale Q8 */
{
    uint32_t slots = bs.nloop + (bs.nloop < BN_MAX_STONES ? 1u : 0u);
    int32_t w = POT_W * 16 / (int32_t)slots, s = w * 256 / (44 * 16);
    *sw = w;
    *sc = s < 128 ? 128 : s > 333 ? 333 : s;
    return slots;
}
static uint32_t pot_sounding(void)              /* the stone the pad plays now; BN_NONE while stopped */
{
    return clk_run ? bonsai_stone_at(&bs, (int32_t)(bd_step >> 4), 0) : BN_NONE;
}
static void pot_draw(void)
{
    int32_t sw, sc, ground = POT_GY - 3, q[8], x, y;
    uint32_t slots = pot_slots(&sw, &sc), i, k, snd = pot_sounding(), tb = bonsai_loop_bars(&bs);
    uint16_t selc = arm_until ? (((fm1_ms >> 7) & 1u) ? g_rgb(0x8a3a2c) : C_ARMED) : C_WHITE;
    char s[40], *p;
    for (y = gy0 < MAIN_Y ? MAIN_Y : gy0; y < 140 && y < gy1; y++)   /* the wall, darker toward the top */
        g_span(0, G_W, y, g_rgb(g_mix(0x43372e, 0x2f2720, (uint32_t)(140 - y) * 2u)), 32);
    g_rect(0, 140, G_W, MAIN_Y1 - 140, g_rgb(0x2a211c), 32);   /* the table */
    g_rect(0, 140, G_W, 1, g_rgb(0x3a312b), 32);
    /* the tray */
    g_ell4(120 * 16, (POT_GY + 24) * 16, 113 * 16, 3 * 16, 1 << 30, C_BLACK, 10);
    g_rect(28, POT_GY + 19, 12, 4, g_rgb(0x4e2f20), 32); g_rect(200, POT_GY + 19, 12, 4, g_rgb(0x4e2f20), 32);
    q[0] = 8 * 16; q[1] = (POT_GY + 4) * 16; q[2] = 232 * 16; q[3] = q[1]; q[4] = 224 * 16; q[5] = (POT_GY + 20) * 16; q[6] = 16 * 16; q[7] = q[5];
    g_poly4(q, 4, g_rgb(0x6b3f2a), 32);
    g_rect(5, POT_GY, 230, 6, g_rgb(0x8a5236), 32);
    g_rect(5, POT_GY, 230, 1, g_rgb(0x9a6a50), 32);
    g_rect(9, POT_GY - 4, 222, 4, g_rgb(bs.water > 70 ? 0x1f1913 : bs.water > 25 ? 0x2e241c : 0x5a4a36), 32);
    for (k = 0; k < 44u; k++) g_rect(11 + (int32_t)((k * 53u) % 217u), POT_GY - 4 + (int32_t)((k * 7u) % 3u), 2, 1, k & 1u ? C_WHITE : C_BLACK, k & 1u ? 4 : 10);
    /* the stones, in the loop's order; the "+" place after them */
    for (i = 0; i < slots; i++) {
        int32_t cx = (POT_X0 * 16 + sw * (int32_t)i + sw / 2) >> 4, top;
        uint32_t sel = i == bs.stone_sel;
        if (i < bs.nloop) {
            const bn_stone_t *st = &bs.loop[i];
            if (i == snd) g_ell4(cx * 16, (ground + 1) * 16, sw * 46 / 100 > 26 * 16 ? 26 * 16 : sw * 46 / 100, 40, 1 << 30, g_rgb(0xffe2a0), 13);
            object_draw(st->deg, cx, ground, sc, MAT_RGB[st->mat % BN_NMAT], i == snd);
            top = ground - OBJ_H[st->deg % 7u] * sc / 256;
            bonsai_deg_name(s, st->deg);
            g_text_c(cx, 143, &FONT_S, s, sel ? selc : g_rgb(0xb9b1a6));
            if (sw >= 42 * 16) g_text_c(cx, 159, &FONT_S, sw >= 60 * 16 ? BN_MATERIAL[st->mat % BN_NMAT].name : MAT_SHORT[st->mat % BN_NMAT],
                                        sel ? selc : g_rgb(g_mix(MAT_RGB[st->mat % BN_NMAT], 0xffffff, 64)));
        } else {                                /* a dashed frame with a plus: put a stone here */
            int32_t hw = 11 * sc / 256, hh = 28 * sc / 256;
            uint16_t c = sel ? C_WHITE : g_rgb(0x9a9085);
            for (k = 0; (int32_t)k < 2 * hw; k++)
                if ((k / 3u) % 2u == 0u) { g_px(cx - hw + (int32_t)k, ground - hh, c, 32); g_px(cx - hw + (int32_t)k, ground - 2, c, 32); }
            for (k = 0; (int32_t)k < hh - 1; k++)
                if ((k / 3u) % 2u == 0u) { g_px(cx - hw, ground - hh + (int32_t)k, c, 32); g_px(cx + hw - 1, ground - hh + (int32_t)k, c, 32); }
            g_rect(cx - 4, ground - hh / 2 - 1, 9, 2, c, 32); g_rect(cx - 1, ground - hh / 2 - 4, 2, 9, c, 32);
            top = ground - hh;
            g_text_c(cx, 143, &FONT_S, "+", sel ? selc : g_rgb(0xb9b1a6));
        }
        if (sel) { q[0] = (cx - 5) * 16; q[1] = (top - 11) * 16; q[2] = (cx + 6) * 16; q[3] = q[1]; q[4] = cx * 16 + 8; q[5] = (top - 4) * 16; g_poly4(q, 3, selc, 32); }
    }
    /* the loop strip: a piece a stone, as wide as its bars; the playhead */
    for (i = 0, x = POT_TX * 16; i < bs.nloop && tb; i++) {
        int32_t w = POT_TW * 16 * bs.loop[i].bars / (int32_t)tb, a = x >> 4, b = (x + w) >> 4;
        g_rect(a + 1, POT_TY, b - a - 1, POT_TH, g_rgb(MAT_RGB[bs.loop[i].mat % BN_NMAT]), i == snd ? 32 : 23);
        if (i == snd) g_rect(a + 1, POT_TY, b - a - 1, 2, g_rgb(0xfff0c8), 18);
        for (k = 1; k < bs.loop[i].bars; k++) g_rect(a + (b - a) * (int32_t)k / bs.loop[i].bars, POT_TY + POT_TH - 4, 1, 4, C_BLACK, 13);
        if (i == bs.stone_sel) {
            g_rect(a, POT_TY - 1, b - a + 1, 1, selc, 32); g_rect(a, POT_TY + POT_TH, b - a + 1, 1, selc, 32);
            g_rect(a, POT_TY - 1, 1, POT_TH + 2, selc, 32); g_rect(b, POT_TY - 1, 1, POT_TH + 2, selc, 32);
        }
        x += w;
    }
    if (clk_run && tb) g_rect(POT_TX + (int32_t)((bd_step % (tb * 16u)) * POT_TW / (tb * 16u)) - 1, POT_TY - 4, 2, POT_TH + 8, C_WHITE, 32);
    /* the selected stone, in words */
    if (bs.stone_sel < bs.nloop) {
        const bn_stone_t *st = &bs.loop[bs.stone_sel];
        p = bonsai_deg_name(s, st->deg); *p++ = ' ';
        p = put(p, BN_OBJECT[st->deg % 7u]); p = put(p, "  ");
        p = put(p, BN_MATERIAL[st->mat % BN_NMAT].name); *p++ = ' ';
        put(p, BN_MATERIAL[st->mat % BN_NMAT].chord);
        g_text_c(120, 202, &FONT_S, s, C_TXT);
    } else g_text_c(120, 202, &FONT_S, "+ ADD: KNOB 2 OR A KEY", C_TXT);
}

/* ---- the GLOBAL page (hold GLO): Dinghy's settings and the tree's switches, a row each */
enum { GR_CH, GR_SYNC, GR_CLICK, GR_DREAMS, GR_SPROUT, GR_GRAFTS, GR_LINK, GR_N };
#if BOARD_SMK37
#define GR_ROWS (GR_N - 1u)                     /* (no VIBE LINK there) */
#else
#define GR_ROWS GR_N
#endif
static void global_draw(void)
{
    static const char *const NAME[GR_N] = {"MIDI CH", "SYNC", "CLICK", "DREAMS", "SPROUT", "GRAFTS", "VIBE LINK"};
    char s[40], *p;
    uint32_t i;
    g_rect(0, 0, G_W, G_H, C_BLACK, 32);
    g_text_c(120, 2, &FONT_L, APP_NAME, g_rgb(0x5fb26a));
    g_text_c(120, 34, &FONT_S, "markov  v" APP_VER, C_OFF);
    for (i = 0; i < GR_ROWS; i++) {
        const char *v = "";
        p = put(s, i == gl_row ? "> " : "  ");
        p = put(p, NAME[i]); p = put(p, "  ");
        switch (i) {
        case GR_CH: if (set.ch) put_u(p, set.ch); else v = "OMNI"; break;
        case GR_SYNC: v = set.sync_int ? "INTERNAL" : "AUTO"; break;
        case GR_CLICK: v = set.click ? "ON" : "OFF"; break;
        case GR_DREAMS: v = bs.dreams ? "ON" : "OFF"; break;
        case GR_SPROUT: v = bs.sprout_even ? "EVEN" : "BY COUNT"; break;
        case GR_GRAFTS: v = bs.grafts ? "ON" : "OFF"; break;
        default: v = LINK_NAME[link_mode % 3u]; break;
        }
        if (*v) put(p, v);
        g_text(24, 58 + (int32_t)i * 18, &FONT_S, s, i == gl_row ? C_WHITE : C_TXT);
    }
    g_text_c(120, 190, &FONT_S, "K1 ROW  K2 CHANGE  HOME BACK", C_OFF);
    p = put(s, "OCT ");
    *p++ = bs.octave < 0 ? '-' : '+';
    *p++ = (char)('0' + (bs.octave < 0 ? -bs.octave : bs.octave));
    p = put(p, "  ROOT "); put(p, NOTE_NAME[bs.root % 12u]);
    g_text_c(120, 212, &FONT_S, s, C_OFF);
}

/* ---- the two lines */
static char *put_hand(char *p)                  /* the can's notes as degrees from the root key */
{
    uint32_t i;
    *p = 0;
    for (i = 0; i < nhand; i++) {
        if (i) *p++ = ' ';
        p = bonsai_deg_name(p, bonsai_semi_to_deg(hand[i] - (int32_t)bs.root));
    }
    return p;
}
static void top_draw(void)                      /* the day, the water, the weather and its tempo; the pot; the can */
{
    char l[40], r[24], *p;
    uint16_t rc = C_ACC;
    if (screen == SC_CAN) {
        p = put(l, "CAN "); p = put_u(p, nhand); put(p, "/8");
        p = put(r, "ROOT "); put(p, NOTE_NAME[bs.root % 12u]);
        rc = C_WATER;
    } else if (screen == SC_POT) {
        p = put(l, "POT "); p = put(p, bs.soil < BN_NSOIL ? BN_SOIL[bs.soil].name : "OWN");
        *p++ = ' '; p = put_u(p, bonsai_loop_bars(&bs)); put(p, " BARS");
        p = put(r, "ROOT "); put(p, NOTE_NAME[bs.root % 12u]);
    } else {
        p = put(l, "DAY "); p = put_u(p, bs.day); p = put(p, " H2O "); p = put_u(p, (uint32_t)bs.water);
        if (clk_run) { p = put(p, " >"); put_u(p, 16u - ((bd_step >> 4) & 15u)); }   /* bars until the next day */
        p = put(r, BN_WEATHER[bs.weather].name); *p++ = ' '; put_u(p, BN_WEATHER[bs.weather].bpm);
    }
    g_rect(0, 0, G_W, MAIN_Y, C_BLACK, 32);
    g_text(4, 0, &FONT_S, l, C_TXT);
    g_text(236 - text_w(&FONT_S, r), 0, &FONT_S, r, rc);
    g_rect(0, 17, G_W, 1, C_RULE, 32);
}
static void bot_draw(void)                      /* a notice, the armed trim, the can's notes, the selected branch or stone */
{
    char s[48], *p = s;
    uint16_t c = C_TXT, bg = C_BLACK;
    const char *t = s;
    uint32_t i;
    s[0] = 0;
    if (arm_until) bg = RGB(92, 24, 16);
    else if (screen == SC_CAN) bg = RGB(14, 44, 70);
    if (note_until) t = note_txt, c = C_WHITE;
    else if (arm_until) t = note_txt, c = C_WHITE;
    else if (screen == SC_CAN) {
        if (pour_start) put_hand(put(s, "POURING "));
        else if (nhand) { p = put_hand(s); if (nhand >= BN_MAX_PHRASE) put(p, "  FULL"); }
        else t = "PLAY NOTES  REC POURS", c = C_OFF;
    }
    else if (screen == SC_POT) {
        if (bs.stone_sel < bs.nloop) {          /* its length and its notes on the root key */
            const bn_stone_t *st = &bs.loop[bs.stone_sel];
            int8_t d[4];
            uint32_t n = bonsai_chord(st, d);
            p = put_u(p, st->bars); p = put(p, st->bars == 1u ? " BAR  " : " BARS  ");
            for (i = 0; i < n; i++) {
                int32_t m = ((int32_t)bs.root + bonsai_deg_to_semi(d[i])) % 12;
                if (i) *p++ = ' ';
                p = put(p, NOTE_NAME[m < 0 ? m + 12 : m]);
            }
        } else t = "THE EMPTY PLACE", c = C_OFF;
    } else {
        const bn_node_t *a = &bs.n[bs.selected];
        p = put(p, "SEL ");
        p = bonsai_phrase_name(p, a->ph, a->nph);
        p = put(p, "  x"); p = put_u(p, (uint32_t)(a->c < 0 ? 0 : a->c));
        p = put(p, a->dream ? "  DREAM" : bs.selected ? "" : "  TRUNK");
        if (bs.size == 2u) put(p, "  [2]");     /* (branches grow as two-note phrases: SCL) */
    }
    g_rect(0, MAIN_Y1, G_W, G_H - MAIN_Y1, bg, 32);
    g_rect(0, MAIN_Y1, G_W, 1, C_RULE, 32);
    g_text(4, MAIN_Y1 + 2, &FONT_S, t, c);
}

static void scene(void)                         /* the whole screen, through the clip */
{
    if (screen == SC_GLOBAL) { global_draw(); return; }
    if (gy0 < MAIN_Y) top_draw();
    if (gy1 > MAIN_Y && gy0 < MAIN_Y1) {
        int32_t y0 = gy0, y1 = gy1;
        if (gy0 < MAIN_Y) gy0 = MAIN_Y;         /* (the bars are not the room's to paint) */
        if (gy1 > MAIN_Y1) gy1 = MAIN_Y1;
        if (screen == SC_POT) pot_draw();
        else if (screen == SC_CAN) { room_draw(); tree_draw(0); can_draw(); }
        else { room_draw(); can_rest_draw(); tree_draw(1); }
        gy0 = y0; gy1 = y1;
    }
    if (gy1 > MAIN_Y1) bot_draw();
}
