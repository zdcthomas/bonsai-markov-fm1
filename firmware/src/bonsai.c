/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the model (bonsai.h). A port of the `Bonsai` module of PROTOTYPE-bonsai-markov.html, action for
 * action, with the same order of random draws. Where it differs from the JavaScript:
 *
 *   count^k    no float on the chip (docs/RULES.md), so the weights are integers: k = 1 and 2 exact, 0.5 and 1.5 by an
 *              integer square root (Q8), 0.35 from a table of 129 values with linear steps between (Q8, within
 *              0.13 %): bonsai_pow_q8. Counts above 1023 at a fork are all shifted right alike first, so the ratios
 *              stay and nothing overflows.
 *   chances    the JS compares a float in [0, 1) with a sum of floats; here the 32-bit random number is scaled to the
 *              integer sum of the weights (a 64-bit multiply and a shift, no division). The odds are the same; a draw
 *              that falls exactly on a border may go the other way.
 *   the walk   the last walk's path is cut where a branch of it is removed (ids are reused; the JS keeps it as it was)
 *   root       key mod 12 also for keys below middle C (the FM-1's keys start at F3)
 *   the pot    knobs step a stone's fields by one (the JS's stoneStep); bonsai_stone_set takes -1 / 0 for "leave it"
 *   saving     not in the JS (it has no storage): bonsai_pack / bonsai_unpack below
 * The backdrop's tables are here (BN_BACKDROP); its sound and its clock are the app's. */
#include "bonsai.h"

static const uint8_t BN_SCALE[7] = {0, 2, 3, 5, 7, 9, 10};      /* dorian */

/* k, stop, bpm, water a day, the chance of a graft, dreams a day: the JS table (graft * 2^32, rounded up) */
const bn_weather_t BN_WEATHER[BN_NWEATHER] = {
    {"CALM", BN_K_1, 10, 96, 15, 1, 644245095u, 0},             /* 0.15 */
    {"SUN", BN_K_2, 8, 112, 30, 1, 214748365u, 0},              /* 0.05 */
    {"RAIN", BN_K_1, 6, 92, -25, 1, 644245095u, 0},
    {"WIND", BN_K_HALF, 10, 104, 20, 1, 1717986919u, 25},       /* 0.4 */
    {"FOG", BN_K_1, 40, 80, 8, 1, 429496730u, 0},               /* 0.1 */
    {"FROST", BN_K_1_5, 15, 70, 0, 0, 429496730u, 0},
    {"STORM", BN_K_035, 5, 128, -35, 2, 2362232013u, 40},       /* 0.55 */
};
/* the JS's BACKDROP: register shift, brightness, kick, snare, hat, bell, texture */
const bn_backdrop_t BN_BACKDROP[BN_NWEATHER] = {
    {0, 35, "................", "................", "....o.......o...", "................", BN_TEX_NONE},
    {0, 80, "x...x...x...x...", "....x.......x...", "..o...o...o...o.", "................", BN_TEX_NONE},
    {0, 25, "x.........x.....", "................", "................", "................", BN_TEX_RAIN},
    {0, 50, "................", "................", "................", "................", BN_TEX_WIND},
    {-12, 12, "x..o............", "................", "................", "................", BN_TEX_NONE},
    {12, 60, "................", "................", "................", "x.....o.....x...", BN_TEX_NONE},
    {0, 45, "x..x..x.x..x..x.", "....x.......x.xo", "oooooooooooooooo", "................", BN_TEX_RUMBLE},
};
const char *const BN_OBJECT[7] = {"ZEN STONES", "MOUND", "LANTERN", "TORII", "PAGODA", "BRIDGE", "BASIN"};
const bn_material_t BN_MATERIAL[BN_NMAT] = {
    {"GRANITE", "TRIAD", 3, {0, 2, 4, 0}},
    {"CEDAR", "SUS4", 3, {0, 3, 4, 0}},
    {"MOSS", "SUS2", 3, {0, 1, 4, 0}},
    {"JADE", "7TH", 4, {0, 2, 4, 6}},
    {"GOLD", "9TH", 4, {0, 2, 4, 8}},
    {"IRON", "5TH", 3, {0, 4, 7, 0}},
};
const bn_soil_t BN_SOIL[BN_NSOIL] = {
    {"LOAM", 2, {{0, BN_GRANITE, 2}, {3, BN_GRANITE, 2}}},
    {"CLAY", 4, {{0, BN_GRANITE, 2}, {6, BN_GRANITE, 1}, {3, BN_GRANITE, 1}, {0, BN_JADE, 4}}},
    {"SAND", 4, {{0, BN_GRANITE, 2}, {2, BN_GRANITE, 2}, {6, BN_GRANITE, 2}, {3, BN_GRANITE, 2}}},
    {"MOSS", 2, {{3, BN_MOSS, 4}, {0, BN_GOLD, 4}}},
};

static uint32_t bn_rnd(bonsai_t *s)             /* xorshift32; the JS's rnd() is this / 2^32 */
{
    uint32_t x = s->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s->rng = x ? x : 1u;
    return s->rng;
}
static uint32_t bn_scale(uint32_t x, uint32_t tot) { return (uint32_t)(((uint64_t)x * tot) >> 32); }   /* floor(rnd * tot) */
static int32_t bn_clamp(int32_t v, int32_t a, int32_t b) { return v < a ? a : v > b ? b : v; }
static int32_t bn_floor7(int32_t d) { return d >= 0 ? d / 7 : -((6 - d) / 7); }
static int32_t bn_floor12(int32_t d) { return d >= 0 ? d / 12 : -((11 - d) / 12); }

