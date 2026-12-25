/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov's model on the host (firmware/src/bonsai.c): the worked example, the weights, a trim, a dry day,
 * the pot's chord loop, saving (pack, unpack, the same tree; damaged records), the starter tree, and a long random run that checks the invariant (count >= the children's counts) and the pool after every action.
 *   cc -Ifirmware/src -o build/host/bonsai_test tests/bonsai_test.c firmware/src/bonsai.c -lm && build/host/bonsai_test */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "bonsai.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

static uint32_t tr;
static uint32_t trnd(void) { tr ^= tr << 13; tr ^= tr >> 17; tr ^= tr << 5; return tr; }

static void water(bonsai_t *s, const int8_t *d, uint32_t n)
{
    bn_note_t ph[16];
    uint32_t i;
    for (i = 0; i < n; i++) { ph[i].d = d[i]; ph[i].l = 2; }
    bonsai_water(s, ph, n, 0);
}
static int kid(const bonsai_t *s, uint32_t n, int d)   /* the child of n that plays degree d */
{
    uint32_t i;
    for (i = 0; i < s->n[n].nkids; i++)
        if (s->n[s->n[n].kids[i]].ph[0].d == d) return s->n[n].kids[i];
    return -1;
}

static void example(void)
{
    static const int8_t CALL[] = {2, 4, 5, 7}, VARIANT[] = {2, 4, 3, 1}, ANSWER[] = {4, 3, 1, 0};   /* b3 5 6 1' / b3 5 4 2 / 5 4 2 1 */
    bonsai_t s;
    bn_opt_t o[BN_MAX_KIDS + 1];
    uint32_t sum, n, i, first[2] = {0, 0}, second[3] = {0, 0, 0}, walks = 60000, via = 0;
    int b3, b5, five;
    char name[64];
    bn_day_t day;
    bonsai_init(&s, 7);
    s.dreams = 0;
    CHECK(bonsai_alive(&s) == 1 && s.n[0].c == 0 && s.water == 40 && s.day == 1);
    water(&s, CALL, 4); water(&s, CALL, 4); water(&s, VARIANT, 4); water(&s, ANSWER, 4);
    CHECK(s.water == 100 && s.n[0].c == 4 && bonsai_alive(&s) == 11 && bonsai_consistent(&s));
    b3 = kid(&s, 0, 2); five = kid(&s, 0, 4);
    CHECK(b3 > 0 && five > 0 && s.n[b3].c == 3 && s.n[five].c == 1);
    n = bonsai_fork(&s, 0, o, &sum);            /* the trunk: 3/4 and 1/4, and no stop */
    CHECK(n == 2 && o[0].id == b3 && o[1].id == five);
    CHECK(o[0].w * 4u == sum * 3u && o[1].w * 4u == sum);
    printf("  trunk fork: %u/%u and %u/%u (3/4, 1/4)\n", o[0].w, sum, o[1].w, sum);
    b5 = kid(&s, (uint32_t)b3, 4);
    CHECK(b5 > 0 && s.n[b5].c == 3 && bonsai_ends(&s, (uint32_t)b5) == 0);
    n = bonsai_fork(&s, (uint32_t)b5, o, &sum); /* after b3 5: 6 with 2/3, 4 with 1/3, stop 0 */
    CHECK(n == 3 && s.n[o[0].id].ph[0].d == 5 && s.n[o[1].id].ph[0].d == 3 && o[2].id == -1);
    CHECK(o[0].w * 3u == sum * 2u && o[1].w * 3u == sum && o[2].w == 0);
    printf("  fork after b3 5: %u/%u and %u/%u, stop %u (2/3, 1/3, 0)\n", o[0].w, sum, o[1].w, sum, o[2].w);
    bonsai_phrase_name(name, s.n[o[0].id].ph, 1);
    CHECK(!strcmp(name, "6"));

    for (i = 0; i < walks; i++) {               /* and the walks do follow those odds */
        bonsai_play(&s, 0);
        CHECK(s.walk.npath == 5 && s.walk.nnotes == 5 && s.walk.notes[0].midi == 60);   /* every phrase is 4 long: no early stop */
        first[s.walk.path[1] == b3 ? 0 : 1]++;
        if (s.walk.path[1] == b3) { via++; second[s.n[s.walk.path[3]].ph[0].d == 5 ? 0 : 1]++; }
    }
    printf("  %u walks: b3 %.4f (0.75), then 6 %.4f (0.6667)\n", walks, (double)first[0] / walks, (double)second[0] / via);
    CHECK(fabs((double)first[0] / walks - 0.75) < 0.01);
    CHECK(fabs((double)second[0] / via - 2.0 / 3.0) < 0.01);
    bonsai_play(&s, 7);                         /* transposed to the key pressed: G */
    CHECK(s.root == 7 && s.walk.notes[0].midi == 67);
    bonsai_play(&s, -7);                        /* the FM-1's lowest key, F3 */
    CHECK(s.root == 5 && s.walk.notes[0].midi == 53);

    bonsai_day(&s, &day);                       /* dreams off: a day only dries (calm: 15) */
    CHECK(day.what == BN_DAY_DREAMS_OFF && s.water == 85 && s.day == 2 && bonsai_alive(&s) == 11);

    s.selected = (uint8_t)kid(&s, (uint32_t)b5, 5);   /* trim 6 (and 1' above it): the two calls are forgotten */
    CHECK(bonsai_trim(&s, s.selected) == 0);
    CHECK(s.n[0].c == 2 && s.n[b3].c == 1 && s.n[b5].c == 1 && bonsai_alive(&s) == 9 && s.selected == b5);
    CHECK(bonsai_consistent(&s) && bonsai_trim(&s, 0) == -1);
    CHECK(bonsai_trim(&s, (uint32_t)b3) == 0);  /* b3 and all above it */
    CHECK(s.n[0].c == 1 && bonsai_alive(&s) == 5 && s.selected == 0 && bonsai_consistent(&s));

    s.weather = BN_SUN;                         /* three thirsty days: 85 -> 55 -> 25 -> 0, then it forgets 5 4 2 1 */
    bonsai_day(&s, &day); bonsai_day(&s, &day);
    CHECK(s.water == 25 && bonsai_alive(&s) == 5);
    bonsai_day(&s, &day);
    CHECK(s.water == 0 && day.what == BN_DAY_FORGOT_ALL && bonsai_alive(&s) == 1 && s.n[0].c == 0 && bonsai_consistent(&s));
    bonsai_day(&s, &day);
    CHECK(day.what == BN_DAY_NOTHING);
}

