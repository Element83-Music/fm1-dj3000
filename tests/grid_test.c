/* SPDX-License-Identifier: MPL-2.0 */
/* EDIT's grid (deck.c grid_set_one): a beat where it was asked, a bar's first, the gaps kept, nothing before 0. */
#include <stdio.h>
#include <stdlib.h>
#include "../app/djl.c"
#include "../app/deck.c"
static int bad, checks;
static void chk(const char *s, int ok) { checks++; if (!ok) printf("FAIL %s\n", s), bad = 1; }
static void one(const char *name, grid_t *g, double ms)
{
    uint32_t i, on = g->n, ot = grid_time(g, on - 1u), last;
    int32_t by = 0, k;
    char s[160];
    double len = 6000000.0 / g->bc_bpm[0];
    #define C(w, x) (sprintf(s, "%s at %.1f: %s", name, ms, w), chk(s, x))
    C("done", !grid_set_one(g, ms, &by));
    C("moved by half a beat at most", by <= 336 && by >= -336);
    C("the last beat moved as much", (int32_t)grid_time(g, g->n - 1u) - (int32_t)ot == by);
    C("carried back to the start", g->t0 <= len + 1);
    k = grid_index_at(g, ms + 1.5);
    if (k >= 0 && ms <= grid_time(g, g->n - 1u) + 2) {
        double e = ms - grid_time(g, (uint32_t)k);
        C("a beat there", e < 1.6 && e > -1.6);
        C("the first of its bar", grid_bar(g, (uint32_t)k) == 1);
    }
    for (i = 1, last = g->t0; i < g->n; i++) {
        uint32_t t = grid_time(g, i);
        if (t <= last || t - last > 1200u) { C("in order", 0); break; }
        last = t;
    }

}
int main(void)
{
    grid_t g;
    grid_build_t b;
    int32_t by;
    uint32_t i, t;
    double ms;
    for (ms = 0; ms < 3000; ms += 37.3)
        grid_constant(&g, 140, 280), one("140", &g, ms), grid_free(&g);
    grid_constant(&g, 140, 280), one("late", &g, 279900), grid_free(&g);
    /* the grid starts late (12.3 s) on its third beat, the tempo changes twice */
    for (ms = 1; ms < 60000; ms += 811.7) {
        grid_begin(&b, &g, 8);
        for (i = 0, t = 12300; i < 300; i++)
            grid_add(&b, (int)((i + 2) % 4) + 1, i < 100 ? 17400 : i < 200 ? 12000 : 9000, t), t += i < 99 ? 345 : i < 199 ? 500 : 667;
        chk("built", !grid_end(&b));
        one("tempo changes", &g, ms);
        i = (uint32_t)grid_index_at(&g, 12300 + 99 * 345 + 50 * 500);
        chk("the tempo stays with its beats", grid_bpm(&g, i) == 120 && grid_bpm(&g, 0) == 174);
        /* pressed again at the same place: nothing moves */
        t = g.n;
        chk("again: the same", !grid_set_one(&g, ms, &by) && by >= -1 && by <= 1 && g.n >= t - 1u && g.n <= t + 1u);
        grid_free(&g);
    }
    memset(&g, 0, sizeof g);
    chk("no grid: refused", grid_set_one(&g, 100, &by) == -1);
    grid_constant(&g, 128, 5400), one("a mix of an hour and a half", &g, 1234567), grid_free(&g);
    printf(bad ? "FAILED\n" : "all %d checks passed\n", checks);
    return bad;
}