int32_t bonsai_deg_to_semi(int32_t d)
{
    int32_t o = bn_floor7(d);
    return BN_SCALE[d - 7 * o] + 12 * o;
}
int32_t bonsai_semi_to_deg(int32_t semi)
{
    int32_t o = bn_floor12(semi), r = semi - 12 * o, best = 0, i;
    for (i = 0; i < 7; i++) {
        int32_t a = BN_SCALE[i] - r, b = BN_SCALE[best] - r;
        if ((a < 0 ? -a : a) < (b < 0 ? -b : b)) best = i;
    }
    return best + 7 * o;
}
char *bonsai_deg_name(char *p, int32_t d)
{
    static const char *const NAME[7] = {"1", "2", "b3", "4", "5", "6", "b7"};
    int32_t o = bn_floor7(d);
    const char *a = NAME[d - 7 * o];
    while (*a) *p++ = *a++;
    if (o > 0) *p++ = '\'';
    else if (o < 0) *p++ = ',';
    *p = 0;
    return p;
}
char *bonsai_phrase_name(char *p, const bn_note_t *ph, uint32_t n)
{
    uint32_t i;
    *p = 0;
    for (i = 0; i < n; i++) {
        if (i) *p++ = ' ';
        p = bonsai_deg_name(p, ph[i].d);
    }
    return p;
}

static int bn_same(const bn_node_t *a, const bn_note_t *ph, uint32_t n)
{
    uint32_t i;
    if (a->nph != n) return 0;
    for (i = 0; i < n; i++)
        if (a->ph[i].d != ph[i].d) return 0;
    return 1;
}
static int32_t bn_last(const bn_node_t *a) { return a->ph[a->nph - 1u].d; }

static int32_t bn_add(bonsai_t *s, uint32_t parent, const bn_note_t *ph, uint32_t nph, int32_t c, uint32_t dream)
{
    uint32_t id, i;
    bn_node_t *a;
    for (id = 0; id < BN_MAX_NODES; id++)       /* the first free place, as the JS */
        if (!s->n[id].alive) break;
    if (id >= BN_MAX_NODES) return -1;
    a = &s->n[id];
    a->alive = 1;
    a->parent = (uint8_t)parent;
    a->depth = parent == BN_NONE ? 0 : (uint8_t)(s->n[parent].depth + 1u);
    a->c = c;
    a->dream = (uint8_t)dream;
    a->nph = (uint8_t)nph;
    for (i = 0; i < nph; i++) a->ph[i] = ph[i];
    a->nkids = 0;
    a->born = s->day;
    if (parent != BN_NONE) s->n[parent].kids[s->n[parent].nkids++] = (uint8_t)id;
    return (int32_t)id;
}
static void bn_add_along(bonsai_t *s, uint32_t id, int32_t delta)
{
    for (; id != BN_NONE; id = s->n[id].parent) s->n[id].c += delta;
}
static void bn_remove(bonsai_t *s, uint32_t id) /* the branch and all above it; the caller fixes the counts below */
{
    uint32_t p = s->n[id].parent, i, k, more;
    s->n[id].alive = 0;
    s->n[id].nkids = 0;
    do {                                        /* a live branch on a dead one is part of what falls */
        more = 0;
        for (i = 1; i < BN_MAX_NODES; i++)
            if (s->n[i].alive && !s->n[s->n[i].parent].alive) { s->n[i].alive = 0; s->n[i].nkids = 0; more = 1; }
    } while (more);
    if (p != BN_NONE) {
        bn_node_t *a = &s->n[p];
        for (i = 0, k = 0; i < a->nkids; i++)
            if (a->kids[i] != id) a->kids[k++] = a->kids[i];
        a->nkids = (uint8_t)k;
    }
    if (!s->n[s->selected].alive) s->selected = p != BN_NONE ? (uint8_t)p : 0;
    for (i = 0; i < s->walk.npath; i++)         /* (not in the JS: the last walk ends where it lost a branch) */
        if (!s->n[s->walk.path[i]].alive) { s->walk.npath = (uint8_t)i; break; }
}
/* After counts drop: branches left with count 0 are used by no phrase. They form a chain from `start` toward the
 * trunk (counts only grow toward the trunk); cut the top of it. Returns it, or -1. */
static int32_t bn_prune(bonsai_t *s, uint32_t start)
{
    int32_t top = -1;
    uint32_t i;
    for (i = start; i != BN_NONE && i > 0 && s->n[i].c <= 0; i = s->n[i].parent) top = (int32_t)i;
    if (top > 0) bn_remove(s, (uint32_t)top);
    return top;
}
int32_t bonsai_ends(const bonsai_t *s, uint32_t i)
{
    const bn_node_t *a = &s->n[i];
    int32_t e = a->c;
    uint32_t k;
    for (k = 0; k < a->nkids; k++) e -= s->n[a->kids[k]].c;
    return e;
}
static int32_t bn_least_tip(const bonsai_t *s)
{
    int32_t best = -1;
    uint32_t i;
    for (i = 1; i < BN_MAX_NODES; i++) {
        const bn_node_t *a = &s->n[i], *b;
        if (!a->alive || a->nkids) continue;
        if (best < 0) { best = (int32_t)i; continue; }
        b = &s->n[best];
        if (a->c < b->c || (a->c == b->c && a->dream && !b->dream) || (a->c == b->c && a->dream == b->dream && a->born > b->born))
            best = (int32_t)i;
    }
    return best;
}
uint32_t bonsai_dfs(const bonsai_t *s, uint8_t out[BN_MAX_NODES])
{
    uint8_t at[BN_MAX_DEPTH + 2], next[BN_MAX_DEPTH + 2];
    uint32_t n = 0, sp = 0;
    at[0] = 0; next[0] = 0;
    out[n++] = 0;
    for (;;) {
        const bn_node_t *a = &s->n[at[sp]];
        if (next[sp] < a->nkids && sp < BN_MAX_DEPTH && n < BN_MAX_NODES) {
            uint8_t k = a->kids[next[sp]++];
            out[n++] = k;
            at[++sp] = k; next[sp] = 0;
        } else if (sp) sp--;
        else break;
    }
    return n;
}
uint32_t bonsai_alive(const bonsai_t *s)
{
    uint32_t i, n = 0;
    for (i = 0; i < BN_MAX_NODES; i++) n += s->n[i].alive;
    return n;
}

