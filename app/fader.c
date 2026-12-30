/* SPDX-License-Identifier: MPL-2.0 */
/* The fader mode (app.c includes this): FM1-JamFader, a crossfader for up to five decks of the jam. It has the jam, the
 * screen's state and the drawing of app.c; the deck never runs beside it.
 *
 *   The 16 white keys: the crossfader, all left (the lowest F) to all right (the top G). A key: straight there. The two
 *     middle ones (F and G) together: the exact middle.
 *   OCT-: the next deck on the left. OCT+: the next deck on the right. (The black keys do nothing.)
 *   GLO: the network, HOST or JOIN (PRESETS turns it, SAVE restarts with it).
 *
 * Until the first white key every deck is as loud as its own MASTER. From then on only the two decks chosen sound. */
enum { PG_FADER = 10, PG_FSET };
#ifdef PLAT_HOST
static int fd_sim_up;
#endif

static const uint8_t WK[16] = PLAT_WHITE_KEYS;
#define MID_L 7                          /* the two middle white keys */
#define MID_R 8
#define MID_MS 120u                      /* both let go within this: the middle was meant, not a slide over it */

/* ---------------------------------------------------------------- settings --- */
#define FSET_VER 0xFAu                   /* (as FM1-JamFader has it, in the same place: its setting carries over) */
typedef struct { uint8_t ver, jam, r1, r2; } fset_t;
static fset_t fset = {FSET_VER, JM_HOST, 0, 0};
static void fd_set_load(void)
{
    fset_t s;
    if (plat_store_load(OBJ_FADE, &s, sizeof s) == (int)sizeof s && s.ver == FSET_VER && (s.jam == JM_HOST || s.jam == JM_JOIN))
        fset = s;
}

/* -------------------------------------------------------------------- the jam --- */
static fade_tx_t ftx;
typedef struct { uint8_t here, playing; char title[JAM_INFO + 1]; } fslot_t;
static fslot_t fslot[FADE_DECKS + 1];      /* deck 1..5 (ftx.deck[no - 1] its id) */
static int fd_net_out(uint8_t *b)        /* the volumes first */
{
    return fade_send(&ftx, plat_ms(), b) != 0 || jam_step(&jam, jam_us(), b) != 0;
}

static void fd_jam_begin(void)
{
    static const char HX[] = "0123456789ABCDEF";
    char name[16] = "FM1-JAM-";
    uint32_t id = jam_id() | 0xF0000000u;   /* (a high one: with the leader gone, the lowest id carries the beat, a deck) */
    int i;
    jam_init(&jam, id, JAM_OTHER, "FADER", jam_us());
    ftx.id = id;
    for (i = 0; i < 4; i++)
        name[8 + i] = HX[id >> (12 - 4 * i) & 15u];
    plat_wifi_manual(1);
    plat_wifi_host(fset.jam == JM_HOST ? name : "");
    plat_wifi_on(1);
}
static int fd_linked(void) { return plat_wifi_state() == WIFI_CONNECTED; }

/* ------------------------------------------------------------------- the screen's --- */
static struct { uint32_t mid_ms; int8_t jam_pick; } fui;   /* jam_pick: HOST / JOIN turned, not yet applied (0 none) */
static void fd_say_deck(int no, const char *what)
{
    char t[16];
    put_int(sput(t, "DECK "), no);
    app_say(t, what);
}

/* --------------------------------------------------------------------- the fader --- */
static int fd_here(int no) { return no && fslot[no].here; }
static uint32_t fd_gain_of(int no) { return !no ? 0 : no == ftx.left ? fade_gain(ftx.pos, 0) : no == ftx.right ? fade_gain(ftx.pos, 1) : 0; }