static void dreams(void)
{
    static const int8_t CALL[] = {2, 4, 5, 7};
    bonsai_t s;
    bn_day_t day;
    uint32_t i, n;
    bonsai_init(&s, 7);
    water(&s, CALL, 4);
    bonsai_day(&s, &day);                       /* calm, water 65 -> 50: one dream, count 1, +1 along its path */
    CHECK(day.what == BN_DAY_OK && day.dreamt + day.again == 1 && s.water == 50 && bonsai_consistent(&s));
    if (day.dreamt) {
        const bn_node_t *d = &s.n[day.node];
        int step = d->ph[0].d - s.n[d->parent].ph[s.n[d->parent].nph - 1].d;
        CHECK(d->dream && d->c == 1 && s.n[0].c == 2 && bonsai_alive(&s) == 6);
        CHECK(step >= -3 && step <= 4 && step != 0);
    }
    s.weather = BN_FROST;                       /* too cold to dream, and no drying */
    n = bonsai_alive(&s);
    bonsai_day(&s, &day);
    CHECK(day.what == BN_DAY_COLD && bonsai_alive(&s) == n && s.water == 50);
    s.weather = BN_STORM;                       /* two dreams a day, and it rains */
    bonsai_day(&s, &day);
    CHECK(day.dreamt + day.again == 2 && s.water == 85);
    for (i = 0; i < BN_MAX_NODES; i++)          /* watering a dream's path makes it the player's */
        if (s.n[i].alive && s.n[i].dream && s.n[i].parent == 0) {
            int8_t d = s.n[i].ph[0].d;
            int32_t c = s.n[i].c;
            water(&s, &d, 1);
            CHECK(!s.n[i].dream && s.n[i].c == c + 1);
            break;
        }
    CHECK(bonsai_consistent(&s));
}

