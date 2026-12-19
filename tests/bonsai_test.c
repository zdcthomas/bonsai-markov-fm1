/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov's model on the host (firmware/src/bonsai.c): the worked example, the weights, a trim, a dry day,
 * and a long random run that checks the invariant (count >= the children's counts) and the pool after every action.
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

int main(void)
{
    uint32_t seed, peak = 0, total = 0;
    printf("the worked example\n"); example();
    printf("dreams\n"); dreams();
    printf("weights\n"); weights(); big_counts();
    for (seed = 1; seed <= 40; seed++) { stress(seed, 5000, &peak); total += 5000; }
    printf("stress: %u random actions over 40 seeds, invariant and pool checked after each; most branches alive %u of %u\n",
           total, peak, BN_MAX_NODES);
    CHECK(peak > 60);                           /* (the run does fill the pot) */
    printf(fails ? "bonsai_test: %d FAILED\n" : "bonsai_test: all passed\n", fails);
    return fails ? 1 : 0;
}