/* ---- count^k, Q8 */
static uint32_t bn_isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}
uint32_t bonsai_pow_q8(uint32_t c, uint32_t kmode)
{
    static const uint16_t P035[129] = {         /* round(x^0.35 * 256), x = 0..128 */
        0, 256, 326, 376, 416, 450, 479, 506, 530, 552, 573, 593, 611, 628, 645, 660, 676, 690, 704, 717, 730, 743,
        755, 767, 779, 790, 801, 811, 822, 832, 842, 852, 861, 870, 880, 889, 897, 906, 914, 923, 931, 939, 947, 955,
        963, 970, 978, 985, 992, 1000, 1007, 1014, 1021, 1027, 1034, 1041, 1047, 1054, 1060, 1067, 1073, 1079, 1085,
        1091, 1097, 1103, 1109, 1115, 1121, 1127, 1132, 1138, 1144, 1149, 1155, 1160, 1166, 1171, 1176, 1181, 1187,
        1192, 1197, 1202, 1207, 1212, 1217, 1222, 1227, 1232, 1237, 1241, 1246, 1251, 1256, 1260, 1265, 1269, 1274,
        1279, 1283, 1288, 1292, 1296, 1301, 1305, 1309, 1314, 1318, 1322, 1327, 1331, 1335, 1339, 1343, 1347, 1351,
        1356, 1360, 1364, 1368, 1372, 1376, 1379, 1383, 1387, 1391, 1395, 1399};
    static const uint16_t TWO035[4] = {4096, 5221, 6654, 8481};   /* 2^(0.35 s) * 4096 */
    uint32_t sh = 0, m, f, v;
    if (c > 1023u) c = 1023u;
    switch (kmode) {
    case BN_K_2: return (c * c) << 8;
    case BN_K_HALF: return bn_isqrt(c << 16);
    case BN_K_1_5: return c * bn_isqrt(c << 16);
    case BN_K_035:
        while ((c >> sh) > 127u) sh++;          /* x^k = (x / 2^s)^k * 2^(k s); s <= 3, and m + 1 stays in the table */
        m = c >> sh;
        f = c - (m << sh);
        v = P035[m];
        if (sh) v += ((uint32_t)(P035[m + 1u] - P035[m]) * f) >> sh;
        return (v * TWO035[sh] + 2048u) >> 12;
    default: return c << 8;
    }
}

static uint32_t bn_pow(uint32_t kmode, uint32_t c)   /* whole numbers where k is one (c, c^2), else Q8 */
{
    uint32_t p = bonsai_pow_q8(c, kmode);
    return kmode == BN_K_1 || kmode == BN_K_2 ? p >> 8 : p;
}

/* The odds at one fork: children by count, and "stop" by the phrases that ended here. p = w / sum. */
uint32_t bonsai_fork(const bonsai_t *s, uint32_t n, bn_opt_t opt[BN_MAX_KIDS + 1], uint32_t *sum)
{
    const bn_weather_t *W = &BN_WEATHER[s->weather % BN_NWEATHER];
    const bn_node_t *a = &s->n[n];
    uint32_t no = 0, i, sh = 0, max = 0, maxp = 0, tot = 0;
    int32_t e = 0;
    for (i = 0; i < a->nkids; i++) {
        int32_t c = s->n[a->kids[i]].c;
        opt[no].id = a->kids[i];
        opt[no].c = c;
        if (c > 0 && (uint32_t)c > max) max = (uint32_t)c;
        no++;
    }
    if (a->depth > 0) {
        e = bonsai_ends(s, n);
        if (e < 0) e = 0;
        if ((uint32_t)e > max) max = (uint32_t)e;
    }
    while ((max >> sh) > 1023u) sh++;           /* all alike: the ratios stay */
    /* weights are count^k * 40, so that stop's tenths and the fog's quarter stay whole numbers: with k = 1 or 2 the
     * odds are exactly the JS's fractions. Most: 1023^1.5 * 256 * 40 * 4 children + stop < 2^32. */
    for (i = 0; i < a->nkids; i++) {
        uint32_t p = opt[i].c > 0 ? bn_pow(W->kmode, (uint32_t)opt[i].c >> sh) : 0;
        if (p > maxp) maxp = p;
        opt[i].w = p * 40u;
        tot += opt[i].w;
    }
    if (a->depth > 0) {
        uint32_t w = bn_pow(W->kmode, (uint32_t)e >> sh) * W->stop10 * 4u;          /* stop * e^k */
        if (W->stop10 > 10u) w += maxp * (W->stop10 - 10u);   /* fog: stop even where no phrase ended: + 0.25 (stop - 1) max */
        opt[no].id = -1;
        opt[no].c = e;
        opt[no].w = w;
        tot += w;
        no++;
    }
    *sum = tot;
    return no;
}