static void weights(void)
{
    static const double K[5] = {1.0, 2.0, 0.5, 1.5, 0.35};
    uint32_t k, c;
    double worst = 0;
    for (k = 0; k < 5; k++)
        for (c = 0; c <= 1023; c++) {
            double want = pow(c, K[k]) * 256.0, got = bonsai_pow_q8(c, k), err = c ? fabs(got - want) / want : got;
            if (err > worst) worst = err;
        }
    printf("  count^k as Q8 integers, k = 1, 2, 0.5, 1.5, 0.35, counts 0..1023: worst error %.3f %%\n", worst * 100.0);
    CHECK(worst < 0.004);
    CHECK(bonsai_pow_q8(4, BN_K_2) == 16 * 256 && bonsai_pow_q8(9, BN_K_HALF) == 3 * 256 && bonsai_pow_q8(4, BN_K_1_5) == 8 * 256);
    for (c = -24; (int32_t)c <= 24; c++) {      /* degrees and semitones, both ways, below the root too */
        int32_t d = (int32_t)c;
        CHECK(bonsai_semi_to_deg(bonsai_deg_to_semi(d)) == d);
    }
    CHECK(bonsai_deg_to_semi(2) == 3 && bonsai_deg_to_semi(7) == 12 && bonsai_deg_to_semi(-1) == -2 && bonsai_semi_to_deg(-5) == -3);
}

static void big_counts(void)                    /* counts far above 1023: the weights still fit, the odds stay */
{
    bonsai_t s;
    bn_opt_t o[BN_MAX_KIDS + 1];
    uint32_t sum, n, w;
    bonsai_init(&s, 3);
    water(&s, (int8_t[]){2, 4}, 2);
    water(&s, (int8_t[]){4}, 1);
    s.n[kid(&s, 0, 2)].c = 3000000; s.n[kid(&s, kid(&s, 0, 2), 4)].c = 3000000; s.n[kid(&s, 0, 4)].c = 1000000; s.n[0].c = 4000000;
    CHECK(bonsai_consistent(&s));
    for (w = 0; w < BN_NWEATHER; w++) {
        uint64_t tot = 0;
        s.weather = (uint8_t)w;
        n = bonsai_fork(&s, 0, o, &sum);
        for (uint32_t i = 0; i < n; i++) tot += o[i].w;
        CHECK(tot == sum && sum > 0);
        if (w == BN_CALM) CHECK(fabs((double)o[0].w / sum - 0.75) < 0.002);
        if (w == BN_SUN) CHECK(fabs((double)o[0].w / sum - 0.9) < 0.002);
        bonsai_play(&s, 0);
    }
}

static void stress(uint32_t seed, uint32_t actions, uint32_t *peak)
{
    bonsai_t s;
    uint32_t i, k, bad = 0;
    bn_day_t day;
    tr = seed * 2654435761u + 1u;
    bonsai_init(&s, seed);
    for (i = 0; i < actions && !bad; i++) {
        uint32_t what = trnd() % 100u, alive;
        if (what < 30u) {                       /* water a phrase: few degrees, so paths meet and fill forks */
            bn_note_t ph[16];
            uint32_t n = trnd() % 11u, span = 2u + trnd() % 6u;
            for (k = 0; k < n; k++) { ph[k].d = (int8_t)((int32_t)(trnd() % span) - 1); ph[k].l = (uint8_t)(1u + trnd() % 4u); }
            bonsai_water(&s, ph, n, 0);
        } else if (what < 55u) bonsai_day(&s, &day);
        else if (what < 65u) bonsai_trim(&s, trnd() % BN_MAX_NODES);
        else if (what < 70u) bonsai_trim(&s, s.selected);
        else if (what < 85u) {
            bonsai_play(&s, (int32_t)(trnd() % 40u) - 12);
            if (s.walk.npath < 1 || s.walk.npath > BN_MAX_STEPS + 1 || s.walk.nnotes > BN_MAX_WALK || s.walk.path[0] != 0) bad = 1;
            for (k = 1; k < s.walk.npath && !s.grafts; k++)   /* without grafts a walk climbs branch by branch */
                if (s.n[s.walk.path[k]].parent != s.walk.path[k - 1]) bad = 1;
        } else if (what < 90u) bonsai_select_step(&s, (int32_t)(trnd() % 7u) - 3);
        else if (what < 94u) bonsai_weather_step(&s, (int32_t)(trnd() % 5u) - 2);
        else if (what < 96u) s.size = (uint8_t)(1u + trnd() % 2u);
        else if (what < 97u) s.grafts ^= 1u;
        else if (what < 98u) s.sprout_even ^= 1u;
        else if (what < 99u) s.dreams ^= 1u;
        else bonsai_octave_step(&s, (int32_t)(trnd() % 3u) - 1);
        alive = bonsai_alive(&s);
        if (alive > *peak) *peak = alive;
        if (!bonsai_consistent(&s) || alive > BN_MAX_NODES || s.octave < -2 || s.octave > 2) bad = 1;
        for (k = 0; k < s.walk.npath; k++)
            if (!s.n[s.walk.path[k]].alive) bad = 1;
    }
    if (bad) { printf("  FAIL stress seed %u at action %u\n", seed, i); fails++; }
}

