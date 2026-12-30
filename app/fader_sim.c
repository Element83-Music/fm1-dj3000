/* SPDX-License-Identifier: MPL-2.0 */
/* The simulator's decks for the fader mode: up to six, each with the real fm1jam.c and fm1fade.c, over a network that delays 2 to 10 ms
 * and loses what "loss PERCENT" says.   deck N on|drums|other|off|play|pause|lead     expect vN: deck N's volume, 0..4096 */
#include <stdio.h>
#include <stdlib.h>
#define ND 7
static struct { jam_t j; fade_rx_t f; int on, loud; } sd[ND];
static struct { uint32_t due; int to; uint8_t b[JAM_LEN]; } sq[512];
static int snq, loss;
static uint32_t sd_us(int i) { return plat_ms() * 1000u + 7654321u * (uint32_t)i; }
static void sq_put(int to, const uint8_t *b)
{
    if (snq < 512 && rand() % 100 >= loss)
        sq[snq].due = plat_ms() + 2u + (uint32_t)rand() % 9u, sq[snq].to = to, memcpy(sq[snq++].b, b, JAM_LEN);
}
static void sq_all(int from, const uint8_t *b)
{
    int i;
    for (i = 0; i < ND; i++)
        if (i != from && (!i || sd[i].on))
            sq_put(i, b);
}
static void fd_host_ms(void)
{
    uint8_t b[JAM_LEN];
    int i;
    if (!fd_sim_up)
        return;
    for (i = 0; i < snq;)
        if ((int32_t)(plat_ms() - sq[i].due) >= 0) {
            int to = sq[i].to;
            if (!to)
                jam_net_in(sq[i].b, JAM_LEN);
            else if (sd[to].on && !fade_recv(&sd[to].f, sq[i].b, JAM_LEN, plat_ms()))
                jam_recv(&sd[to].j, sq[i].b, JAM_LEN, sd_us(to));
            sq[i] = sq[--snq];
        } else
            i++;
    while (jam_net_out(b))
        sq_all(0, b);
    for (i = 1; i < ND; i++) {
        while (sd[i].on && jam_step(&sd[i].j, sd_us(i), b))
            sq_all(i, b);
        if (sd[i].on && sd[i].f.gain > (uint32_t)sd[i].loud)
            sd[i].loud = sd[i].f.gain;
    }
}
static int fd_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    int i = atoi(a);
    (void)c, (void)d;
    if (!strcmp(cmd, "loss"))
        return loss = i, 1;
    if (!strcmp(cmd, "quiet")) {         /* the loudest each deck has been: from here */
        for (i = 0; i < ND; i++)
            sd[i].loud = 0;
        return 1;
    }
    if (strcmp(cmd, "deck") || i < 1 || i >= ND)
        return 0;
    fd_sim_up = 1;
    if (!strcmp(b, "on") || !strcmp(b, "drums") || !strcmp(b, "other")) {
        static const char *const T[] = {"", "Goblin", "Gimme That", "Mad Ting (Long Extended Mix)", "Four", "Five", "Six"};
        jam_init(&sd[i].j, (uint32_t)i * 1000u, b[1] == 'n' ? JAM_DECK : b[0] == 'd' ? JAM_DRUMS : JAM_OTHER, "DECK", sd_us(i));
        fade_listen(&sd[i].f, (uint32_t)i * 1000u);
        jam_say(&sd[i].j, 0, T[i]);
        sd[i].on = 1;
    } else if (!strcmp(b, "off"))
        sd[i].on = 0;
    else if (!strcmp(b, "lead"))
        jam_take_lead(&sd[i].j), jam_lead_timeline(&sd[i].j, sd_us(i), 0, 140000u);
    else
        sd[i].j.playing = !strcmp(b, "play");
    return 1;
}
static int fd_expect(const char *what, int *got)
{
    int i = atoi(what + 1);
    if (!strcmp(what, "pos")) *got = ftx.pos;
    else if (!strcmp(what, "on")) *got = ftx.on;
    else if (!strcmp(what, "left")) *got = ftx.left;
    else if (!strcmp(what, "right")) *got = ftx.right;
    else if (!strcmp(what, "page")) *got = ui.page == PG_FSET;
    else if (!strcmp(what, "jam")) *got = jam.state;
    else if (!strcmp(what, "peers")) *got = jam.npeers;
    else if (!strcmp(what, "leads")) *got = jam.leader == jam.id;
    else if (what[0] == 'v' && i > 0 && i < ND) *got = sd[i].f.gain;        /* its volume */
    else if (what[0] == 'n' && i > 0 && i < ND) *got = sd[i].f.no;          /* its number */
    else if (what[0] == 'm' && i > 0 && i < ND) *got = sd[i].loud;          /* the loudest since "quiet" */
    else if (what[0] == 'h' && i > 0 && i < ND) *got = fade_heard(&sd[i].f, plat_ms());
    else if (what[0] == 'j' && i > 0 && i < ND) *got = sd[i].j.leader == sd[i].j.id;
    else return 0;
    return 1;
}
