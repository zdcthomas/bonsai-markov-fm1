/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the model: a tree of branches that is a Markov chain of notes. No hardware in here: integers only,
 * no float, no 64-bit division (docs/RULES.md), so the same file runs on the FM-1 and in the host tests
 * (tests/bonsai_test.c). Ported from the `Bonsai` module of PROTOTYPE-bonsai-markov.html; bonsai.c says where it
 * differs.
 *
 *   branch   one note (size 1) or a two-note phrase (size 2), as scale degrees relative to the root key (C dorian)
 *   count    how many watered phrases use the branch. Always: count >= the sum of its children's counts; the
 *            difference is the phrases that end there (bonsai_ends)
 *   water    a phrase adds 1 along its path (new branches start at 1) and 25 water
 *   walk     from the trunk, at each fork a child by count^k or "stop" by the phrases that ended there
 *   day      water drops by the weather's use; dry: the least-used tip is forgotten once; else the tree dreams
 *   trim     a branch and all above it go; every branch below loses its count
 *   pot      the chord loop under the tree: up to 8 stones, each a chord (degree = the garden object, material = the
 *            chord's colour, 1, 2 or 4 bars); a soil is a loop to start from. The backdrop's pad plays it
 *   starter  bonsai_grow_starter: the tree of a first power-on, grown from made-up phrases watered like a player's
 *   save     bonsai_pack / bonsai_unpack: all of it that should survive a power-off, as bytes with a version */
#ifndef BONSAI_H
#define BONSAI_H
#include <stdint.h>

#define BN_MAX_NODES 96
#define BN_MAX_DEPTH 8
#define BN_MAX_KIDS 4
#define BN_MAX_STEPS 16
#define BN_MAX_PHRASE 8                         /* notes in one watering (the can) */
#define BN_MAX_WALK (2 * (BN_MAX_STEPS + 1))    /* notes a walk can play */
#define BN_NWEATHER 7
#define BN_NONE 255u                            /* no branch */
#define BN_MAX_STONES 8                         /* the pot's chord loop */
#define BN_NMAT 6
#define BN_NSOIL 4
#define BN_SOIL_OWN 255u                        /* the loop is the player's own, no soil's */
#define BN_STARTER_NODES 40u                    /* the most branches a starter tree has (bonsai_grow_starter) */
#define BN_SAVE_VER 1u                          /* the packed format; another version reads as "nothing saved" */
#define BN_SAVE_HEAD 32u
#define BN_SAVE_NODE 15u
#define BN_SAVE_MAX (BN_SAVE_HEAD + BN_MAX_NODES * BN_SAVE_NODE)   /* 1472 bytes */

enum { BN_CALM, BN_SUN, BN_RAIN, BN_WIND, BN_FOG, BN_FROST, BN_STORM };
enum { BN_K_1, BN_K_2, BN_K_HALF, BN_K_1_5, BN_K_035 };   /* the exponent k of count^k */
enum { BN_GRANITE, BN_CEDAR, BN_MOSS, BN_JADE, BN_GOLD, BN_IRON };   /* a stone's material: its chord's colour */
enum { BN_TEX_NONE, BN_TEX_RAIN, BN_TEX_WIND, BN_TEX_RUMBLE };
enum { BN_F_DEG, BN_F_MAT, BN_F_BARS };         /* a stone's fields (bonsai_stone_step) */

typedef struct { int8_t d; uint8_t l; } bn_note_t;         /* degree (0 = the root, 7 = an octave up), length in 16ths */

typedef struct {
    int32_t c;                                  /* the count */
    uint32_t born;                              /* the day it grew */
    bn_note_t ph[2];
    uint8_t alive, depth, dream, nph, nkids;
    uint8_t parent;                             /* BN_NONE: the trunk */
    uint8_t kids[BN_MAX_KIDS];
} bn_node_t;

typedef struct {
    const char *name;
    uint8_t kmode;                              /* BN_K_... */
    uint8_t stop10;                             /* the weight of "stop here", in tenths */
    uint8_t bpm;
    int8_t water_use;                           /* a day (negative: it rains) */
    uint8_t dreams;                             /* a day */
    uint32_t graft;                             /* the chance of a graft, * 2^32 */
    uint8_t swing;                              /* how far a walk's notes sway off the 16ths, percent of a 16th */
} bn_weather_t;
extern const bn_weather_t BN_WEATHER[BN_NWEATHER];

/* the backdrop a weather plays under the walks: the pad's register and brightness, a bar of drums in 16 steps
 * ('x' a hit, 'o' a soft one, '.' none), a texture. The pad's chords are the pot's */
typedef struct {
    int8_t shift;                               /* the pad's register, semitones */
    uint8_t bright;                             /* the pad's brightness, percent */
    const char *kick, *snare, *hat, *bell;
    uint8_t tex;                                /* BN_TEX_... */
} bn_backdrop_t;
extern const bn_backdrop_t BN_BACKDROP[BN_NWEATHER];

typedef struct { uint8_t deg, mat, bars; } bn_stone_t;   /* degree 0..6 (the object), BN_GRANITE.., 1 2 or 4 bars */
typedef struct { const char *name, *chord; uint8_t n, steps[4]; } bn_material_t;   /* scale steps above the degree */
extern const bn_material_t BN_MATERIAL[BN_NMAT];
typedef struct { const char *name; uint8_t n; bn_stone_t loop[4]; } bn_soil_t;
extern const bn_soil_t BN_SOIL[BN_NSOIL];
extern const char *const BN_OBJECT[7];          /* the garden object of each degree */

typedef struct { int16_t midi; uint8_t l, node; } bn_wnote_t;
typedef struct {
    int16_t key;                                /* the key pressed, semitones from middle C */
    uint8_t npath, nnotes, ngraft, weather;
    uint8_t path[BN_MAX_STEPS + 1];             /* the branches played, the trunk first */
    uint8_t graft[BN_MAX_STEPS][2];             /* jumps: from, to */
    bn_wnote_t notes[BN_MAX_WALK];
} bn_walk_t;

typedef struct {
    bn_node_t n[BN_MAX_NODES];
    uint32_t rng, day;
    int32_t water;                              /* 0..100 */
    uint8_t weather, size, root, selected;
    int8_t octave;
    uint8_t dreams, sprout_even, grafts;        /* options: dreams on (1), dreams placed evenly not by count (0), grafts (0) */
    bn_stone_t loop[BN_MAX_STONES];             /* the pot: the chord loop */
    uint8_t nloop, soil, stone_sel;             /* soil: BN_SOIL's index or BN_SOIL_OWN; stone_sel == nloop: the "+" place */
    uint8_t nwatered;
    uint8_t watered[BN_MAX_PHRASE + 1];         /* the path of the last watering */
    bn_walk_t walk;                             /* the last walk */
} bonsai_t;

typedef struct { int16_t id; int32_t c; uint32_t w; } bn_opt_t;   /* a fork's option: a child or -1 = stop; its weight */

typedef struct { uint8_t made, grew, adopted, stopped; } bn_water_t;   /* stopped: 1 too tall, 2 fork full, 3 pot full */
enum { BN_DAY_OK, BN_DAY_FORGOT_ONE, BN_DAY_FORGOT_ALL, BN_DAY_NOTHING, BN_DAY_DREAMS_OFF, BN_DAY_COLD };
typedef struct {
    uint8_t what;                               /* BN_DAY_... */
    uint8_t dreamt, again, noroom;              /* new dream branches, dreams that met a branch (+1), no room */
    uint8_t node;                               /* the tip forgotten, or the last dream */
    uint8_t was_dream;
    bn_note_t ph[2]; uint8_t nph;               /* its phrase (it may be gone by now) */
} bn_day_t;

void bonsai_init(bonsai_t *s, uint32_t seed);                  /* a seedling: only the trunk (the root note) */
void bonsai_grow_starter(bonsai_t *s, uint32_t seed);          /* a young tree that already plays: 6..12 made-up phrases
                                                                * watered on a seedling; the same seed, the same tree */
void bonsai_play(bonsai_t *s, int32_t key);                    /* a walk from that key -> s->walk */
void bonsai_water(bonsai_t *s, const bn_note_t *notes, uint32_t n, bn_water_t *r);
int bonsai_trim(bonsai_t *s, uint32_t id);                     /* 0 = cut; -1 the trunk, -2 no such branch */
void bonsai_day(bonsai_t *s, bn_day_t *r);
void bonsai_select_step(bonsai_t *s, int32_t dir);             /* depth-first order, round and round */
void bonsai_weather_step(bonsai_t *s, int32_t dir);
void bonsai_octave_step(bonsai_t *s, int32_t dir);

/* the pot */
void bonsai_stone_select(bonsai_t *s, int32_t dir);           /* one step past the last stone is the empty "+" place */
void bonsai_stone_select_at(bonsai_t *s, int32_t i);
int bonsai_stone_add(bonsai_t *s, int32_t deg, int32_t mat, int32_t bars);   /* 0 = added and selected; -1 the pot is full */
int bonsai_stone_step(bonsai_t *s, uint32_t field, int32_t dir);   /* the selected stone: 1 changed, 0 stays, -1 no stone */
int bonsai_stone_set(bonsai_t *s, int32_t deg, int32_t mat, int32_t bars);   /* (deg, mat < 0 or bars 0: leave it) as _step */
int bonsai_stone_remove(bonsai_t *s);                         /* the selected stone: 0 = gone; -1 no stone, -2 the last one */
void bonsai_soil(bonsai_t *s, uint32_t soil);                 /* a soil replaces the whole loop */
void bonsai_soil_step(bonsai_t *s, int32_t dir);
uint32_t bonsai_chord(const bn_stone_t *st, int8_t deg[4]);   /* the stone's chord as degrees; returns how many */
uint32_t bonsai_loop_bars(const bonsai_t *s);
uint32_t bonsai_stone_at(const bonsai_t *s, int32_t bar, uint32_t *offset);   /* the stone that sounds in this bar, how far into it */

/* what survives a power-off: the tree (pool, counts, dreams, the order of the forks), the water, the day, the
 * weather, the size, the octave, the root, the options, the loop; not the last walk nor the watered path */
uint32_t bonsai_pack(const bonsai_t *s, uint8_t buf[BN_SAVE_MAX]);            /* returns the length */
int bonsai_unpack(bonsai_t *s, const uint8_t *buf, uint32_t n);               /* 0 = *s is that tree; -1 not a valid
                                                                               * record: *s is a seedling (its rng kept) */

uint32_t bonsai_fork(const bonsai_t *s, uint32_t n, bn_opt_t opt[BN_MAX_KIDS + 1], uint32_t *sum);   /* the odds at n: p = w / sum */
uint32_t bonsai_dfs(const bonsai_t *s, uint8_t out[BN_MAX_NODES]);
int32_t bonsai_ends(const bonsai_t *s, uint32_t i);            /* the phrases that end at i */
int bonsai_consistent(const bonsai_t *s);                      /* the invariant and the pool's links hold */
uint32_t bonsai_alive(const bonsai_t *s);
int32_t bonsai_deg_to_semi(int32_t d);
int32_t bonsai_semi_to_deg(int32_t semi);
char *bonsai_deg_name(char *p, int32_t d);                     /* "1" "2" "b3" "4" "5" "6" "b7", ' above, , below */
char *bonsai_phrase_name(char *p, const bn_note_t *ph, uint32_t n);
uint32_t bonsai_pow_q8(uint32_t c, uint32_t kmode);            /* c^k * 256, c 0..1023 */
#endif