/* the pot's chord loop: the soils, select, add, step, set, remove, the chords, which stone sounds in a bar */
static void pot(void)
{
    bonsai_t s;
    int8_t d[4];
    uint32_t off, i;
    bonsai_init(&s, 7);
    CHECK(s.nloop == 2 && s.soil == 0 && s.stone_sel == 0 && bonsai_loop_bars(&s) == 4);   /* loam: 1 and 4, two bars each */
    CHECK(s.loop[0].deg == 0 && s.loop[1].deg == 3 && s.loop[0].mat == BN_GRANITE && s.loop[1].bars == 2);
    CHECK(bonsai_chord(&s.loop[1], d) == 3 && d[0] == 3 && d[1] == 5 && d[2] == 7);          /* 4: a triad on the 4th degree */
    CHECK(bonsai_stone_at(&s, 0, &off) == 0 && off == 0 && bonsai_stone_at(&s, 1, &off) == 0 && off == 1);
    CHECK(bonsai_stone_at(&s, 2, &off) == 1 && off == 0 && bonsai_stone_at(&s, 7, &off) == 1 && off == 1);
    CHECK(bonsai_stone_at(&s, -1, &off) == 1 && off == 1 && bonsai_stone_at(&s, 4000, &off) == 0 && off == 0);
    bonsai_soil_step(&s, 1);                    /* clay: 1, b7, 4, 1 in jade */
    CHECK(s.soil == 1 && s.nloop == 4 && bonsai_loop_bars(&s) == 8 && s.loop[3].mat == BN_JADE);
    CHECK(bonsai_chord(&s.loop[3], d) == 4 && d[3] == 6);
    bonsai_stone_select(&s, 1);                 /* stone 2: b7, the basin; cedar = sus4 */
    CHECK(s.stone_sel == 1 && s.loop[1].deg == 6);
    CHECK(bonsai_stone_step(&s, BN_F_MAT, 1) == 1 && s.loop[1].mat == BN_CEDAR && s.soil == BN_SOIL_OWN);
    CHECK(bonsai_chord(&s.loop[1], d) == 3 && d[0] == 6 && d[1] == 9 && d[2] == 10);
    bonsai_stone_select(&s, 3);                 /* past the last stone: the "+" place, and no further */
    CHECK(s.stone_sel == 4);
    bonsai_stone_select(&s, 5);
    CHECK(s.stone_sel == 4);
    CHECK(bonsai_stone_step(&s, BN_F_DEG, 1) == -1 && bonsai_stone_remove(&s) == -1 && bonsai_stone_set(&s, 2, -1, 0) == -1);
    CHECK(bonsai_stone_add(&s, 3, -1, 0) == 0 && s.nloop == 5 && s.stone_sel == 4);         /* a 4 (the torii), granite, 2 bars */
    CHECK(s.loop[4].deg == 3 && s.loop[4].mat == BN_GRANITE && s.loop[4].bars == 2);
    CHECK(bonsai_stone_step(&s, BN_F_BARS, 1) == 1 && s.loop[4].bars == 4 && bonsai_loop_bars(&s) == 12);
    CHECK(bonsai_stone_step(&s, BN_F_BARS, 1) == 0 && s.loop[4].bars == 4);                 /* 1, 2, 4: no further */
    CHECK(bonsai_stone_step(&s, BN_F_BARS, -1) == 1 && bonsai_stone_step(&s, BN_F_BARS, -1) == 1 && s.loop[4].bars == 1);
    CHECK(bonsai_stone_step(&s, BN_F_BARS, -1) == 0);
    CHECK(bonsai_stone_step(&s, BN_F_DEG, -1) == 1 && s.loop[4].deg == 2);
    for (i = 0; i < 7; i++) bonsai_stone_step(&s, BN_F_DEG, 1);                             /* seven degrees, round */
    CHECK(s.loop[4].deg == 2);
    for (i = 0; i < BN_NMAT; i++) bonsai_stone_step(&s, BN_F_MAT, -1);
    CHECK(s.loop[4].mat == BN_GRANITE);
    CHECK(bonsai_stone_set(&s, 9, BN_IRON, 2) == 1 && s.loop[4].deg == 2 && s.loop[4].mat == BN_IRON && s.loop[4].bars == 2);
    CHECK(bonsai_stone_set(&s, 2, -1, 0) == 0);                                             /* the same again: stays */
    CHECK(bonsai_chord(&s.loop[4], d) == 3 && d[1] == 6 && d[2] == 9);                      /* an open fifth: 1 5 8 */
    while (s.nloop < BN_MAX_STONES) CHECK(bonsai_stone_add(&s, s.nloop, BN_GOLD, 1) == 0);
    CHECK(bonsai_stone_add(&s, 0, 0, 1) == -1 && s.nloop == 8 && s.stone_sel == 7);         /* eight at most */
    bonsai_stone_select(&s, 1);
    CHECK(s.stone_sel == 7);                    /* a full pot has no "+" place */
    bonsai_stone_select_at(&s, 2);
    CHECK(bonsai_stone_remove(&s) == 0 && s.nloop == 7 && s.stone_sel == 2 && s.loop[2].mat == BN_JADE);
    while (s.nloop > 1) { bonsai_stone_select_at(&s, s.nloop - 1); CHECK(bonsai_stone_remove(&s) == 0); }
    CHECK(bonsai_stone_remove(&s) == -2 && s.nloop == 1 && s.stone_sel == 0);               /* the pot needs one stone */
    bonsai_soil_step(&s, -1);                   /* from an own loop backwards: the last soil */
    CHECK(s.soil == 3 && s.nloop == 2 && s.loop[0].deg == 3 && s.loop[0].mat == BN_MOSS && s.loop[1].mat == BN_GOLD && s.loop[1].bars == 4);
    bonsai_soil_step(&s, 1);
    CHECK(s.soil == 0);
    bonsai_soil(&s, 9);                         /* no such soil: nothing changes */
    CHECK(s.soil == 0 && s.nloop == 2);
    CHECK(BN_BACKDROP[BN_FOG].shift == -12 && BN_BACKDROP[BN_FROST].bell[0] == 'x' && BN_BACKDROP[BN_STORM].tex == BN_TEX_RUMBLE);
    CHECK(BN_WEATHER[BN_WIND].swing == 25 && BN_WEATHER[BN_STORM].swing == 40);
}