static void bn_walk(bonsai_t *s, int32_t key)
{
    const bn_weather_t *W = &BN_WEATHER[s->weather % BN_NWEATHER];
    bn_walk_t *w = &s->walk;
    uint32_t n = 0, steps, i, k;
    int32_t base;
    w->npath = 0; w->ngraft = 0; w->nnotes = 0;
    w->path[w->npath++] = 0;
    for (steps = 0; steps < BN_MAX_STEPS; steps++) {
        bn_opt_t opt[BN_MAX_KIDS + 1];
        uint32_t no, sum, t, cum = 0;
        int32_t chosen;
        if (s->grafts && s->n[n].depth > 0) {   /* a jump to another branch that ends on the same degree */
            int32_t d = bn_last(&s->n[n]);
            uint32_t tot = 0, first = BN_NONE;
            for (i = 0; i < BN_MAX_NODES; i++)
                if (s->n[i].alive && i != n && s->n[i].nkids && bn_last(&s->n[i]) == d) {
                    if (first == BN_NONE) first = i;
                    tot += s->n[i].c > 1 ? (uint32_t)s->n[i].c : 1u;
                }
            if (first != BN_NONE && bn_rnd(s) < W->graft) {
                uint32_t m = first;
                t = bn_scale(bn_rnd(s), tot);
                for (i = 0; i < BN_MAX_NODES; i++)
                    if (s->n[i].alive && i != n && s->n[i].nkids && bn_last(&s->n[i]) == d) {
                        cum += s->n[i].c > 1 ? (uint32_t)s->n[i].c : 1u;
                        if (t < cum) { m = i; break; }
                    }
                w->graft[w->ngraft][0] = (uint8_t)n;
                w->graft[w->ngraft][1] = (uint8_t)m;
                w->ngraft++;
                n = m;                          /* m's own notes are not played again */
                cum = 0;
            }
        }
        if (!s->n[n].nkids) break;
        no = bonsai_fork(s, n, opt, &sum);
        t = bn_scale(bn_rnd(s), sum);
        chosen = opt[no - 1u].id;
        for (i = 0; i < no; i++) {
            cum += opt[i].w;
            if (t < cum) { chosen = opt[i].id; break; }
        }
        if (chosen < 0) break;
        w->path[w->npath++] = (uint8_t)chosen;
        n = (uint32_t)chosen;
    }
    base = 60 + 12 * s->octave + key;
    for (i = 0; i < w->npath; i++) {
        const bn_node_t *a = &s->n[w->path[i]];
        for (k = 0; k < a->nph && w->nnotes < BN_MAX_WALK; k++) {
            bn_wnote_t *o = &w->notes[w->nnotes++];
            o->midi = (int16_t)(base + bonsai_deg_to_semi(a->ph[k].d));
            o->l = a->ph[k].l;
            o->node = w->path[i];
        }
    }
    w->key = (int16_t)key;
    w->weather = s->weather;
}

void bonsai_init(bonsai_t *s, uint32_t seed)
{
    static const bn_note_t TRUNK = {0, 2};
    uint32_t i;
    uint8_t *p = (uint8_t *)s;
    for (i = 0; i < sizeof *s; i++) p[i] = 0;
    s->rng = seed ? seed : 2024u;
    s->day = 1;
    s->water = 40;
    s->weather = BN_CALM;
    s->size = 1;
    s->dreams = 1;
    bonsai_soil(s, 0);                          /* loam */
    bn_add(s, BN_NONE, &TRUNK, 1, 0, 0);
}

void bonsai_play(bonsai_t *s, int32_t key)
{
    s->root = (uint8_t)(key - 12 * bn_floor12(key));
    bn_walk(s, key);
}

void bonsai_select_step(bonsai_t *s, int32_t dir)
{
    uint8_t order[BN_MAX_NODES];
    uint32_t n = bonsai_dfs(s, order), i;
    int32_t at;
    for (i = 0; i < n; i++)
        if (order[i] == s->selected) break;
    if (i >= n) i = 0;
    at = ((int32_t)i + dir) % (int32_t)n;
    if (at < 0) at += (int32_t)n;
    s->selected = order[at];
}
void bonsai_weather_step(bonsai_t *s, int32_t dir)
{
    s->weather = (uint8_t)bn_clamp((int32_t)s->weather + dir, 0, BN_NWEATHER - 1);
}
void bonsai_octave_step(bonsai_t *s, int32_t dir) { s->octave = (int8_t)bn_clamp(s->octave + dir, -2, 2); }

/* +1 on every branch along the phrase's path; a dream on it becomes the player's */
void bonsai_water(bonsai_t *s, const bn_note_t *notes, uint32_t nn, bn_water_t *r)
{
    uint32_t chunk = s->size == 2u ? 2u : 1u, n = 0, i;
    bn_water_t res = {0, 0, 0, 0};
    if (!nn) { if (r) *r = res; return; }       /* the can is empty: nothing changes */
    s->water = bn_clamp(s->water + 25, 0, 100);
    s->nwatered = 0;
    s->watered[s->nwatered++] = 0;
    s->n[0].c++;
    for (i = 0; i < nn; i += chunk) {
        const bn_note_t *ph = notes + i;
        uint32_t len = nn - i < chunk ? nn - i : chunk, j;
        int32_t k = -1;
        for (j = 0; j < s->n[n].nkids; j++)
            if (bn_same(&s->n[s->n[n].kids[j]], ph, len)) { k = s->n[n].kids[j]; break; }
        if (k >= 0) {
            s->n[k].c++; res.grew++;
            if (s->n[k].dream) { s->n[k].dream = 0; res.adopted++; }
        } else {
            if (s->n[n].depth + 1u > BN_MAX_DEPTH) { res.stopped = 1; break; }    /* taller than the tree can grow */
            if (s->n[n].nkids >= BN_MAX_KIDS) { res.stopped = 2; break; }         /* that fork is full */
            k = bn_add(s, n, ph, len, 1, 0);
            if (k < 0) { res.stopped = 3; break; }                               /* the pot is full */
            res.made++;
        }
        n = (uint32_t)k;
        if (s->nwatered < sizeof s->watered) s->watered[s->nwatered++] = (uint8_t)k;
    }
    if (r) *r = res;
}

int bonsai_trim(bonsai_t *s, uint32_t id)
{
    uint32_t p;
    int32_t c, gone;
    if (id == 0) return -1;                     /* you cannot cut the trunk */
    if (id >= BN_MAX_NODES || !s->n[id].alive) return -2;
    p = s->n[id].parent;
    c = s->n[id].c;
    s->nwatered = 0;
    bn_remove(s, id);
    bn_add_along(s, p, -c);                     /* the tree forgot c uses: every branch below loses c */
    gone = bn_prune(s, p);                      /* what had no other use falls too */
    s->selected = gone > 0 ? s->n[gone].parent : (uint8_t)p;
    return 0;
}