static void fd_fade_to(int pos)             /* straight there */
{
    if (pos > 0 && !fd_here(ftx.right)) {
        app_say("RIGHT", ftx.right ? "THAT DECK IS GONE" : "NO DECK YET");
        return;
    }
    if (pos < FADE_MAX && !fd_here(ftx.left)) {
        app_say("LEFT", ftx.left ? "THAT DECK IS GONE" : "NO DECK YET");
        return;
    }
    if (ftx.on && ftx.pos == pos)
        return;
    ftx.pos = (uint8_t)pos;
    ftx.on = 1;
    fade_changed(&ftx);
    ui.redraw = 1;
}
static int side_live(int right)          /* playing and heard: not to be changed, so no button cuts the music */
{
    int no = right ? ftx.right : ftx.left;
    return ftx.on && fd_here(no) && fslot[no].playing && fd_gain_of(no);
}
static int side_next(int right)          /* the next deck here that is on neither side, 0 none */
{
    int k, no = right ? ftx.right : ftx.left;
    for (k = 0; k < FADE_DECKS; k++) {
        no = no % FADE_DECKS + 1;
        if (fd_here(no) && no != ftx.left && no != ftx.right)
            return no;
    }
    return 0;
}
static void side_change(int right)
{
    int no = side_next(right);
    if (side_live(right))
        app_say(right ? "RIGHT IS LIVE" : "LEFT IS LIVE", "FADE AWAY FIRST");
    else if (!no)
        app_say(right ? "RIGHT" : "LEFT", "NO OTHER DECK");
    else {
        *(right ? &ftx.right : &ftx.left) = (uint8_t)no;
        fade_changed(&ftx);
        fd_say_deck(no, right ? "ON THE RIGHT" : "ON THE LEFT");
    }
}
static void fd_white_keys(uint32_t keys, uint32_t kd, uint32_t ku)
{
    uint32_t l = 1u << WK[MID_L], r = 1u << WK[MID_R], i;
    for (i = 0; i < 16u; i++)
        if (kd >> WK[i] & 1u)
            fd_fade_to((int)i * 2);
    if ((kd & (l | r)) && (keys & (l | r)) == (l | r))
        fd_fade_to(FADE_MAX / 2);
    if ((ku & (l | r)) && (keys & (l | r)) && ftx.on && ftx.pos == FADE_MAX / 2)
        fui.mid_ms = plat_ms() | 1u;      /* one of the middle two let go */
    if (!(keys & (l | r)) || (kd && !(kd & (l | r))))
        fui.mid_ms = 0;
    if (fui.mid_ms && plat_ms() - fui.mid_ms > MID_MS) {   /* the other still held: a slide, on to that key */
        fui.mid_ms = 0;
        fd_fade_to(keys & l ? 2 * MID_L : 2 * MID_R);
    }
}

static void fd_decks_frame(void)            /* who is here: a number each, kept while the fader is on */
{
    int i, k, no;
    for (no = 1; no <= FADE_DECKS; no++) {
        fslot_t was = fslot[no];
        fslot[no].here = fslot[no].playing = 0;
        for (i = 0; i < JAM_PEERS && ftx.deck[no - 1]; i++)
            if (jam.peer[i].used && jam.peer[i].id == ftx.deck[no - 1]) {
                fslot[no].here = 1, fslot[no].playing = jam.peer[i].playing;
                memcpy(fslot[no].title, jam.peer[i].info, sizeof fslot[no].title);
            }
        if (was.here && !fslot[no].here)
            fd_say_deck(no, "LEFT THE JAM");
        else if (!was.here && fslot[no].here)
            fd_say_deck(no, "IS HERE");
        if (memcmp(&was, &fslot[no], sizeof was))
            ui.redraw = 1;
    }
    for (i = 0; i < JAM_PEERS; i++) {
        const jam_peer_t *p = &jam.peer[i];
        if (!p->used || p->kind == JAM_OTHER)   /* (decks, drum machines, synths; not another fader) */
            continue;
        for (k = 0, no = 0; k < FADE_DECKS; k++)
            if (ftx.deck[k] == p->id)
                no = k + 1;
        for (k = 0; k < FADE_DECKS && !no; k++)
            if (!ftx.deck[k])
                no = k + 1;
        for (k = 0; k < FADE_DECKS && !no; k++)   /* all taken: one that went away, not on the fader */
            if (!fslot[k + 1].here && k + 1 != ftx.left && k + 1 != ftx.right)
                no = k + 1;
        if (!no || ftx.deck[no - 1] == p->id)
            continue;
        ftx.deck[no - 1] = p->id;
        if (!ftx.left)                  /* the first two: a side each */
            ftx.left = (uint8_t)no;
        else if (!ftx.right && ftx.left != no)
            ftx.right = (uint8_t)no;
        fade_changed(&ftx);
    }
}