/* saving: what bonsai_pack writes, bonsai_unpack reads back as the same tree, and the two then live the same life */
static int same(const bonsai_t *a, const bonsai_t *b)
{
    uint32_t i, k;
    if (a->rng != b->rng || a->day != b->day || a->water != b->water || a->weather != b->weather || a->size != b->size ||
        a->root != b->root || a->selected != b->selected || a->octave != b->octave || a->dreams != b->dreams ||
        a->sprout_even != b->sprout_even || a->grafts != b->grafts || a->nloop != b->nloop || a->soil != b->soil ||
        a->stone_sel != b->stone_sel) return 0;
    for (i = 0; i < a->nloop; i++)
        if (a->loop[i].deg != b->loop[i].deg || a->loop[i].mat != b->loop[i].mat || a->loop[i].bars != b->loop[i].bars) return 0;
    for (i = 0; i < BN_MAX_NODES; i++) {
        const bn_node_t *x = &a->n[i], *y = &b->n[i];
        if (x->alive != y->alive) return 0;
        if (!x->alive) continue;
        if (x->c != y->c || x->born != y->born || x->dream != y->dream || x->nph != y->nph || x->nkids != y->nkids ||
            x->parent != y->parent || x->depth != y->depth) return 0;
        for (k = 0; k < x->nph; k++)
            if (x->ph[k].d != y->ph[k].d || x->ph[k].l != y->ph[k].l) return 0;
        for (k = 0; k < x->nkids; k++)
            if (x->kids[k] != y->kids[k]) return 0;
    }
    return 1;
}
static void act(bonsai_t *s, uint32_t what, uint32_t r)   /* one random action (r: more random bits) */
{
    bn_day_t day;
    bn_note_t ph[16];
    uint32_t n, k;
    switch (what % 16u) {
    case 0: case 1: case 2: case 3:
        n = r % 9u;
        for (k = 0; k < n; k++) { ph[k].d = (int8_t)((int32_t)((r >> (2u * k)) % 5u) - 1); ph[k].l = (uint8_t)(1u + (r >> k) % 4u); }
        bonsai_water(s, ph, n, 0);
        break;
    case 4: case 5: case 6: bonsai_day(s, &day); break;
    case 7: bonsai_trim(s, r % BN_MAX_NODES); break;
    case 8: bonsai_play(s, (int32_t)(r % 40u) - 12); break;
    case 9: bonsai_select_step(s, (int32_t)(r % 7u) - 3); break;
    case 10: bonsai_weather_step(s, (int32_t)(r % 5u) - 2); break;
    case 11: s->size = (uint8_t)(1u + r % 2u); s->grafts = r >> 1 & 1u; s->sprout_even = r >> 2 & 1u; s->dreams = (r >> 3 & 3u) != 0u; break;
    case 12: bonsai_octave_step(s, (int32_t)(r % 3u) - 1); break;
    case 13: bonsai_stone_select(s, (int32_t)(r % 5u) - 2); if (r & 64u) bonsai_stone_add(s, (int32_t)(r >> 8), (int32_t)(r >> 12) % BN_NMAT, 1 << (r >> 16) % 3u); break;
    case 14: bonsai_stone_step(s, r % 3u, r & 8u ? 1 : -1); if ((r & 0x70u) == 0x70u) bonsai_stone_remove(s); break;
    default: if (r & 1u) bonsai_soil_step(s, r & 2u ? 1 : -1); break;
    }
}
static void saving(void)
{
    static bonsai_t a, b;
    uint8_t buf[BN_SAVE_MAX], bad[BN_SAVE_MAX];
    uint32_t seed, i, n, most = 0, trees = 0, refused = 0, taken = 0;
    bonsai_init(&a, 5);                         /* a seedling: the head and the trunk */
    n = bonsai_pack(&a, buf);
    CHECK(n == BN_SAVE_HEAD + BN_SAVE_NODE && buf[0] == 'B' && buf[1] == 'N' && buf[2] == BN_SAVE_VER);
    bonsai_init(&b, 99);
    CHECK(bonsai_unpack(&b, buf, n) == 0 && same(&a, &b));
    for (seed = 1; seed <= 30; seed++) {
        tr = seed * 2246822519u + 7u;
        bonsai_init(&a, seed);
        for (i = 0; i < 400; i++) {
            uint32_t what = trnd(), r = trnd(), k;
            act(&a, what, r);
            if (i % 20u != 19u) continue;
            n = bonsai_pack(&a, buf);           /* save, load, compare ... */
            if (n > most) most = n;
            CHECK(n <= BN_SAVE_MAX && n == BN_SAVE_HEAD + BN_SAVE_NODE * bonsai_alive(&a));
            bonsai_init(&b, 1);
            CHECK(bonsai_unpack(&b, buf, n) == 0);
            CHECK(same(&a, &b) && bonsai_consistent(&b));
            trees++;
            for (k = 0; k < 40; k++) {          /* ... and the copy goes on exactly as the tree does */
                uint32_t w2 = trnd(), r2 = trnd();
                act(&a, w2, r2); act(&b, w2, r2);
                if (w2 % 16u == 8u) CHECK(a.walk.nnotes == b.walk.nnotes && a.walk.npath == b.walk.npath &&
                                          !memcmp(a.walk.notes, b.walk.notes, a.walk.nnotes * sizeof a.walk.notes[0]));
            }
            CHECK(same(&a, &b));
        }
    }
    printf("  %u trees packed, unpacked and compared (the most: %u of %u bytes), each lived on 40 actions beside its copy\n",
           trees, most, (unsigned)BN_SAVE_MAX);
    CHECK(most > BN_SAVE_HEAD + 60u * BN_SAVE_NODE);

    /* a record that is not one: refused whole, and the tree is a seedling then */
    n = bonsai_pack(&a, buf);
    CHECK(bonsai_unpack(&b, buf, n - 1) == -1 && bonsai_alive(&b) == 1 && bonsai_consistent(&b) && b.nloop == 2);
    CHECK(bonsai_unpack(&b, buf, n + 1) == -1 && bonsai_unpack(&b, buf, 0) == -1 && bonsai_unpack(&b, buf, 8) == -1);
    memcpy(bad, buf, n); bad[2] = BN_SAVE_VER + 1;             /* a later format */
    CHECK(bonsai_unpack(&b, bad, n) == -1 && bonsai_alive(&b) == 1);
    memcpy(bad, buf, n); bad[0] = 'X';
    CHECK(bonsai_unpack(&b, bad, n) == -1);
    memcpy(bad, buf, n); bad[13] = BN_NWEATHER;                /* no such weather */
    CHECK(bonsai_unpack(&b, bad, n) == -1);
    memcpy(bad, buf, n); bad[BN_SAVE_HEAD + 2] = 0; bad[BN_SAVE_HEAD + 3] = 0; bad[BN_SAVE_HEAD + 4] = 0; bad[BN_SAVE_HEAD + 5] = 0;
    CHECK(a.n[0].c == 0 || bonsai_unpack(&b, bad, n) == -1);   /* the trunk's count gone: the invariant fails */
    memset(bad, 0xFF, sizeof bad);                             /* an erased sector */
    CHECK(bonsai_unpack(&b, bad, BN_SAVE_MAX) == -1 && bonsai_alive(&b) == 1);
    tr = 12345;
    for (i = 0; i < 20000; i++) {               /* damage: whatever is read back is either refused or a sound tree */
        uint32_t k, flips = 1u + trnd() % 3u;
        memcpy(bad, buf, n);
        for (k = 0; k < flips; k++) bad[trnd() % n] ^= (uint8_t)(1u << trnd() % 8u);
        if (bonsai_unpack(&b, bad, n) == 0) { taken++; CHECK(bonsai_consistent(&b)); act(&b, 8, trnd()); act(&b, 4, 0); CHECK(bonsai_consistent(&b)); }
        else { refused++; CHECK(bonsai_alive(&b) == 1 && bonsai_consistent(&b)); }
    }
    printf("  20000 damaged records: %u refused, %u read as another sound tree (the store's CRC catches those)\n", refused, taken);
}