static void bn_mutate(bonsai_t *s, const bn_node_t *parent, uint32_t size, bn_note_t *ph)
{
    static const int8_t LEN[5] = {1, 2, 2, 2, 4};
    int32_t d = bn_last(parent);
    uint32_t i, x;
    for (i = 0; i < size; i++) {                /* a step or two from the last note: the steps first, then the lengths */
        x = bn_rnd(s);
        d = bn_clamp(d + (x < 1503238554u ? 1 : x < 3006477108u ? -1 : x < 3435973837u ? 2 : x < 3865470567u ? -2
                          : x < 4080218932u ? 4 : -3), -3, 11);   /* 0.35 0.7 0.8 0.9 0.95 */
        ph[i].d = (int8_t)d;
    }
    for (i = 0; i < size; i++) ph[i].l = (uint8_t)LEN[bn_scale(bn_rnd(s), 5)];
}

void bonsai_day(bonsai_t *s, bn_day_t *r)
{
    const bn_weather_t *W = &BN_WEATHER[s->weather % BN_NWEATHER];
    bn_day_t res = {BN_DAY_OK, 0, 0, 0, BN_NONE, 0, {{0, 0}, {0, 0}}, 0};
    uint32_t d, i;
    s->day++;
    s->water = bn_clamp(s->water - W->water_use, 0, 100);
    if (s->water <= 0) {                        /* dry: the tree forgets one use of its least-used tip */
        int32_t t = bn_least_tip(s);
        if (t < 0) res.what = BN_DAY_NOTHING;
        else {
            res.node = (uint8_t)t;
            res.was_dream = s->n[t].dream;
            res.nph = s->n[t].nph; res.ph[0] = s->n[t].ph[0]; res.ph[1] = s->n[t].ph[1];
            s->nwatered = 0;
            bn_add_along(s, (uint32_t)t, -1);
            if (s->n[t].c <= 0) { bn_prune(s, (uint32_t)t); res.what = BN_DAY_FORGOT_ALL; }
            else res.what = BN_DAY_FORGOT_ONE;
        }
    } else if (!s->dreams) res.what = BN_DAY_DREAMS_OFF;
    else if (!W->dreams) res.what = BN_DAY_COLD;
    else for (d = 0; d < W->dreams; d++) {
        bn_note_t ph[2];
        uint32_t tot = 0, ncand = 0, pick = BN_NONE, t, cum = 0, even = s->sprout_even, size = s->size == 2u ? 2u : 1u;
        int32_t twin = -1, id;
        for (i = 0; i < BN_MAX_NODES; i++)
            if (s->n[i].alive && s->n[i].nkids < BN_MAX_KIDS && s->n[i].depth < BN_MAX_DEPTH) {
                if (pick == BN_NONE) pick = i;
                ncand++;
                tot += even ? 1u : s->n[i].c > 0 ? (uint32_t)s->n[i].c : 0u;
            }
        if (!ncand) { res.noroom = 1; break; }
        if (!tot) { even = 1; tot = ncand; }    /* nothing counted yet: any place */
        t = bn_scale(bn_rnd(s), tot);
        for (i = 0; i < BN_MAX_NODES; i++)
            if (s->n[i].alive && s->n[i].nkids < BN_MAX_KIDS && s->n[i].depth < BN_MAX_DEPTH) {
                cum += even ? 1u : s->n[i].c > 0 ? (uint32_t)s->n[i].c : 0u;
                if (t < cum) { pick = i; break; }
            }
        bn_mutate(s, &s->n[pick], size, ph);
        for (i = 0; i < s->n[pick].nkids; i++)
            if (bn_same(&s->n[s->n[pick].kids[i]], ph, size)) { twin = s->n[pick].kids[i]; break; }
        res.nph = (uint8_t)size; res.ph[0] = ph[0]; res.ph[1] = ph[1];
        if (twin >= 0) {                        /* dreamed again: count +1 */
            bn_add_along(s, (uint32_t)twin, 1);
            res.again++; res.node = (uint8_t)twin;
            continue;
        }
        id = bn_add(s, pick, ph, size, 1, 1);
        if (id < 0) { res.noroom = 1; break; }
        bn_add_along(s, pick, 1);
        res.dreamt++; res.node = (uint8_t)id;
    }
    if (r) *r = res;
}

/* The invariant, and that the pool is a tree: every live branch hangs on a live parent that lists it once, depth
 * and fan-out within bounds. */
int bonsai_consistent(const bonsai_t *s)
{
    uint8_t order[BN_MAX_NODES];
    uint32_t i, k, n;
    if (!s->n[0].alive || s->n[0].parent != BN_NONE || s->n[0].depth) return 0;
    if (s->water < 0 || s->water > 100 || s->weather >= BN_NWEATHER) return 0;
    if (s->selected >= BN_MAX_NODES || !s->n[s->selected].alive) return 0;
    for (i = 0; i < BN_MAX_NODES; i++) {
        const bn_node_t *a = &s->n[i];
        uint32_t listed = 0;
        if (!a->alive) continue;
        if (bonsai_ends(s, i) < 0 || a->c < (i ? 1 : 0)) return 0;
        if (a->nkids > BN_MAX_KIDS || a->depth > BN_MAX_DEPTH || !a->nph || a->nph > 2u) return 0;
        for (k = 0; k < a->nkids; k++)
            if (a->kids[k] >= BN_MAX_NODES || !s->n[a->kids[k]].alive || s->n[a->kids[k]].parent != i) return 0;
        if (!i) continue;
        if (a->parent >= BN_MAX_NODES || !s->n[a->parent].alive || a->depth != s->n[a->parent].depth + 1u) return 0;
        for (k = 0; k < s->n[a->parent].nkids; k++) listed += s->n[a->parent].kids[k] == i;
        if (listed != 1u) return 0;
    }
    n = bonsai_dfs(s, order);
    return n == bonsai_alive(s);                /* all of it hangs on the trunk */
}

/* ---- the pot: the chord loop */
static int32_t bn_mod7(int32_t d) { return d - 7 * bn_floor7(d); }

