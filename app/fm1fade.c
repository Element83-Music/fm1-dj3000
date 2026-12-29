/* SPDX-License-Identifier: MPL-2.0 */
/* fm1fade.h. A datagram: "FF", version, 'X', the fader's id, on, left, right, the two volumes (Q12), the five decks' ids */
#include "fm1fade.h"
#include <string.h>
#define FADE_EVERY_MS 100u
#define FADE_BURST_MS 8u
static const uint16_t FADE_SIN[FADE_MAX + 1] = {
    0, 214, 428, 641, 852, 1060, 1266, 1468, 1666, 1860, 2048, 2231, 2408, 2578, 2741, 2896,
    3044, 3183, 3314, 3435, 3547, 3650, 3742, 3824, 3896, 3956, 4006, 4046, 4074, 4090, 4096};

static void f32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v, b[1] = (uint8_t)(v >> 8), b[2] = (uint8_t)(v >> 16), b[3] = (uint8_t)(v >> 24); }
static uint32_t fg32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

uint32_t fade_gain(int pos, int right)
{
    pos = pos < 0 ? 0 : pos > FADE_MAX ? FADE_MAX : pos;
    return FADE_SIN[right ? pos : FADE_MAX - pos];
}
void fade_changed(fade_tx_t *f) { f->burst = 3; }
uint32_t fade_send(fade_tx_t *f, uint32_t now, uint8_t b[FADE_LEN])
{
    uint32_t l = fade_gain(f->pos, 0), r = fade_gain(f->pos, 1);
    int i;
    if (f->burst != 3 && now - f->t_tx < (f->burst ? FADE_BURST_MS : FADE_EVERY_MS))
        return 0;
    if (f->burst)
        f->burst--;
    f->t_tx = now;
    memset(b, 0, FADE_LEN);
    b[0] = 'F', b[1] = 'F', b[2] = 1, b[3] = 'X';
    f32(b + 4, f->id);
    b[8] = f->on, b[9] = f->left, b[10] = f->right;
    b[12] = (uint8_t)l, b[13] = (uint8_t)(l >> 8), b[14] = (uint8_t)r, b[15] = (uint8_t)(r >> 8);
    for (i = 0; i < FADE_DECKS; i++)
        f32(b + 16 + 4 * i, f->deck[i]);
    return FADE_LEN;
}

void fade_listen(fade_rx_t *r, uint32_t id)
{
    memset(r, 0, sizeof *r);
    r->id = id;
    r->gain = FADE_FULL;
}
int fade_heard(const fade_rx_t *r, uint32_t now) { return r->from && now - r->seen < FADE_GONE_MS; }
void fade_free(fade_rx_t *r) { fade_listen(r, r->id); }
int fade_recv(fade_rx_t *r, const uint8_t *b, uint32_t n, uint32_t now)
{
    uint32_t id, l, g;
    int i;
    if (n < FADE_LEN || b[0] != 'F' || b[1] != 'F')
        return 0;
    if (b[2] != 1 || b[3] != 'X')
        return 1;
    id = fg32(b + 4), l = b[12] | (uint32_t)b[13] << 8, g = b[14] | (uint32_t)b[15] << 8;
    if (!id || b[9] > FADE_DECKS || b[10] > FADE_DECKS || l > FADE_FULL || g > FADE_FULL)
        return 1;
    if (id != r->from && fade_heard(r, now))
        return 1;                        /* (a second fader: the first keeps the decks) */
    r->from = id;
    r->seen = now;
    r->no = 0;
    for (i = 0; i < FADE_DECKS; i++)
        if (fg32(b + 16 + 4 * i) == r->id)
            r->no = (uint8_t)(i + 1);
    r->on = b[8] == 1;
    if (r->on)                           /* (not in charge yet, or just started again: no deck jumps to full) */
        r->gain = (uint16_t)(r->no && r->no == b[9] ? l : r->no && r->no == b[10] ? g : 0u);
    return 1;
}
