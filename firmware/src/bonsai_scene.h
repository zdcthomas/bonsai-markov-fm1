/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the screens, drawn from the model and the panel's state (dinghy.c) into the frame buffer
 * (bonsai_draw.h), each through the clip that is set: scene() is the whole picture, whatever the clip lets through.
 *
 *   rows 0..17     a status line          rows 18..221   the tree in its room (bonsai_room.h), the pot, or the can
 *   rows 222..239  a line for the selected branch or stone, or a notice
 *
 * The pot screen and its objects are after the prototype's drawPot / drawObject (PROTOTYPE-bonsai-markov.html); the
 * tree is not the prototype's fan of lines any more but a bonsai: a tapering trunk with bark and roots, branches as
 * thick as they are used, pads of foliage (the tree's layout, below). The prototype's 240 x 240 picture is one row
 * up here (its y - 1 is ours), its 9 px and 7 px type replaced by Dinghy's 16 px font: so the pot's labels sit in rows of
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
#define ROOT_X 96                               /* the tree stands left of centre, its trunk in the soil at TRUNK_Y */
#define TRUNK_Y 188
#define FIT_X0 26                               /* the branches' ends stay in this box (a big tree shrinks to fit); the */
#define FIT_X1 160                              /* foliage reaches up to 20 px past them */
#define FIT_Y0 40

static const char *const NOTE_NAME[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
static const uint32_t MAT_RGB[BN_NMAT] = {0xa19f97, 0xb2703f, 0x6f9c4c, 0x4fae8e, 0xddb54e, 0x62666e};
static const char *const MAT_SHORT[BN_NMAT] = {"GRAN", "CEDAR", "MOSS", "JADE", "GOLD", "IRON"};

/* ---- the tree's layout: a bonsai in the informal upright style (moyogi). Not the prototype's fan (layoutAt):
 *
 *   the trunk line   from the soil up through the most used child at every fork: it sways left and right, less
 *                    toward the top, and tapers with the counts
 *   side branches    the other children of the trunk line leave it sideways, left and right in turn on the way
 *                    up (a fork's second and third a little further up the trunk than its first), long and
 *                    nearly level at the bottom, shorter and steeper further up: the outline is a triangle
 *   further forks    a side branch goes on through its most used child, curling up a little; the others fork off
 *                    above and below it. Deeper branches are shorter and thinner
 *   a branch         a curve (a quadratic Bezier: from where it starts, by a middle point, to its own end): the
 *                    trunk line runs on smoothly, a side branch sags and its tip rises
 *   foliage          a pad where a phrase ends: on every tip, by its count, and a smaller one on a fork where
 *                    phrases stop (bonsai_ends)
 * A branch's end (lx, ly) is where it is selected (the ring) and where its note is shown; KNOB 1 goes through them
 * depth-first, as before. Everything scales about the foot of the trunk until the ends fit the box (FIT_*). */
static int32_t lx[BN_MAX_NODES], ly[BN_MAX_NODES];      /* where each branch ends, 1/16 px */
static int16_t lsx[BN_MAX_NODES], lsy[BN_MAX_NODES];    /* where it starts: its parent's end, or a point up the trunk */
static int16_t lqx[BN_MAX_NODES], lqy[BN_MAX_NODES];    /* the middle point of its curve */
static int16_t lt[BN_MAX_NODES], lte[BN_MAX_NODES];     /* its direction, and the direction it ends in: from straight up,
                                                         * to the right, 1/65536 turn */
static uint8_t lw[BN_MAX_NODES], lpad[BN_MAX_NODES];    /* its width at its end, 1/16 px; its pad's half width, 1/8 px (0: none) */
static uint8_t lline[BN_MAX_NODES];                     /* it is part of the trunk line: 1, 2 (its next side branch goes
                                                         * left, right) */
static uint8_t lorder[BN_MAX_NODES], lpord[BN_MAX_NODES];   /* depth-first; the pads from the top of the screen down */
static uint32_t ln, lnpad;
static int32_t lf = 256;                        /* the size, Q8 */
static g_rect_t tree_box;                       /* all of the tree, its foliage, rings and graft arcs, and the pot */

static void l_go(int32_t t, int32_t len, int32_t *x, int32_t *y)   /* len in direction t from *x, *y */
{
    *x += (sine((uint32_t)t << 16) * len) >> 15;
    *y -= (sine(((uint32_t)t << 16) + 1073741824u) * len) >> 15;
}
static int32_t l_clamp(int32_t v, int32_t m) { return v < -m ? -m : v > m ? m : v; }
static void layout_at(int32_t f)                /* f: the size, Q8 */
{
    static const uint8_t TL[BN_MAX_DEPTH + 1] = {26, 20, 17, 14, 12, 11, 10, 9, 8};        /* the trunk line's pieces, px */
    static const uint8_t BL[BN_MAX_DEPTH + 1] = {0, 0, 12, 11, 10, 9, 8, 8, 7};            /* a branch's further pieces */
    static const int16_t SWAY[BN_MAX_DEPTH + 1] = {-1900, 2700, -2300, 1700, -1300, 1000, -800, 700, -600};   /* 10, 15, 13 .. degrees */
    int32_t lean = bs.weather == BN_WIND ? 1356 : bs.weather == BN_STORM ? 2086 : 0;      /* the wind bends it: 0.13, 0.2 rad */
    int32_t x = ROOT_X * 16, y = TRUNK_Y * 16, len = ((bs.n[0].nkids || bs.n[0].c ? TL[0] : 17) * 16 * f) >> 8;   /* (a seedling: a sprout) */
    uint32_t j, i;
    lt[0] = SWAY[0]; lte[0] = (int16_t)(SWAY[0] * 3 / 2); lline[0] = 1;   /* (its first side branch: to the left) */
    lsx[0] = (int16_t)x; lsy[0] = (int16_t)y;
    lqx[0] = (int16_t)x; lqy[0] = (int16_t)(y - len / 2);   /* (it leaves the soil straight up) */
    l_go(lt[0], len, &x, &y);
    lx[0] = x; ly[0] = y;
    for (j = 1; j < ln; j++) {
        uint32_t id = lorder[j], p = bs.n[id].parent, k = bs.n[p].nkids, depth = bs.n[id].depth, dp = depth - 1u, lead, si = 0, at = 0;
        int32_t c = bs.n[id].c, t, tq, sg = lt[p] < 0 ? -1 : 1, sx = lx[p], sy = ly[p];
        lead = bs.n[p].kids[0];
        for (i = 1; i < k; i++)
            if (bs.n[bs.n[p].kids[i]].c > bs.n[lead].c) lead = bs.n[p].kids[i];
        for (i = 0; i < k && bs.n[p].kids[i] != id; i++)
            if (bs.n[p].kids[i] != lead) si++;  /* which of the side branches at this fork: 0, 1, 2 */
        if (depth > BN_MAX_DEPTH) depth = BN_MAX_DEPTH;
        lline[id] = 0;
        if (id == lead) {
            if (lline[p]) { t = SWAY[depth]; len = TL[depth]; lline[id] = (uint8_t)(((lline[p] - 1u + k - 1u) & 1u) + 1u); }
            else { t = lt[p] * 15 / 16 + ((depth & 1u) ? 900 : -900); len = BL[depth] + (c > 3 ? 3 : c); }
            tq = lte[p];                        /* it goes on as its parent ends */
        } else {
            if (lline[p]) {                     /* off the trunk line: left and right in turn, on up the trunk */
                int32_t m = 14600 - 1000 * (int32_t)dp - 500 * (int32_t)si;   /* 80 degrees from upright at the bottom, 5.5 less a level */
                sg = ((lline[p] - 1u + si) & 1u) ? 1 : -1;
                if (m < 9000) m = 9000;
                len = 23 - 2 * (int32_t)dp - 3 * (int32_t)si;
                if (len < 12) len = 12;
                len += c > 4 ? 4 : c;
                t = sg * m;
                at = si * 6u;                   /* the second and third leave the trunk further up: 6, 12 sixteenths of the next piece */
            } else {
                t = lt[p] + sg * (si == 0u ? -3800 : si == 1u ? 2600 : -7400);   /* above, below, further above */
                len = (BL[depth] + (c > 3 ? 3 : c)) * 7 / 8;
            }
            tq = t + (t < 0 ? -2400 : 2400);    /* it sags, and its tip rises */
        }
        t += ((int32_t)((id * 2654435761u) % 100u) - 50) * 12;   /* each branch its own small bend, 3 degrees */
        t = l_clamp(t + lean * (int32_t)depth / 3, 17600);       /* (never hanging down: 97 degrees) */
        len = (len * 16 * f) >> 8;
        if (at) {                               /* that point on the leading child's curve (the trunk's next piece) */
            int32_t lt2 = l_clamp(SWAY[depth] + ((int32_t)((lead * 2654435761u) % 100u) - 50) * 12 + lean * (int32_t)depth / 3, 17600);
            int32_t ll = (TL[depth] * 16 * f) >> 8, qx = sx, qy = sy, ex = sx, ey = sy, u = 16 - (int32_t)at, v = (int32_t)at;
            l_go(lte[p], ll / 2, &qx, &qy);
            l_go(lt2, ll, &ex, &ey);
            sx = (u * u * sx + 2 * u * v * qx + v * v * ex) / 256;
            sy = (u * u * sy + 2 * u * v * qy + v * v * ey) / 256;
        }
        lsx[id] = (int16_t)sx; lsy[id] = (int16_t)sy;
        x = sx; y = sy;
        l_go(tq, len / 2, &x, &y);
        lqx[id] = (int16_t)x; lqy[id] = (int16_t)y;
        x = sx; y = sy;
        l_go(t, len, &x, &y);
        lx[id] = x; ly[id] = y;
        lt[id] = (int16_t)t;
        lte[id] = (int16_t)l_clamp(t + (t - tq) / 2, 19000);
    }
}
static int32_t branch_w4(int32_t c, uint32_t depth)   /* a branch's width by its count, 1/16 px (0: the trunk) */
{
    int32_t s = (int32_t)bn_isqrt((uint32_t)(c < 0 ? 0 : c > 400 ? 400 : c) << 8), w;   /* 16 sqrt(c) */
    if (!depth) w = c ? 64 + s * 5 / 2 : 40;    /* 6.5 px used once, 11.5 px at 9 times, 14 px at most */
    else w = 28 + s * 9 / 4 - 3 * (int32_t)depth;
    w = (w * (256 + lf)) >> 9;                  /* a tree that shrank to fit: thinner, by half as much */
    return w < 16 ? 16 : w > 224 ? 224 : w;
}
static void tree_layout(void)                   /* after the tree or the weather changed */
{
    int32_t f = 256, g, x0 = ROOT_X - 46, x1 = ROOT_X + 46, y0 = TRUNK_Y - 20;
    uint32_t j, i;
    ln = bonsai_dfs(&bs, lorder);
    layout_at(f);
    for (j = 0; j < ln; j++) {
        int32_t x = lx[lorder[j]], y = ly[lorder[j]];
        if (y < FIT_Y0 * 16) { g = (TRUNK_Y - FIT_Y0) * 16 * 256 / (TRUNK_Y * 16 - y); if (g < f) f = g; }
        if (x < FIT_X0 * 16) { g = (ROOT_X - FIT_X0) * 16 * 256 / (ROOT_X * 16 - x); if (g < f) f = g; }
        if (x > FIT_X1 * 16) { g = (FIT_X1 - ROOT_X) * 16 * 256 / (x - ROOT_X * 16); if (g < f) f = g; }
    }
    if (f < 256) layout_at(f);
    lf = f;
    lnpad = 0;
    for (j = 0; j < ln; j++) {                  /* widths (never wider than what it grows on), pads */
        uint32_t id = lorder[j];
        int32_t w = branch_w4(bs.n[id].c, bs.n[id].depth), e = bonsai_ends(&bs, id), r = 0, x, y;
        if (id && lline[id] && w < lw[bs.n[id].parent] * 5 / 8) w = lw[bs.n[id].parent] * 5 / 8;   /* (the trunk line: no sudden waist) */
        if (id && w > lw[bs.n[id].parent]) w = lw[bs.n[id].parent];
        lw[id] = (uint8_t)w;
        uint32_t par = id ? bs.n[id].parent : 0u;
        e = (int32_t)bn_isqrt((uint32_t)(e > 36 ? 36 : e < 0 ? 0 : e) << 8);   /* 16 sqrt(the phrases that end here) */
        if (!bs.n[id].nkids) r = id ? 176 + e * 3 : 88;                     /* a tip: 14 px at 1, 20 px at 9 */
        else if (id && !lline[id] && !lline[par]) r = 144 + e * 2;         /* along a side branch, past its first piece: 9 px or more */
        else if (id && e > 0) r = 112 + e * 2;                             /* a fork where phrases stop */
        if (r) {
            r = (r * (256 + f)) >> 9;
            r = r < 56 ? 56 : r > 320 ? 320 : r;
            for (i = lnpad++; i && ly[lpord[i - 1u]] > ly[id]; i--) lpord[i] = lpord[i - 1u];
            lpord[i] = (uint8_t)id;
        }
        lpad[id] = (uint8_t)(r / 2);
        x = lx[id] >> 4; y = ly[id] >> 4;       /* (foliage 20 px, a ring 10, a glow's halo) */
        if (x - 22 < x0) x0 = x - 22;
        if (x + 23 > x1) x1 = x + 23;
        if (y - 18 < y0) y0 = y - 18;
        x = lqx[id] >> 4; y = lqy[id] >> 4;
        if (x - 12 < x0) x0 = x - 12;
        if (x + 13 > x1) x1 = x + 13;
        if (y - 12 < y0) y0 = y - 12;
    }
    tree_box.x0 = (int16_t)(x0 < 0 ? 0 : x0); tree_box.x1 = (int16_t)(x1 > G_W ? G_W : x1);
    tree_box.y0 = (int16_t)(y0 - 8 < MAIN_Y ? MAIN_Y : y0 - 8);   /* (a graft's arc rises 22 px over its ends) */
    tree_box.y1 = 218;
}

/* ---- the tree in its pot */
static void room_draw(void);                    /* what is behind it, and the can (bonsai_room.h) */
static void can_rest_draw(void);
static void can_draw(void);
static uint32_t pour_start;

#define LIMB_K 4
static uint32_t limb_pts(uint32_t id, int32_t *c)   /* a branch's curve as k + 1 points (x y x y ..); returns k: 2..4 */
{
    int32_t px = lsx[id], py = lsy[id];
    int32_t dx = lx[id] - px, dy = ly[id] - py, k, t;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    k = dx + dy > 20 * 16 ? 4 : dx + dy > 9 * 16 ? 3 : 2;
    for (t = 0; t <= k; t++) {
        int32_t u = k - t;
        c[2 * t] = (u * u * px + 2 * u * t * lqx[id] + t * t * lx[id]) / (k * k);
        c[2 * t + 1] = (u * u * py + 2 * u * t * lqy[id] + t * t * ly[id]) / (k * k);
    }
    return (uint32_t)k;
}
static int limb_out(uint32_t id, int32_t m)     /* the clip lets nothing of it through (m px around it) */
{
    int32_t px = lsx[id], py = lsy[id];
    int32_t x0 = px, x1 = px, y0 = py, y1 = py;
    if (lx[id] < x0) x0 = lx[id];
    if (lx[id] > x1) x1 = lx[id];
    if (ly[id] < y0) y0 = ly[id];
    if (ly[id] > y1) y1 = ly[id];
    if (lqx[id] < x0) x0 = lqx[id];
    if (lqx[id] > x1) x1 = lqx[id];
    if (lqy[id] < y0) y0 = lqy[id];
    if (lqy[id] > y1) y1 = lqy[id];
    return (x1 >> 4) + m < gx0 || (x0 >> 4) - m >= gx1 || (y1 >> 4) + m < gy0 || (y0 >> 4) - m >= gy1;
}
static void limb_quad(const int32_t *c, const int32_t *n, int32_t a0, int32_t a1, int32_t b0, int32_t b1, uint16_t col)
{                                               /* between two points of the curve, from a to b across it (1/16 of its half width) */
    int32_t q[8];
    q[0] = c[0] + n[0] * a0 / 16; q[1] = c[1] + n[1] * a0 / 16; q[2] = c[2] + n[2] * a1 / 16; q[3] = c[3] + n[3] * a1 / 16;
    q[4] = c[2] + n[2] * b1 / 16; q[5] = c[3] + n[3] * b1 / 16; q[6] = c[0] + n[0] * b0 / 16; q[7] = c[1] + n[1] * b0 / 16;
    g_poly4(q, 4, col, 32);
}
/* A branch as wood: it tapers from where it leaves its parent to its end; from 2 px wide it has a light edge
 * toward the window (the upper right), from 3 px also a dark edge away from it. pal: dark, wood, light, a twig */
static void limb_draw(uint32_t id, const uint16_t *pal)
{
    int32_t c[2 * (LIMB_K + 1)], n[2 * (LIMB_K + 1)], hw[LIMB_K + 1], w1 = lw[id], w0;
    uint32_t k, i;
    if (limb_out(id, 10)) return;
    k = limb_pts(id, c);
    if (!id) w0 = w1 * 21 / 16;                 /* the trunk is wider at its foot */
    else {
        w0 = lw[bs.n[id].parent];
        if (!lline[id] && w0 > w1 + w1 / 4 + 8) w0 = w1 + w1 / 4 + 8;   /* (a side branch: a little wider where it leaves) */
    }
    if (!bs.n[id].nkids) w1 = w1 * 9 / 16 < 16 ? 16 : w1 * 9 / 16;      /* a tip runs out */
    if (w0 <= 26) {                             /* a twig: a pixel wide */
        for (i = 0; i < k; i++) g_line4(c[2u * i], c[2u * i + 1u], c[2u * i + 2u], c[2u * i + 3u], 16, pal[3], 32);
        return;
    }
    for (i = 0; i <= k; i++) {                  /* across the curve at each point: half the width there */
        uint32_t a = i ? i - 1u : 0u, b = i < k ? i + 1u : k;
        int32_t dx = c[2u * b] - c[2u * a], dy = c[2u * b + 1u] - c[2u * a + 1u], len = (int32_t)bn_isqrt((uint32_t)(dx * dx + dy * dy));
        hw[i] = (w0 * (int32_t)(k - i) + w1 * (int32_t)i) / (2 * (int32_t)k);
        if (!len) len = 1;
        n[2u * i] = -dy * hw[i] / len; n[2u * i + 1u] = dx * hw[i] / len;
    }
    g_disc4(c[2u * k], c[2u * k + 1u], w1 / 2, pal[1], 32);             /* the joint under what grows on, or the round tip */
    for (i = 0; i < k; i++) {
        int32_t h = (hw[i] + hw[i + 1u]) / 2, s, e0, e1;
        const int32_t *cc = c + 2u * i, *nn = n + 2u * i;
        if (h < 16) {
            limb_quad(cc, nn, 16, 16, -16, -16, pal[3]);
            continue;
        }
        limb_quad(cc, nn, 16, 16, -16, -16, pal[1]);
        s = (nn[0] + nn[2]) * 3 - (nn[1] + nn[3]) * 4 > 0 ? 16 : -16;   /* the side the light is on */
        e0 = 16 - (hw[i] * 3 / 8 < 16 ? 16 * 16 / (hw[i] ? hw[i] : 1) : 6);   /* an edge: 3/8 of the half width, a pixel at least */
        e1 = 16 - (hw[i + 1u] * 3 / 8 < 16 ? 16 * 16 / (hw[i + 1u] ? hw[i + 1u] : 1) : 6);
        if (e0 < 0) e0 = 0;
        if (e1 < 0) e1 = 0;
        limb_quad(cc, nn, s, s, s * e0 / 16, s * e1 / 16, pal[2]);
        if (h >= 24) limb_quad(cc, nn, -s, -s, -s * e0 / 16, -s * e1 / 16, pal[0]);
    }
}
static void limb_stroke(uint32_t id, int32_t w4, uint16_t col, uint32_t a)   /* a line along a branch's curve */
{
    int32_t c[2 * (LIMB_K + 1)];
    uint32_t k, i;
    if (limb_out(id, (w4 >> 5) + 2)) return;
    k = limb_pts(id, c);
    for (i = 0; i < k; i++) g_line4(c[2u * i], c[2u * i + 1u], c[2u * i + 2u], c[2u * i + 3u], w4, col, a);
}
/* A pad of foliage: three domes side by side with a flat underside, dark below, the leaf colour over it, stippled
 * light on top toward the window. rx: half its width, 1/16 px. pal: dark, leaf, light. A dream's is loose blossom */
static void pad_lobes(int32_t x, int32_t y, int32_t rx, int32_t ry, int32_t yb, int32_t flip, uint16_t c)
{
    g_ell4(x, y, rx * 11 / 16, ry, yb, c, 32);
    g_ell4(x - flip * rx / 2, y + ry / 4, rx / 2, ry * 11 / 16, yb, c, 32);
    g_ell4(x + flip * rx * 7 / 16, y + ry * 3 / 16, rx * 9 / 16, ry * 3 / 4, yb, c, 32);
}
static void pad_draw(uint32_t id, const uint16_t *pal, uint32_t dream)
{
    int32_t rx = lpad[id] * 2, ry = rx * 5 / 8, x = lx[id], y = ly[id] - ry / 4, yb = y + ry * 9 / 16, u = rx >= 128 ? 32 : 16;
    int32_t flip = (id * 2654435761u) >> 31 ? 1 : -1;
    uint32_t k, h = id * 668265263u + 12345u;
    if (((x + rx) >> 4) + 1 < gx0 || ((x - rx) >> 4) - 1 >= gx1 || ((y + ry) >> 4) + 1 < gy0 || ((y - ry) >> 4) - 2 >= gy1) return;
    if (dream) g_stip = 1u + (id & 1u);         /* (the underside of a dream's pad: every other pixel) */
    pad_lobes(x, y, rx, ry, yb, flip, pal[0]);
    g_ell4(x - flip * rx / 2, yb - 12, rx * 3 / 8, ry * 5 / 16, 1 << 30, pal[0], 32);         /* the underside: two puffs */
    g_ell4(x + flip * rx * 3 / 8, yb - 12, rx * 7 / 16, ry * 3 / 8, 1 << 30, pal[0], 32);
    g_stip = 0;
    pad_lobes(x, y - u, rx - u, ry - u / 2, yb - u, flip, pal[1]);
    g_stip = 1u + (id & 1u);
    g_ell4(x + rx / 6, y - u - ry * 3 / 8, rx / 2, ry * 7 / 16, 1 << 30, pal[2], 32);          /* the light on top */
    if (rx >= 112) g_ell4(x + flip * rx / 2, y - u + ry / 16, rx / 4, ry / 4, 1 << 30, pal[2], 32);
    g_stip = 0;
    if (rx >= 96) g_ell4(x + rx / 5, y - u - ry / 2, rx / 5, ry / 6 < 12 ? 12 : ry / 6, 1 << 30, pal[2], 32);
    for (k = 0; k < (uint32_t)rx / 40u; k++) {  /* leaves in its shade (a dream: blossoms) */
        int32_t px = (x >> 4) + (int32_t)((h >> 8) % (uint32_t)(rx / 12 + 1)) - rx / 24 - flip * (rx >> 6);
        int32_t py = ((y - u) >> 4) + (int32_t)((h >> 20) % (uint32_t)(ry / 16 + 1)) - (ry >> 6);
        g_rect(px, py, dream ? 2 : 1, dream ? 2 : 1, pal[dream ? 2 : 0], 32);
        h = h * 1664525u + 1013904223u;
    }
}

static void tree_draw(uint32_t ring)
{
    static const uint32_t LEAF[5][3] = {        /* its shade, the leaf, the light on it */
        {0x2b6238, 0x4f9a56, 0x97d374},         /* green */
        {0x75602e, 0xa88c4e, 0xd6bf78},         /* thirsty */
        {0x6c97a3, 0xa9c7cf, 0xf4fbff},         /* frost: white on top */
        {0x8c6aa6, 0xcda4e4, 0xfbe2f4},         /* a dream: blossom */
        {0x4f8f3c, 0x93cc58, 0xf3f5a4}};        /* on the walk that plays: lit */
    static const uint32_t WOOD[2][4] = {{0x3a2618, 0x7e583a, 0xb88d60, 0x9a7450}, {0x5f5068, 0x8d7a9e, 0xbcaacb, 0xa391b3}};   /* bark; a dream's */
    uint8_t mark[BN_MAX_NODES];                 /* 1: on the last walk, 2: just watered, 4: a graft landed there */
    uint32_t j, k, playing = walk_lit, base = bs.water < 15 ? 1u : bs.weather == BN_FROST ? 2u : 0u;
    uint16_t leaf[5][3], wood[2][4];
    int32_t q[8], hb, th;
    if (gx1 <= tree_box.x0 || gx0 >= tree_box.x1 || gy1 <= tree_box.y0 || gy0 >= tree_box.y1) return;   /* (the window's glass alone, mostly) */
    for (j = 0; j < 5u; j++)
        for (k = 0; k < 3u; k++) leaf[j][k] = g_rgb(LEAF[j][k]);
    for (j = 0; j < 2u; j++)
        for (k = 0; k < 4u; k++) wood[j][k] = g_rgb(WOOD[j][k]);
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
    /* moss on the soil around the foot, and the roots spreading into it (nebari): lit on the window's side */
    hb = lw[0] * 21 / 32;
    th = hb * 3 / 4 + 24;
    k = (uint32_t)(hb * 2 + 150 > 34 * 16 ? 34 * 16 : hb * 2 + 150);
    g_ell4(ROOT_X * 16 - 24, TRUNK_Y * 16 + 8, (int32_t)k, 44, (TRUNK_Y + 1) * 16, g_rgb(bs.water < 15 ? 0x6b5a34 : 0x3c6a37), 32);
    for (j = 0; j < 7u; j++)
        g_px(ROOT_X - 2 + ((int32_t)((j * 37u) % 13u) - 6) * (int32_t)k / 112, TRUNK_Y - 1 + (int32_t)(j & 1u), g_rgb(bs.water < 15 ? 0x94804a : 0x6fa052), 32);
    if (bs.n[0].c || bs.n[0].nkids) {
        q[0] = ROOT_X * 16 - hb; q[1] = TRUNK_Y * 16 - th; q[2] = ROOT_X * 16 - hb * 2 - 16; q[3] = TRUNK_Y * 16 + 8; q[4] = ROOT_X * 16; q[5] = q[3];
        g_poly4(q, 3, wood[0][0], 32);
        q[0] = ROOT_X * 16 + hb; q[2] = ROOT_X * 16 + hb * 2 + 16;
        g_poly4(q, 3, wood[0][1], 32);
        q[0] = ROOT_X * 16 - hb / 2; q[1] = TRUNK_Y * 16 - th / 2; q[2] = ROOT_X * 16 + hb / 2; q[3] = q[1];
        q[4] = ROOT_X * 16 + hb * 5 / 4; q[5] = TRUNK_Y * 16 + 8; q[6] = ROOT_X * 16 - hb * 5 / 4; q[7] = q[5];
        g_poly4(q, 4, wood[0][1], 32);
    }
    /* the wood: depth-first, so what grows on a branch is drawn over it */
    for (j = 0; j < ln; j++) limb_draw(lorder[j], wood[bs.n[lorder[j]].dream ? 1 : 0]);
    /* the foliage, from the top down: a pad's lit top lies over the shade of the one above */
    for (j = 0; j < lnpad; j++) {
        uint32_t id = lpord[j];
        pad_draw(id, leaf[playing && (mark[id] & 1u) ? 4u : bs.n[id].dream ? 3u : base], bs.n[id].dream);
    }
    if (glow_until) {                           /* the path just watered glows light blue, and fades in its last 0.7 s */
        int32_t left = (int32_t)(glow_until - fm1_ms);
        uint32_t a = left >= 700 ? 30u : left <= 0 ? 0u : (uint32_t)left * 30u / 700u;
        for (j = 0; j < ln && a; j++) {
            uint32_t id = lorder[j];
            if (!(mark[id] & 2u)) continue;
            limb_stroke(id, lw[id] + 80, g_rgb(0x78c8ff), a / 5u);   /* its halo */
            limb_stroke(id, lw[id] < 32 ? 32 : lw[id], g_rgb(0xa5deff), a);
        }
    }
    for (j = 0; j < ln; j++) {                  /* the last walk: a thread of light along its branches, over the foliage;
                                                 * while it plays the thread is bright and wide, and its pads are lit */
        uint32_t id = lorder[j];
        if (!(mark[id] & 1u) || (id && !(mark[bs.n[id].parent] & 5u))) continue;
        if (playing) {
            limb_stroke(id, 80, g_rgb(0xffc870), 7);
            limb_stroke(id, 32, g_rgb(0xffeab0), 32);
        } else limb_stroke(id, 16, g_rgb(0xe9a44c), 32);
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
    if (ring && bs.n[bs.selected].alive) {      /* the selected branch: a white ring; red and bigger while the trim is armed */
        int32_t x = lx[bs.selected] >> 4, y = ly[bs.selected] >> 4;
        if (arm_until) g_ring(x, y, 8, 2, C_ARMED);
        else { g_ring(x, y, 7, 1, C_BLACK); g_ring(x, y, 6, 2, C_WHITE); }   /* (a dark rim: it shows on light foliage too) */
    }
    if (sounding < BN_MAX_NODES && bs.n[sounding].alive) {   /* the branch that sounds now: a light */
        g_disc4(lx[sounding], ly[sounding], 150, g_rgb(0xffd28a), 9);
        g_disc4(lx[sounding], ly[sounding], 76, g_rgb(0xfff0c4), 32);
    }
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
