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
 * Not here (later milestones): the pot's chord loop, the backdrop, swing. */
#include "bonsai.h"

static const uint8_t BN_SCALE[7] = {0, 2, 3, 5, 7, 9, 10};      /* dorian */

/* k, stop, bpm, water a day, the chance of a graft, dreams a day: the JS table (graft * 2^32, rounded up) */
const bn_weather_t BN_WEATHER[BN_NWEATHER] = {
    {"CALM", BN_K_1, 10, 96, 15, 1, 644245095u},                /* 0.15 */
    {"SUN", BN_K_2, 8, 112, 30, 1, 214748365u},                 /* 0.05 */
    {"RAIN", BN_K_1, 6, 92, -25, 1, 644245095u},
    {"WIND", BN_K_HALF, 10, 104, 20, 1, 1717986919u},           /* 0.4 */
    {"FOG", BN_K_1, 40, 80, 8, 1, 429496730u},                  /* 0.1 */
    {"FROST", BN_K_1_5, 15, 70, 0, 0, 429496730u},
    {"STORM", BN_K_035, 5, 128, -35, 2, 2362232013u},           /* 0.55 */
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