void bonsai_soil(bonsai_t *s, uint32_t soil)
{
    uint32_t i;
    if (soil >= BN_NSOIL) return;               /* no such soil: nothing changes */
    for (i = 0; i < BN_SOIL[soil].n; i++) s->loop[i] = BN_SOIL[soil].loop[i];
    s->nloop = BN_SOIL[soil].n;
    s->soil = (uint8_t)soil;
    s->stone_sel = 0;
}
void bonsai_soil_step(bonsai_t *s, int32_t dir)
{
    if (s->soil >= BN_NSOIL) bonsai_soil(s, dir < 0 ? BN_NSOIL - 1u : 0u);   /* from the player's own loop: the first or the last */
    else bonsai_soil(s, (uint32_t)((int32_t)s->soil + (dir < 0 ? -1 : 1) + BN_NSOIL) % BN_NSOIL);
}
void bonsai_stone_select_at(bonsai_t *s, int32_t i)
{
    s->stone_sel = (uint8_t)bn_clamp(i, 0, s->nloop < BN_MAX_STONES ? s->nloop : s->nloop - 1);
}
void bonsai_stone_select(bonsai_t *s, int32_t dir) { bonsai_stone_select_at(s, (int32_t)s->stone_sel + dir); }
int bonsai_stone_add(bonsai_t *s, int32_t deg, int32_t mat, int32_t bars)
{
    bn_stone_t *st;
    if (s->nloop >= BN_MAX_STONES) return -1;
    st = &s->loop[s->nloop];
    st->deg = (uint8_t)bn_mod7(deg);
    st->mat = mat >= 0 && mat < BN_NMAT ? (uint8_t)mat : BN_GRANITE;
    st->bars = bars == 1 || bars == 2 || bars == 4 ? (uint8_t)bars : 2;
    s->stone_sel = s->nloop++;
    s->soil = BN_SOIL_OWN;
    return 0;
}
int bonsai_stone_set(bonsai_t *s, int32_t deg, int32_t mat, int32_t bars)
{
    bn_stone_t *st = &s->loop[s->stone_sel], was;
    if (s->stone_sel >= s->nloop) return -1;
    was = *st;
    if (deg >= 0) st->deg = (uint8_t)bn_mod7(deg);
    if (mat >= 0 && mat < BN_NMAT) st->mat = (uint8_t)mat;
    if (bars == 1 || bars == 2 || bars == 4) st->bars = (uint8_t)bars;
    if (was.deg == st->deg && was.mat == st->mat && was.bars == st->bars) return 0;
    s->soil = BN_SOIL_OWN;
    return 1;
}
int bonsai_stone_step(bonsai_t *s, uint32_t field, int32_t dir)
{
    const bn_stone_t *st = &s->loop[s->stone_sel];
    if (s->stone_sel >= s->nloop) return -1;
    dir = dir < 0 ? -1 : 1;
    if (field == BN_F_DEG) return bonsai_stone_set(s, bn_mod7(st->deg + dir), -1, 0);
    if (field == BN_F_MAT) return bonsai_stone_set(s, -1, (st->mat + dir + BN_NMAT) % BN_NMAT, 0);
    return bonsai_stone_set(s, -1, -1, dir > 0 ? (st->bars >= 2 ? 4 : 2) : (st->bars > 2 ? 2 : 1));   /* 1, 2, 4: no wrap */
}
int bonsai_stone_remove(bonsai_t *s)
{
    uint32_t i = s->stone_sel, k;
    if (i >= s->nloop) return -1;
    if (s->nloop <= 1u) return -2;              /* the pot needs one stone */
    for (k = i; k + 1u < s->nloop; k++) s->loop[k] = s->loop[k + 1u];
    s->nloop--;
    s->soil = BN_SOIL_OWN;
    s->stone_sel = (uint8_t)bn_clamp(s->stone_sel, 0, s->nloop - 1);
    return 0;
}
uint32_t bonsai_chord(const bn_stone_t *st, int8_t deg[4])
{
    const bn_material_t *m = &BN_MATERIAL[st->mat % BN_NMAT];
    uint32_t i;
    for (i = 0; i < m->n; i++) deg[i] = (int8_t)(st->deg + m->steps[i]);
    return m->n;
}
uint32_t bonsai_loop_bars(const bonsai_t *s)
{
    uint32_t i, b = 0;
    for (i = 0; i < s->nloop; i++) b += s->loop[i].bars;
    return b;
}
uint32_t bonsai_stone_at(const bonsai_t *s, int32_t bar, uint32_t *offset)
{
    int32_t total = (int32_t)bonsai_loop_bars(s), off;
    uint32_t i;
    if (offset) *offset = 0;
    if (total <= 0) return 0;
    off = bar % total;
    if (off < 0) off += total;
    for (i = 0; i < s->nloop; i++) {
        if (off < s->loop[i].bars) { if (offset) *offset = (uint32_t)off; return i; }
        off -= s->loop[i].bars;
    }
    return 0;
}

/* ---- the starter: the tree a first power-on begins with (not in the JS, which starts from its worked example).
 * 6 to 12 phrases of 3 to 8 notes, made up here and watered with bonsai_water like a player's, so the invariant
 * holds by the same code. Every walk begins on the trunk (the root); a phrase goes on from there mostly by steps,
 * with a few leaps, and ends on a chord tone (1, b3, 5), its last note a quarter. A phrase often follows the
 * branches that are there before it leaves them (more often near the trunk: two or three openings, forks further
 * up), and some phrases are watered two or three times, so the branches differ in thickness. At most
 * BN_STARTER_NODES branches: room to grow. The same seed grows the same tree. */