static void fd_jam_frame(void)
{
    static uint32_t look;
    int st = plat_wifi_state();
    if (fd_linked())
        jam_net_start();
    else if (fset.jam == JM_JOIN && (st == WIFI_ON || st == WIFI_FAILED) && (int32_t)(plat_ms() - look) >= 0) {
        char s[33];
        int i, sec, got = 0;
        look = plat_ms() + 6000u;
        for (i = 0; i < 12 && !got && plat_wifi_found(i, s, 0, &sec); i++)
            if (!memcmp(s, "FM1-JAM-", 8) && !sec)
                got = plat_wifi_join(s, "") == 0;
        if (!got)
            plat_wifi_scan();
    }
#ifdef PLAT_HOST
    if (!fd_sim_up)
#else
    if (!fd_linked())
#endif
    {                                    /* no network: nothing sent, those gone forgotten */
        uint8_t b[JAM_LEN];
        while (jam_step(&jam, jam_us(), b))
            ;
    }
    if (jam.leader == jam.id)            /* the fader plays nothing: it never leads. The next deck to play does */
        jam_init(&jam, jam.id, JAM_OTHER, "FADER", jam_us());
    fd_decks_frame();
}

/* ------------------------------------------------------------------ the controls --- */
static void fd_page(int p) { ui.page = p, fui.jam_pick = 0, ui.full = ui.redraw = 1; }
static void fd_input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn, keys = plat_keys(), kd = keys & ~ui.keys, ku = ui.keys & ~keys, i;
    int32_t e = 0;
    for (i = 0; i < NE; i++) {
        int32_t t = plat_enc((int)i);
        if (i == EN_PRESET || i == EN_ALGO)
            e += t;
    }
    ui.btn = btn;
    ui.keys = keys;
    fd_white_keys(keys, kd, ku);
    if (down >> B_OCTDN & 1u)
        side_change(0);
    if (down >> B_OCTUP & 1u)
        side_change(1);
    if (down >> B_GLO & 1u)
        fd_page(ui.page == PG_FSET ? PG_FADER : PG_FSET);
    if (down >> B_HOME & 1u)
        fd_page(PG_FADER);
    if (ui.page == PG_FSET) {
        if (e) {
            fui.jam_pick = e > 0 ? JM_JOIN : JM_HOST;
            if (fui.jam_pick == (int8_t)fset.jam)
                fui.jam_pick = 0;
            ui.redraw = 1;
        }
        if (down >> B_SAVE & 1u && fui.jam_pick) {
            fset.jam = (uint8_t)fui.jam_pick;
            fui.jam_pick = 0;
            plat_store_save(OBJ_FADE, &fset, sizeof fset);
            app_say("JAM", "RESTARTING");
            mode_restart();
        }
    }
}

static void fd_lights(void)
{
    uint32_t k = 0, dim = 0, h, i, b = 1u << (ui.page == PG_FSET ? B_GLO : B_HOME);
    for (i = 0; i < 16u; i++)
        dim |= 1u << WK[i];
    if (ftx.on)
        k |= ftx.pos == FADE_MAX / 2 ? 1u << WK[MID_L] | 1u << WK[MID_R] : 1u << WK[ftx.pos / 2u];
    if (side_next(0) && !side_live(0))   /* lit: there is another deck to change to */
        b |= 1u << B_OCTDN;
    if (side_next(1) && !side_live(1))
        b |= 1u << B_OCTUP;
    dim &= ~k;
    h = (((2166136261u ^ k) * 16777619u) ^ dim) * 16777619u ^ b;
    if (h != ui.light_h) {
        ui.light_h = h;
        plat_lights(b, k, ((1u << NB) - 1u) & ~b, dim, 1);
    }
}