/* the starter tree (bonsai_grow_starter): sound, inside its limits, the same for the same seed, another for another
 * seed; its phrases start from the root by steps, end on chord tones, share their openings; a walk on it plays */
static void starter(void)
{
    static bonsai_t a, b;
    static uint8_t pa[BN_SAVE_MAX], pb[BN_SAVE_MAX], prev[BN_SAVE_MAX];
    uint32_t seed, i, k, nprev = 0, differ = 0, trees = 2000, nodes = 0, least = BN_MAX_NODES, most = 0, forks2 = 0, thick = 0;
    uint32_t steps = 0, leaps = 0, notes = 0, shortest = 99, longest = 0, tips = 0;
    for (seed = 0; seed < trees; seed++) {
        uint32_t alive, na, nb, forkdepths = 0, maxc = 0, minc = 99, deep = 0, s2 = seed * 2654435761u + (seed >> 3);
        memset(&a, 0xA5, sizeof a);             /* (it does not depend on what was there) */
        bonsai_grow_starter(&a, s2);
        bonsai_grow_starter(&b, s2);
        na = bonsai_pack(&a, pa); nb = bonsai_pack(&b, pb);
        CHECK(na == nb && !memcmp(pa, pb, na) && same(&a, &b));        /* the same seed: the same tree */
        if (seed && (na != nprev || memcmp(pa, prev, na))) differ++;   /* another seed: another tree */
        memcpy(prev, pa, na); nprev = na;
        alive = bonsai_alive(&a);
        CHECK(bonsai_consistent(&a));
        CHECK(alive >= 6 && alive <= BN_STARTER_NODES && BN_STARTER_NODES <= BN_MAX_NODES / 2);   /* a tree, and room to grow */
        CHECK(a.day == 1 && a.water == 60 && a.weather == BN_CALM && a.size == 1 && a.selected == 0 && a.nwatered == 0);
        CHECK(a.dreams == 1 && a.nloop == 2 && a.soil == 0 && a.rng != 0);
        CHECK(a.n[0].c >= 6 && a.n[0].c <= 36 && a.n[0].nkids >= 1 && a.n[0].nkids <= 3);   /* 6..12 phrases, up to 3 times each */
        nodes += alive;
        if (alive < least) least = alive;
        if (alive > most) most = alive;
        for (i = 1; i < BN_MAX_NODES; i++) {
            const bn_node_t *x = &a.n[i];
            int32_t from, m, st;
            if (!x->alive) continue;
            from = a.n[x->parent].ph[0].d;
            st = x->ph[0].d - from;
            m = ((x->ph[0].d % 7) + 7) % 7;
            CHECK(x->nph == 1 && !x->dream && x->born == 1 && x->depth >= 1 && x->depth <= BN_MAX_PHRASE);
            CHECK(x->ph[0].d >= -3 && x->ph[0].d <= 9 && (x->ph[0].l == 1 || x->ph[0].l == 2 || x->ph[0].l == 4));
            CHECK(st != 0 && st >= -4 && st <= 4);
            notes++;
            if (st == 1 || st == -1) steps++; else leaps++;
            if (bonsai_ends(&a, i) > 0) {       /* a phrase ends here: on 1, b3 or 5, three notes or more from the trunk */
                CHECK(m == 0 || m == 2 || m == 4);
                CHECK(x->depth >= 3);
                if (x->depth < shortest) shortest = x->depth;
            }
            if (!x->nkids) { CHECK(bonsai_ends(&a, i) == x->c); tips++; }
            if (x->nkids >= 2) forkdepths |= 1u << x->depth;
            if (x->depth > deep) deep = x->depth;
            if ((uint32_t)x->c > maxc) maxc = (uint32_t)x->c;
            if ((uint32_t)x->c < minc) minc = (uint32_t)x->c;
        }
        if (a.n[0].nkids >= 2) forkdepths |= 1u;
        if (deep > longest) longest = deep;
        CHECK(deep >= 5);                       /* (the theme is 5 notes or more) */
        CHECK(maxc >= 2 && maxc > minc);        /* thick and thin */
        for (k = 0, i = 0; i <= BN_MAX_DEPTH; i++) k += forkdepths >> i & 1u;
        CHECK(k >= 1);
        if (k >= 2) forks2++;
        if (maxc >= 4) thick++;
        for (i = 0; i < 20; i++) {              /* walks play: the root first, then a branch at least, in the key pressed */
            bonsai_play(&a, (int32_t)(i % 12u));
            CHECK(a.walk.nnotes >= 2 && a.walk.nnotes <= 1 + BN_MAX_PHRASE && a.walk.notes[0].midi == 60 + (int32_t)(i % 12u));
            CHECK(a.walk.npath == a.walk.nnotes && a.walk.notes[a.walk.nnotes - 1].l >= 1);
        }
        CHECK(bonsai_consistent(&a));
    }
    printf("  %u starter trees: %u..%u branches (mean %.1f, %.1f tips), phrases %u..%u notes, steps %.0f %% leaps %.0f %%, "
           "forks at two levels or more in %.0f %%, a branch used 4 times or more in %.0f %%\n", trees, least, most,
           (double)nodes / trees, (double)tips / trees, shortest, longest, 100.0 * steps / notes, 100.0 * leaps / notes, 100.0 * forks2 / trees, 100.0 * thick / trees);
    CHECK(differ == trees - 1);
    CHECK(least >= 8 && shortest == 3 && longest == BN_MAX_PHRASE);
    CHECK(steps > leaps * 3 / 2 && leaps * 10 > notes);     /* mostly steps, a few leaps */
    CHECK(forks2 * 100 > trees * 90);
    bonsai_grow_starter(&a, 0);                 /* no seed: the fixed one */
    bonsai_grow_starter(&b, 2024);
    CHECK(same(&a, &b));
    for (i = 0; i < 300; i++) {                 /* and it lives on like any tree: days, water, trims, to the pool's limit */
        bn_day_t day;
        a.weather = BN_STORM;
        bonsai_day(&a, &day);
        if (i % 7u == 3u) bonsai_trim(&a, a.n[0].kids[0]);
        CHECK(bonsai_consistent(&a) && bonsai_alive(&a) <= BN_MAX_NODES);
    }
}

int main(void)
{
    uint32_t seed, peak = 0, total = 0;
    printf("the worked example\n"); example();
    printf("dreams\n"); dreams();
    printf("weights\n"); weights(); big_counts();
    printf("the pot\n"); pot();
    printf("saving\n"); saving();
    printf("the starter tree\n"); starter();
    for (seed = 1; seed <= 40; seed++) { stress(seed, 5000, &peak); total += 5000; }
    printf("stress: %u random actions over 40 seeds, invariant and pool checked after each; most branches alive %u of %u\n",
           total, peak, BN_MAX_NODES);
    CHECK(peak > 60);                           /* (the run does fill the pot) */
    printf(fails ? "bonsai_test: %d FAILED\n" : "bonsai_test: all passed\n", fails);
    return fails ? 1 : 0;
}