static uint32_t bn_mix(uint32_t x)              /* seeds that differ by a bit give trees that have nothing in common */
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
static int bn_chord_tone(int32_t d) { int32_t m = bn_mod7(d); return m == 0 || m == 2 || m == 4; }
static uint32_t bn_pick_kid(bonsai_t *s, uint32_t n, uint32_t chord_only)   /* a child by its count; BN_NONE: none */
{
    const bn_node_t *a = &s->n[n];
    uint32_t tot = 0, cum = 0, i, t;
    for (i = 0; i < a->nkids; i++)
        if (!chord_only || bn_chord_tone(s->n[a->kids[i]].ph[0].d)) tot += (uint32_t)s->n[a->kids[i]].c;
    if (!tot) return BN_NONE;
    t = bn_scale(bn_rnd(s), tot);
    for (i = 0; i < a->nkids; i++)
        if (!chord_only || bn_chord_tone(s->n[a->kids[i]].ph[0].d)) {
            cum += (uint32_t)s->n[a->kids[i]].c;
            if (t < cum) return a->kids[i];
        }
    return BN_NONE;
}
static uint32_t bn_starter_phrase(bonsai_t *s, bn_note_t *ph, uint32_t want, uint32_t room)   /* room: new branches allowed */
{
    static const uint32_t FOLLOW[4] = {1717986918u, 3006477107u, 2362232012u, 1717986918u};   /* 0.4 0.7 0.55 0.4 */
    uint32_t n = 0, len = 0, fresh = 0, i;
    int32_t d = 0;
    while (len < BN_MAX_PHRASE) {
        uint32_t nk = n != BN_NONE ? s->n[n].nkids : 0u, left = room - fresh, make, last, pick = BN_NONE, x;
        make = left && nk < BN_MAX_KIDS && (n == BN_NONE || len + left >= 3u);   /* (never a phrase under 3 notes) */
        last = len + 1u >= want;
        if (nk) {                               /* follow a branch that is there? The last note: only onto a chord tone */
            pick = bn_pick_kid(s, n, last);
            if (pick == BN_NONE) {
                if (!make) { pick = bn_pick_kid(s, n, 0); want = len + 2u; }   /* no way to end here: a note longer */
            } else if (make && nk < (last ? BN_MAX_KIDS : 3u) && !(len == 0u && nk >= 2u && bn_rnd(s) < 3006477107u)
                       && bn_rnd(s) >= FOLLOW[len < 4u ? len : 3u]) pick = BN_NONE;
        }
        if (pick == BN_NONE) {
            int32_t e = d, k;
            if (!make) break;                   /* the end of a branch and no room: the phrase ends here, as one did before */
            x = bn_rnd(s);
            if (left <= 1u) { last = 1; want = len + 1u; }   /* the last branch there is room for: the phrase ends on it */
            if (last) {                         /* the nearest chord tones, one side first */
                for (k = 1; k <= 4 && e == d; k++) {
                    int32_t a = x & 1u ? d + k : d - k, b = x & 1u ? d - k : d + k;
                    if (a >= -3 && a <= 9 && bn_chord_tone(a)) e = a;
                    else if (b >= -3 && b <= 9 && bn_chord_tone(b)) e = b;
                }
            } else {                            /* a step 0.4 up 0.36 down, a third 0.08 0.07, a fourth 0.03 0.03, a fifth up */
                k = x < 1717986918u ? 1 : x < 3264175144u ? -1 : x < 3607772528u ? 2 : x < 3908420239u ? -2
                    : x < 4037269258u ? 3 : x < 4166118277u ? -3 : 4;
                e = d + k;
                if (e < -3 || e > 9) e = d - k; /* (the register of a walk: a fourth below the root to a tenth above) */
            }
            d = e;
            x = bn_rnd(s);
            ph[len].d = (int8_t)d;
            ph[len].l = last ? 4 : x < 1073741824u ? 1 : x < 3865470566u ? 2 : 4;   /* a 16th 0.25, an eighth 0.65, a quarter */
            pick = BN_NONE;
            for (i = 0; i < nk; i++)
                if (s->n[s->n[n].kids[i]].ph[0].d == d) pick = s->n[n].kids[i];   /* (it met a branch after all) */
            if (pick == BN_NONE) fresh++;
            n = pick;
        } else {
            n = pick;
            ph[len] = s->n[n].ph[0];
            d = ph[len].d;
        }
        len++;
        if (len >= want) break;
    }
    return len;
}
void bonsai_grow_starter(bonsai_t *s, uint32_t seed)
{
    static const uint8_t WANT[10] = {3, 4, 4, 5, 5, 5, 6, 6, 7, 8};
    bn_note_t ph[BN_MAX_PHRASE];
    uint32_t phrases, i, k, n, reps, alive;
    bonsai_init(s, bn_mix(seed ? seed : 2024u));
    phrases = 6u + bn_scale(bn_rnd(s), 7);      /* 6..12 */
    for (i = 0; i < phrases; i++) {
        alive = bonsai_alive(s);
        n = bn_starter_phrase(s, ph, i ? WANT[bn_scale(bn_rnd(s), 10)] : 5u + bn_scale(bn_rnd(s), 3),
                              alive < BN_STARTER_NODES ? BN_STARTER_NODES - alive : 0u);
        reps = i ? 1u : 2u;                     /* the first phrase is the tree's theme: twice at least */
        if (bn_rnd(s) < 1503238553u) reps += 1u + (bn_rnd(s) < 1288490189u);   /* 0.35: again, 0.3 of those: once more */
        for (k = 0; k < reps; k++) bonsai_water(s, ph, n, 0);
    }
    s->water = 60;                              /* a fresh tree: day 1, calm, water for four calm days */
    s->nwatered = 0;                            /* (nothing was "just watered": no glow) */
}

/* ---- saving. Bytes, little endian, no padding, so the record is the same on the chip and on the host:
 *   0  'B' 'N'     2  BN_SAVE_VER     3  bit 0 dreams, 1 dreams placed evenly, 2 grafts, 3 two-note branches
 *   4  rng (4)     8  day (4)         12 water   13 weather   14 root   15 octave   16 selected
 *   17 branches that follow           18 stones  19 soil      20 the stone selected
 *   21 the loop, 8 x (degree | material << 3 | bars code << 6: 0 1 2 = 1 2 4 bars)        29..31  0
 *   32 the branches, depth-first (a branch after the one it hangs on, forks in their order), 15 bytes each:
 *      id, parent, count (4), the day it grew (4), bit 0 a dream | bit 1 two notes, degree length degree length
 * Reading checks every field and then the tree's invariant: a record that does not hold is refused whole. */
static void bn_put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t bn_get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