/* -------------------------------------------------------------------- the drawing --- */
static void fd_fit(char *t, const felucca_font_t *f, int32_t w)   /* cut to w pixels */
{
    uint32_t n = (uint32_t)strlen(t);
    while (n && text_w(f, t) > w)
        t[--n] = 0;
}
static void fd_centre(int32_t x, int32_t w, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text(x + (w - text_w(f, s)) / 2, y, f, s, c);
}
static void fd_draw_header(void)
{
    char t[24];
    int i, n = 0, bt = (int)(jam_beat(&jam, jam_us()) >> 16 & 3u);
    cv_begin(240, 22, C_BLACK);
    if (plat_ms() < ui.msg_until) {
        int32_t x = cv_text(6, 3, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 7, 4, &FONT_XS, ui.msg[1], C_HI);
    } else {
        int32_t x = cv_text(6, 3, &FONT_B, "FM1-JamFader", C_ORANGE);
        for (i = 1; i <= FADE_DECKS; i++)
            n += fd_here(i);
        if (jam_running(&jam)) {
            put_int(t, (int32_t)((jam.line.mbpm + 500u) / 1000u));
            cv_text(x + 8, 4, &FONT_XS, t, C_HI);
            for (i = 0; i < 4; i++)
                cv_rect(142 + i * 24, 7, 20, 8, i == bt ? (i ? C_HI : C_RED) : C_LINE);
        } else {
            sput(put_int(t, n), n == 1 ? " DECK" : " DECKS");
            cv_text(x + 8, 4, &FONT_XS, fd_linked() ? t : fset.jam == JM_HOST ? "STARTING" : "LOOKING", C_GRAY);
        }
    }
    cv_rect(0, 21, 240, 1, C_LINE);
    cv_blit(0, 0);
}
static void fd_side(int right, int part)    /* part 0: the deck's number and volume; 1: its track */
{
    int no = right ? ftx.right : ftx.left;
    int32_t x = right ? 122 : 4;
    uint32_t g = !ftx.on ? FADE_FULL : fd_gain_of(no);
    uint16_t c = right ? C_ORANGE : C_BLUE;
    char t[32];
    if (!fd_here(no)) {
        if (!part)
            fd_centre(x, 114, 14, &FONT_B, no ? "GONE" : "NO DECK", C_GRAY);
        return;
    }
    if (!part) {
        put_int(sput(t, "DECK "), no);
        fd_centre(x, 114, 0, &FONT_M, t, g ? c : C_GRAY);
        sput(put_int(t, (int32_t)((g * 100u + FADE_FULL / 2u) / FADE_FULL)), "%");
        fd_centre(x, 114, 28, &FONT_B, ftx.on ? t : "OWN VOLUME", g ? C_WHITE : C_GRAY);
    } else {
        sput(t, fslot[no].title[0] ? fslot[no].title : "NO TRACK");
        fd_fit(t, &FONT_XS, 108);
        fd_centre(x, 114, 2, &FONT_XS, t, C_HI);
        fd_centre(x, 114, 20, &FONT_XS, fslot[no].playing ? "PLAYING" : "PAUSED", fslot[no].playing ? C_GREEN : C_GRAY);
    }
}
static void fd_draw_fader(void)
{
    int i;
    char t[8];
    cv_begin(240, 48, C_BLACK);
    fd_side(0, 0), fd_side(1, 0);
    cv_blit(0, 30);
    cv_begin(240, 40, C_BLACK);
    fd_side(0, 1), fd_side(1, 1);
    cv_rect(120, 0, 1, 40, C_LINE);
    cv_blit(0, 80);
    cv_begin(240, 48, C_BLACK);          /* the keys: the fader */
    for (i = 0; i < 16; i++) {
        int at = ftx.on && (ftx.pos == 2 * i || (ftx.pos == FADE_MAX / 2 && (i == MID_L || i == MID_R)));
        cv_rect(8 + i * 14, at ? 4 : 14, 12, at ? 40 : 20, at ? C_WHITE : i < 8 ? C_BLUE : C_ORANGE);
        if (!at)
            cv_rect(9 + i * 14, 15, 10, 18, C_LINE);
    }
    cv_blit(0, 126);
    cv_begin(240, 24, C_BLACK);          /* the decks: 1 to 5 */
    for (i = 1; i <= FADE_DECKS; i++) {
        int32_t x = 8 + (i - 1) * 46;
        int l = ftx.left == i, r = ftx.right == i;
        cv_rect(x, 2, 40, 18, !fd_here(i) ? C_LINE : l ? C_BLUE : r ? C_ORANGE : C_DIM);
        put_int(t, i);
        fd_centre(x, 40, 4, &FONT_XS, t, !fd_here(i) ? C_DIM : l || r ? C_BLACK : C_WHITE);
    }
    cv_blit(0, 182);
    cv_begin(240, 18, C_BLACK);
    fd_centre(0, 240, 2, &FONT_XS, !fd_here(ftx.left) ? "ON EACH DECK: GLO, JAM, JOIN" : !fd_here(ftx.right) ? "WAITING FOR A SECOND DECK"
                                : !ftx.on ? "WHITE KEY: TAKE THE VOLUMES" : "OCT- LEFT DECK     OCT+ RIGHT DECK", C_GRAY);
    cv_blit(0, 214);
}
static void fd_draw_set(void)
{
    int j = fui.jam_pick ? fui.jam_pick : fset.jam;
    cv_begin(240, 48, C_BLACK);
    cv_rect(0, 4, 240, 24, C_LINE);
    cv_text(10, 8, &FONT_XS, "JAM", C_WHITE);
    cv_text(90, 8, &FONT_XS, j == JM_HOST ? (fui.jam_pick ? "HOST: PRESS SAVE" : "HOST") : fui.jam_pick ? "JOIN: PRESS SAVE" : "JOIN", C_HI);
    cv_blit(0, 30);
    cv_begin(240, 48, C_BLACK);
    cv_text(10, 0, &FONT_XS, "HOST: THE FADER MAKES THE WIFI", C_GRAY);
    cv_text(10, 16, &FONT_XS, "JOIN: A DECK IS THE HOST", C_GRAY);
    cv_text(10, 32, &FONT_XS, "PRESETS TURNS IT", C_DIM);
    cv_blit(0, 90);
    cv_begin(240, 18, C_BLACK);
    fd_centre(0, 240, 2, &FONT_XS, "GLO: BACK", C_GRAY);
    cv_blit(0, 214);
}

/* ------------------------------------------------------------------------ the rest --- */
static void fd_ui_init(void)
{
    fd_set_load();
    fd_jam_begin();
    fd_page(PG_FADER);
}
static void fd_frame(void)
{
    static uint32_t last_draw, last_beat;
    uint32_t now = plat_ms(), bt;
    midi_drop();
    fd_input();
    fd_jam_frame();
    fd_lights();
    if (ui.msg_until && now >= ui.msg_until)
        ui.msg_until = 0, ui.redraw = 1;
    bt = jam_beat(&jam, jam_us()) >> 16;
    if (jam_running(&jam) && bt != last_beat && !ui.redraw && !ui.full && now >= ui.msg_until) {
        last_beat = bt;
        fd_draw_header();
    }
    if (now - last_draw >= 1000u)
        ui.redraw = 1;
    if (ui.redraw && (ui.full || now - last_draw >= 33u)) {
        ui.redraw = 0;
        last_draw = now;
        if (ui.full)
            lcd_fill(0, 22, 240, 218, C_BLACK);
        fd_draw_header();
        if (ui.page == PG_FSET)
            fd_draw_set();
        else
            fd_draw_fader();
        ui.full = 0;
    }
}