uint32_t bonsai_pack(const bonsai_t *s, uint8_t buf[BN_SAVE_MAX])
{
    uint8_t order[BN_MAX_NODES], *p = buf;
    uint32_t n = bonsai_dfs(s, order), i;
    for (i = 0; i < BN_SAVE_HEAD; i++) p[i] = 0;
    p[0] = 'B'; p[1] = 'N'; p[2] = BN_SAVE_VER;
    p[3] = (uint8_t)((s->dreams ? 1u : 0u) | (s->sprout_even ? 2u : 0u) | (s->grafts ? 4u : 0u) | (s->size == 2u ? 8u : 0u));
    bn_put32(p + 4, s->rng);
    bn_put32(p + 8, s->day);
    p[12] = (uint8_t)s->water; p[13] = s->weather; p[14] = s->root; p[15] = (uint8_t)s->octave; p[16] = s->selected;
    p[17] = (uint8_t)n; p[18] = s->nloop; p[19] = s->soil; p[20] = s->stone_sel;
    for (i = 0; i < BN_MAX_STONES && i < s->nloop; i++)
        p[21u + i] = (uint8_t)(s->loop[i].deg | s->loop[i].mat << 3 | (s->loop[i].bars == 4u ? 2u : s->loop[i].bars == 2u ? 1u : 0u) << 6);
    p += BN_SAVE_HEAD;
    for (i = 0; i < n; i++, p += BN_SAVE_NODE) {
        const bn_node_t *a = &s->n[order[i]];
        p[0] = order[i]; p[1] = a->parent;
        bn_put32(p + 2, (uint32_t)a->c);
        bn_put32(p + 6, a->born);
        p[10] = (uint8_t)((a->dream ? 1u : 0u) | (a->nph == 2u ? 2u : 0u));
        p[11] = (uint8_t)a->ph[0].d; p[12] = a->ph[0].l;
        p[13] = a->nph == 2u ? (uint8_t)a->ph[1].d : 0; p[14] = a->nph == 2u ? a->ph[1].l : 0;
    }
    return (uint32_t)(p - buf);
}

static int bn_unpack(bonsai_t *s, const uint8_t *p, uint32_t len)
{
    const uint8_t *head = p;
    uint32_t n, i;
    if (len < BN_SAVE_HEAD || p[0] != 'B' || p[1] != 'N' || p[2] != BN_SAVE_VER) return -1;
    n = p[17];
    if (!n || n > BN_MAX_NODES || len != BN_SAVE_HEAD + n * BN_SAVE_NODE) return -1;
    if (p[3] > 15u || p[12] > 100u || p[13] >= BN_NWEATHER || p[14] > 11u || (int8_t)p[15] < -2 || (int8_t)p[15] > 2) return -1;
    if (!p[18] || p[18] > BN_MAX_STONES || (p[19] >= BN_NSOIL && p[19] != BN_SOIL_OWN)) return -1;
    if (p[20] > (p[18] < BN_MAX_STONES ? p[18] : p[18] - 1u) || p[29] || p[30] || p[31]) return -1;
    s->dreams = p[3] & 1u; s->sprout_even = p[3] >> 1 & 1u; s->grafts = p[3] >> 2 & 1u; s->size = p[3] & 8u ? 2 : 1;
    s->rng = bn_get32(p + 4);
    if (!s->rng) return -1;
    s->day = bn_get32(p + 8);
    s->water = p[12]; s->weather = p[13]; s->root = p[14]; s->octave = (int8_t)p[15];
    s->nloop = p[18]; s->soil = p[19]; s->stone_sel = p[20];
    for (i = 0; i < BN_MAX_STONES; i++) {
        uint32_t b = p[21u + i];
        if (i >= s->nloop) { if (b) return -1; continue; }
        if ((b & 7u) > 6u || (b >> 3 & 7u) >= BN_NMAT || (b >> 6) > 2u) return -1;
        s->loop[i].deg = b & 7u; s->loop[i].mat = b >> 3 & 7u; s->loop[i].bars = (uint8_t)(1u << (b >> 6));
    }
    s->n[0].alive = 0;                          /* (bonsai_init grew a trunk: the record brings its own) */
    p += BN_SAVE_HEAD;
    for (i = 0; i < n; i++, p += BN_SAVE_NODE) {
        uint32_t id = p[0], parent = p[1];
        bn_node_t *a;
        if (id >= BN_MAX_NODES || s->n[id].alive || p[10] > 3u || !p[12]) return -1;
        if (i == 0 ? (id != 0u || parent != BN_NONE) : (parent >= BN_MAX_NODES || !s->n[parent].alive)) return -1;
        if (i && (s->n[parent].nkids >= BN_MAX_KIDS || s->n[parent].depth >= BN_MAX_DEPTH)) return -1;
        a = &s->n[id];
        a->alive = 1;
        a->parent = (uint8_t)parent;
        a->depth = i ? (uint8_t)(s->n[parent].depth + 1u) : 0;
        a->c = (int32_t)bn_get32(p + 2);
        a->born = bn_get32(p + 6);
        a->dream = p[10] & 1u;
        a->nph = p[10] & 2u ? 2 : 1;
        a->ph[0].d = (int8_t)p[11]; a->ph[0].l = p[12];
        a->ph[1].d = (int8_t)p[13]; a->ph[1].l = p[14];
        if (a->c < 0 || (a->nph == 2u ? !p[14] : (p[13] || p[14]))) return -1;
        if ((int8_t)p[11] < -64 || (int8_t)p[11] > 64 || (int8_t)p[13] < -64 || (int8_t)p[13] > 64) return -1;   /* (far past any key) */
        a->nkids = 0;
        if (i) s->n[parent].kids[s->n[parent].nkids++] = (uint8_t)id;
    }
    s->selected = head[16];
    return bonsai_consistent(s) ? 0 : -1;
}
int bonsai_unpack(bonsai_t *s, const uint8_t *buf, uint32_t n)
{
    uint32_t seed = s->rng;
    bonsai_init(s, seed);
    if (!bn_unpack(s, buf, n)) return 0;
    bonsai_init(s, seed);
    return -1;
}
