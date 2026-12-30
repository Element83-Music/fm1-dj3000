/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Francisco Outon (DJ-FM 1500, which this is made from), and the one-deck version's changes */
/* FM1-DJ3000 (app.h): one CDJ-style deck on the FM-1, from a rekordbox USB stick or the computer. Part of the unity build
 * (device/unity.c, host/plat_host.c).
 *
 * The keys, from the lowest F:
 *   F CUE   G PLAY / PAUSE   A / B nudge slower / faster while held (4 %; paused: a fine search)
 *   C a beat loop of 4 (again: out)   D / E beat jump back / forward
 *   F# LOOP IN   G# LOOP OUT   A# RELOOP / EXIT   C# / D# the loop halved / doubled (no loop: the beat jump's size)
 *   the upper white keys F G A B C D E F: hot cues A .. H (empty: set here; REC held: cleared)
 *   the upper black keys F# G# A# C# D# F#: slip rolls of 1/16 1/8 1/4 1/2 1 2 beats, while held
 *   the top G: QUANTIZE
 * The knobs: SELECT the tempo, +-10 %; ALGO the loop's size; PRESET the jog (playing: a bend; paused: a search);
 *   K1 the waveform's zoom; K2 the beat jump's size; K3 through the track (paused)
 * The buttons: ENV key lock   LFO slip   SEQ the tempo back to 0   REC a memory cue here (on one: taken away)
 *   OCT- / OCT+ the memory cue before / after   PLAY play / pause   SEL SYNC: the jam's tempo and beat, again: let go, the tempo kept   FX held: the lead
 *   HOME deck / BROWSE (SELECT the row, SAVE opens or loads, OCT- back, SEL the order)   GLO settings, diagnostics */
#include <string.h>
#include <stdlib.h>
#ifdef PLAT_HOST
/* ---------------------------------------------------------------- the heap --- */
/* malloc for the main loop (the WiFi build had the radio's; this one has none): first fit over one block of the pool,
 * free neighbours joined. Never called from the audio interrupt */
#ifdef PLAT_HOST                          /* (the simulator: the same heap, the same limit) */
#define malloc hp_malloc
#define free hp_free
#define calloc hp_calloc
#define HEAP_FN static
#else
#define HEAP_FN
#endif
#define HEAP_KB 256u
#define HEAP_BYTES (HEAP_KB * 1024u)
static uint32_t heap_mem[HEAP_BYTES / 4u] PLAT_POOL __attribute__((aligned(8)));
typedef struct { uint32_t size, used; } hblk_t;   /* size: with this header; the next block right after */
static uint8_t heap_on;
#define HB(o) ((hblk_t *)((uint8_t *)heap_mem + (o)))
HEAP_FN void *malloc(size_t n)
{
    uint32_t o, need;
    if (!heap_on)
        HB(0)->size = HEAP_BYTES, HB(0)->used = 0, heap_on = 1;
    if (!n || n > HEAP_BYTES)
        return 0;
    need = (((uint32_t)n + 7u) & ~7u) + (uint32_t)sizeof(hblk_t);
    for (o = 0; o < HEAP_BYTES; o += HB(o)->size) {
        hblk_t *b = HB(o);
        if (b->used)
            continue;
        while (o + b->size < HEAP_BYTES && !HB(o + b->size)->used)
            b->size += HB(o + b->size)->size;
        if (b->size < need)
            continue;
        if (b->size - need >= 32u) {
            HB(o + need)->size = b->size - need;
            HB(o + need)->used = 0;
            b->size = need;
        }
        b->used = 1;
        return b + 1;
    }
    return 0;
}
HEAP_FN void free(void *p)
{
    if (p)
        ((hblk_t *)p - 1)->used = 0;
}
HEAP_FN void *calloc(size_t a, size_t b)
{
    void *p = malloc(a * b);
    if (p)
        memset(p, 0, a * b);
    return p;
}

#endif
#include "djl.c"
#include "deck.c"
#include "fat.c"
#define PDB_MAX_TRACKS 10000u            /* 80 KB of index at most */
#include "pdb.c"
#include "anlz.c"
#ifndef PLAT_HOST
#include "usbmsc.c"
#endif
static void midi_drop(void);
#ifdef PLAT_HOST
#include <stdio.h>
static FILE *mac_img, *mac_file[16];     /* (the simulator's computer: app_host_ms) */
static char mac_dir[256];
static int mac_nf;
static int mac_send(const uint8_t *f, uint32_t n);
#define plat_sysex_send mac_send
#endif
#include "pcdrive.c"                      /* the computer as the drive (tools/fm1_drive.py) */

enum { PG_DECK, PG_BROWSE, PG_SET, PG_DIAG };
#define NDECK 1
static const uint8_t JUMPS[] = {1, 2, 4, 8, 16, 32, 64};
#define K_CUE 0
#define K_LOOP_IN 1
#define K_PLAY 2
#define K_LOOP_OUT 3
#define K_NUDGE_DN 4
#define K_RELOOP 5
#define K_NUDGE_UP 6
#define K_BEAT_LOOP 7
#define K_LOOP_HALF 8
#define K_JUMP_BACK 9
#define K_LOOP_DOUBLE 10
#define K_JUMP_FWD 11
#define K_QUANT 26
#define LOOP_KEYS (1u << K_LOOP_IN | 1u << K_LOOP_OUT | 1u << K_RELOOP | 1u << K_LOOP_HALF | 1u << K_LOOP_DOUBLE | \
                   1u << K_BEAT_LOOP)
static const uint8_t HOTKEY[8] = {12, 14, 16, 18, 19, 21, 23, 24};   /* the upper white keys */
#define NROLL 6
static const struct { uint8_t key, len16; } ROLL[NROLL] = {{13, 1}, {15, 2}, {17, 4}, {20, 8}, {22, 16}, {25, 32}};
static const uint16_t SPAN[3] = {300, 600, 1200};   /* the waveform's zoom: 2, 4, 8 s across */

static void scpy(char *d, const char *s, uint32_t size)   /* (strncpy, always ended) */
{
    uint32_t i;
    for (i = 0; i + 1u < size && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

/* ---------------------------------------------------------------- settings --- */
#define SET_VER 0xD1u
typedef struct {
    uint8_t ver, drives, jump, quant, keylock, zoom, remain, jam;   /* drives: 1 the USB stick, 0 the computer */
} set_t;
static set_t set = {SET_VER, 1, 2, 1, 0, 1, 1, 0};
static void set_save(void) { plat_store_save(OBJ_SET, &set, sizeof set); }
static void set_load(void)
{
    set_t s;
    if (plat_store_load(OBJ_SET, &s, sizeof s) == (int)sizeof s && s.ver == SET_VER) {
        s.drives = s.drives != 0;
        s.jump = (uint8_t)clamp(s.jump, 0, (int32_t)sizeof JUMPS - 1);
        s.zoom = (uint8_t)clamp(s.zoom, 0, 2);
        s.jam = s.jam <= 2 ? s.jam : 0;
        s.quant = s.quant != 0, s.keylock = s.keylock != 0, s.remain = s.remain != 0;
        set = s;
    }
}

/* -------------------------------------------------------------------- the mode --- */
/* chosen at each start (menu_frame): the deck, or the fader (fader.c). Nothing of either is set up before, so the memory
 * is all the chosen one's. A restart of our own (JAM, MUSIC FROM) goes back into the same mode with no menu */
enum { MODE_NONE, MODE_DECK, MODE_FADER };
#define MODE_VER 0x4Du
typedef struct { uint8_t ver, mode, again, r; } mode_set_t;   /* again: straight into it, once */
static mode_set_t mset = {MODE_VER, MODE_DECK, 0, 0};
static volatile uint8_t mode;            /* running (the render looks) */
static void mode_restart(void)
{
    mset.mode = mode, mset.again = 1;
    plat_store_save(OBJ_MODE, &mset, sizeof mset);
    plat_restart();
}

/* ------------------------------------------------------------------- the deck --- */
static struct { deck_t deck[NDECK]; } dk;
#define D (&dk.deck[0])
static uint32_t heap_largest(void);
static double now_s(void) { return (double)plat_ms() / 1000; }
static uint8_t *wave[NDECK];             /* the whole track's waveform (PWAV) */
static uint16_t wave_n[NDECK];
static int kept_cr(const void *p);       /* (in the cache RAM: never freed) */
enum { DB_PWV3, DB_PWV5, DB_PSSI, DB_EXT_N };
static struct {
    fat_file_t f;
    uint32_t id, off[DB_EXT_N], len[DB_EXT_N];
} ext[NDECK];                            /* the track's .EXT: where its sections are */

/* ------------------------------------------------------------- the controls --- */
static struct {
    int page;
    uint32_t btn, keys;
    char msg[2][28];
    uint32_t msg_until, light_h, save_ms, fs_t0, fs_at, jog_ms, points, fx_t0;
    uint8_t redraw, full;
    uint8_t slip;                        /* SLIP on */
    uint8_t slip_hot, slip_pause;        /* a pad held in slip (index + 1); paused in slip */
    uint8_t rollkey, rec_used;           /* the roll's key held (index + 1); REC held and used meanwhile */
    uint8_t grid_set;                    /* the grid set by hand (EDIT lit) */
    int set_row;
} ui;
static void set_later(void)              /* the settings kept 3 s after the last change, and only while paused */
{
    ui.save_ms = (plat_ms() + 3000u) | 1u;
    ui.redraw = 1;
}
/* the decks' scrolling waveform: the .EXT's color detail (PWV5: 150 entries a second, 2 bytes each: red, green, blue
 * 3 bits each, the height 5) around the playhead, SC_NB blocks of SC_BLK entries kept a deck (heap), read from the
 * drive a block at a time by the main loop (sc_serve). Without PWV5, the monochrome detail (PWV3, a byte each: height
 * and whiteness) made into the same form. */
#define SC_BLK 256u
#define SC_NB 8
typedef struct {
    uint8_t *buf;
    int32_t tag[SC_NB];                  /* the block each slot holds, -1 none */
    uint32_t id;                         /* the track it is for (0: none) */
    uint32_t off, n;                     /* the entries' place in the .EXT, their number */
    uint8_t bytes;                       /* an entry's in the file: 2 PWV5, 1 PWV3 */
    uint32_t miss_ms;                    /* a block on screen missing since */
} scroll_t;
static scroll_t sc[NDECK];
static uint8_t sc_dirty;                 /* a block came in: the waveforms drawn again */

static int32_t sc_at(const scroll_t *s, int32_t e)   /* entry e (PWV5's form), -1 not here */
{
    uint32_t b, slot;
    const uint8_t *p;
    if (e < 0 || (uint32_t)e >= s->n || !s->buf)
        return -1;
    b = (uint32_t)e / SC_BLK, slot = b % SC_NB;
    if (s->tag[slot] != (int32_t)b)
        return -1;
    p = s->buf + 2u * (slot * SC_BLK + (uint32_t)e % SC_BLK);
    return p[0] << 8 | p[1];
}

/* ----------------------------------------------------------------- the drive --- */
enum { LIB_NONE, LIB_STARTING, LIB_READY, LIB_FAILED };
#define VIS 9
static struct {
    int state;
    fat_t fs;
    fat_file_t pdbf;
    pdb_t db;
    int tracks;                          /* 1: tracks on the screen; 0: a folder */
    int src;                             /* 0 all tracks, else playlist db.pl[src - 1] */
    uint32_t parent;                     /* the folder shown (0: the top) */
    uint32_t *ids, nids;                 /* a playlist's tracks */
    int sort;                            /* 0 the list's order, PDB_BY_ARTIST, PDB_BY_BPM (SEL on BROWSE) */
    uint16_t *ord;                       /* sorted: the list's positions in that order (malloc) */
    int32_t pick;
    char why[24];
    struct {
        uint32_t i, id, bpm100, dur;
        char title[40], artist[32], key[8];
    } vis[VIS];                          /* the rows on the screen, read once */
    uint8_t vis_ok[VIS];
    uint32_t gen;                        /* a new number each time the list changes */
} lib;

#ifdef PLAT_HOST
#include <stdio.h>
static FILE *disk;                       /* the script's "usbdisk FILE": a drive image */
static int disk_on, usb_host_on;
static int blk_raw(void *ctx, uint32_t lba, uint32_t count, uint8_t *buf)
{
    if (!set.drives)
        return pc_read(ctx, lba, count, buf);
    if (!disk || fseek(disk, (long)lba * 512L, SEEK_SET) || fread(buf, 512, count, disk) != count)
        return -1;
    return 0;
}
static int drive_poll(void) { return !set.drives ? pc_poll() : usb_host_on && disk_on ? 2 : 0; }
static const char *drive_diag(void) { return !set.drives ? pc_diag_text() : disk_on ? "READY (IMAGE)" : ""; }
#else
/* SEQ on: a USB drive through a powered hub; off: the computer's (tools/fm1_drive.py, pcdrive.c) */
static int blk_raw(void *ctx, uint32_t lba, uint32_t count, uint8_t *buf)
{
    return set.drives ? msc_read(ctx, lba, count, buf) : pc_read(ctx, lba, count, buf);
}
static int drive_poll(void) { return set.drives ? msc_poll() : pc_poll(); }
static const char *drive_diag(void) { return set.drives ? msc_diag_text() : pc_diag_text(); }
#endif

static void au_dg_reset(void);
static void au_idle(void);
/* the diagnostics (the DIAG page: GLO twice): the drive's reads, the main loop's longest wait, since SEL */
static struct {
    uint32_t reads, sectors, fails, read_ms, read_max, read_max_at;
    uint32_t loop_max, frames, since;
    uint32_t slow[3];                    /* reads of 50 ms and over, 200, 500 */
} dg;
/* what the main loop is at (the render counts its skips by it: audio.c au_render) */
enum { WH_ELSE, WH_SOUND_RD, WH_OTHER_RD, WH_DECODE, WH_DRAW, WH_N };
static volatile uint8_t dg_where;
static void dg_reset(void)
{
    memset(&dg, 0, sizeof dg);
    dg.since = plat_ms();
    au_dg_reset();
}
/* the drive's sectors (fat.c's reader), timed */
static int blk_read(void *ctx, uint32_t lba, uint32_t count, uint8_t *buf)
{
    uint32_t t = plat_ms(), dt;
    uint8_t was = dg_where;
    int r;
    if (was != WH_SOUND_RD)
        dg_where = WH_OTHER_RD;
    r = blk_raw(ctx, lba, count, buf);
    dg_where = was;
    dt = plat_ms() - t;
    if (dt >= 50u)
        dg.slow[dt >= 500u ? 2 : dt >= 200u ? 1 : 0]++;
    au_idle();                           /* (the decks' frames decoded meanwhile: audio.c) */
    dg.reads++;
    dg.sectors += count;
    dg.read_ms += dt;
    if (r)
        dg.fails++;
    if (dt > dg.read_max)
        dg.read_max = dt, dg.read_max_at = lba;
    return r;
}

static void load_feed(void);
static int pdb_rd(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    load_feed();                         /* (the playing deck fed between the database's reads) */
    return fat_read(&lib.fs, ctx, off, buf, n);
}

static void au_drive_gone(void);
static void lib_close(void)
{
    au_drive_gone();                     /* (the sound read from the drive stops first) */
    pdb_close(&lib.db);
    fat_unmount(&lib.fs);
    free(lib.ids);
    lib.ids = 0;
    lib.nids = 0;
    free(lib.ord);
    lib.ord = 0;
    lib.state = LIB_NONE;
    lib.gen++;
    memset(lib.vis_ok, 0, sizeof lib.vis_ok);
}

static void lib_fail(const char *why)
{
    lib_close();
    lib.state = LIB_FAILED;
    scpy(lib.why, why, sizeof lib.why);
}

static char *sput(char *d, const char *s);
static char *put_int(char *d, int32_t v);
static void lib_open(void)
{
    int r = fat_mount(&lib.fs, blk_read, 0);
    if (r) {
        lib_fail(r == -2 ? "NO MEMORY" : "NO FAT / EXFAT");
        return;
    }
    if (fat_open(&lib.fs, "/PIONEER/rekordbox/export.pdb", &lib.pdbf)) {
        lib_fail("NO REKORDBOX EXPORT");
        return;
    }
    r = pdb_open(&lib.db, pdb_rd, &lib.pdbf);
    if (r) {
        char w[24], *q;
        uint32_t ps = lib.db.page_size, nt = lib.db.npages_file;   /* (lib_fail clears the database) */
        if (r == -2)
            q = sput(w, "DATABASE: NO MEMORY");
        else if (r == -3)
            q = put_int(sput(put_int(sput(w, "DB HEADER P"), (int32_t)ps), " T"), (int32_t)nt);
        else
            q = sput(w, lib.pdbf.size < 4096u ? "DATABASE: TOO SMALL" : "DATABASE: READ FAILED");
        (void)q;
        lib_fail(w);
        return;
    }
    lib.state = LIB_READY;
    lib.src = 0;
    lib.tracks = 0;
    lib.parent = 0;
    lib.pick = 0;
    lib.gen++;
    memset(lib.vis_ok, 0, sizeof lib.vis_ok);
    app_say("USB", lib.fs.label[0] ? lib.fs.label : "DRIVE READY");
}

static uint32_t lib_count(void) { return lib.state != LIB_READY ? 0 : lib.src ? lib.nids : lib.db.ntracks; }

/* the list in lib.sort's order: its keys from the drive (a few seconds for thousands: the playing deck fed meanwhile,
 * pdb_rd), then the positions sorted by key (ties: the list's order) */
static void draw_header(void);
static void lib_sort_apply(void)
{
    uint32_t n = lib_count(), *key, gap, i;
    free(lib.ord);
    lib.ord = 0;
    lib.gen++;
    memset(lib.vis_ok, 0, sizeof lib.vis_ok);
    if (!lib.sort || n < 2u || n > 65535u)
        return;
    key = (uint32_t *)malloc(n * sizeof *key);
    lib.ord = (uint16_t *)malloc(n * sizeof *lib.ord);
    if (!key || !lib.ord || pdb_sort_keys(&lib.db, lib.src ? lib.ids : 0, n, lib.sort, key)) {
        free(key);
        free(lib.ord);
        lib.ord = 0;
        lib.sort = 0;
        app_say("SORT", key ? "COULD NOT READ" : "NO MEMORY");
        return;
    }
    for (i = 0; i < n; i++)
        lib.ord[i] = (uint16_t)i;
    for (gap = n / 2u; gap; gap = gap == 2u ? 1u : gap * 5u / 11u)   /* shell sort: key, then position */
        for (i = gap; i < n; i++) {
            uint16_t x = lib.ord[i];
            uint32_t j = i;
            while (j >= gap && (key[lib.ord[j - gap]] > key[x] ||
                                (key[lib.ord[j - gap]] == key[x] && lib.ord[j - gap] > x))) {
                lib.ord[j] = lib.ord[j - gap];
                j -= gap;
            }
            lib.ord[j] = x;
        }
    free(key);
}
static uint32_t lib_at(uint32_t i) { return lib.ord && i < lib_count() ? lib.ord[i] : i; }   /* (the list's position) */

/* the folders: the playlists and folders of lib.parent, in rekordbox's order (at the top, ALL TRACKS first) */
static int lib_child(int k)              /* the k-th row's index in db.pl; -1 ALL TRACKS (or none) */
{
    uint32_t i;
    if (!lib.parent && k-- == 0)
        return -1;
    for (i = 0; i < lib.db.npl; i++)
        if (lib.db.pl[i].parent == lib.parent && k-- == 0)
            return (int)i;
    return -1;
}
static uint32_t lib_rows(void)
{
    uint32_t i, n = lib.parent ? 0u : 1u;
    if (lib.state != LIB_READY)
        return 0;
    if (lib.tracks)
        return lib_count();
    for (i = 0; i < lib.db.npl; i++)
        n += lib.db.pl[i].parent == lib.parent;
    return n;
}
static int lib_by_id(uint32_t id)
{
    uint32_t i;
    for (i = 0; i < lib.db.npl; i++)
        if (lib.db.pl[i].id == id)
            return (int)i;
    return -1;
}
static const char *lib_where(void)
{
    int p = lib.tracks ? lib.src - 1 : lib.parent ? lib_by_id(lib.parent) : -1;
    return p >= 0 ? lib.db.pl[p].name : lib.tracks ? "ALL TRACKS" : "PLAYLISTS";
}
static void lib_enter(void)
{
    int p = lib_child((int)lib.pick);
    if (!lib_rows())
        return;
    if (p >= 0 && lib.db.pl[p].folder)
        lib.parent = lib.db.pl[p].id;
    else {
        free(lib.ids);
        lib.ids = 0;
        lib.nids = 0;
        if (p >= 0) {
            lib.ids = (uint32_t *)malloc(2000u * sizeof *lib.ids);
            if (!lib.ids) {
                app_say("PLAYLIST", "NO MEMORY");
                return;
            }
            lib.nids = (uint32_t)pdb_playlist_tracks(&lib.db, lib.db.pl[p].id, lib.ids, 2000);
        }
        lib.src = p + 1;
        lib.tracks = 1;
        lib_sort_apply();
    }
    lib.pick = 0;
    ui.full = ui.redraw = 1;
}
static void lib_back(void)               /* up: out of the tracks, or of the folder; the row left picked again */
{
    int32_t k, n;
    int was;
    if (lib.tracks) {
        was = lib.src - 1;
        lib.tracks = 0;
    } else {
        was = lib_by_id(lib.parent);
        if (was < 0)
            return;
        lib.parent = lib.db.pl[was].parent;
    }
    lib.pick = 0;
    n = (int32_t)lib_rows();
    for (k = 0; k < n; k++)
        if (lib_child((int)k) == was)
            lib.pick = k;
    ui.full = ui.redraw = 1;
}

/* one character past ASCII as the fonts can draw it: 0 left out (a combining accent, macOS's decomposed "e" + U+0301;
 * the Spanish opening marks), '?' only for what has no Latin letter */
static char asc_map(uint32_t u)
{
    static const char LAT[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   /* U+00C0.. */
    static const char L1[] = " !cLoY|S\"Ca<--R-o+23'uP.,1o>424?";                                     /* U+00A0.. */
    static const char LXA[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
                              "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";      /* U+0100.. */
    if (u == 0xA1u || u == 0xBFu || (u >= 0x300u && u < 0x370u) || u == 0x200Bu || u == 0xFE0Fu || u == 0xFEFFu)
        return 0;
    if (u >= 0xA0u && u < 0xC0u)
        return L1[u - 0xA0u];
    if (u >= 0xC0u && u <= 0xFFu)
        return LAT[u - 0xC0u];
    if (u >= 0x100u && u < 0x180u)
        return LXA[u - 0x100u];
    if (u >= 0x2010u && u <= 0x2015u)
        return '-';
    if ((u >= 0x2018u && u <= 0x201Bu) || u == 0x2032u)
        return '\'';
    if ((u >= 0x201Cu && u <= 0x201Fu) || u == 0x2033u)
        return '"';
    if (u == 0x2026u || u == 0x2022u || u == 0x00B7u)
        return '.';
    if (u >= 0xFF01u && u <= 0xFF5Eu)  /* fullwidth ASCII */
        return (char)(u - 0xFF01u + 0x21u);
    return '?';
}

/* UTF-8 to what the fonts draw (ASCII) */
static void ascii(char *out, uint32_t size, const char *s)
{
    uint32_t n = 0;
    while (*s && n + 1u < size) {
        uint8_t c = (uint8_t)*s;
        if (c < 0x80u) {
            out[n++] = c >= 0x20u ? (char)c : ' ';
            s++;
        } else {
            uint32_t u = 0, k = c >= 0xF0u ? 3u : c >= 0xE0u ? 2u : 1u;
            u = c & (0x3Fu >> k);
            s++;
            while (k-- && ((uint8_t)*s & 0xC0u) == 0x80u)
                u = u << 6 | ((uint8_t)*s++ & 0x3Fu);
            char m = asc_map(u);
            if (m)
                out[n++] = m;
        }
    }
    out[n] = 0;
}

/* the i-th track of the list on the screen (row r of VIS), read from the drive */
static void lib_row(int r, uint32_t i)
{
    pdb_track_t t;
    uint32_t at = lib_at(i);
    int got = lib.src ? (at < lib.nids && pdb_track_by_id(&lib.db, lib.ids[at], &t, PDB_WANT_ALL))
                      : pdb_track_at(&lib.db, at, &t, PDB_WANT_ALL);
    lib.vis[r].i = i;
    lib.vis_ok[r] = 1;
    if (!got) {
        lib.vis[r].id = 0;
        scpy(lib.vis[r].title, "?", sizeof lib.vis[r].title);
        lib.vis[r].key[0] = 0, lib.vis[r].bpm100 = 0;
        lib.vis[r].artist[0] = 0;
        return;
    }
    lib.vis[r].id = t.id;
    lib.vis[r].bpm100 = t.bpm100;
    lib.vis[r].dur = t.dur_s;
    ascii(lib.vis[r].title, sizeof lib.vis[r].title, t.title);
    ascii(lib.vis[r].artist, sizeof lib.vis[r].artist, t.artist);
    ascii(lib.vis[r].key, sizeof lib.vis[r].key, t.key);
}

/* the picked track's row, read now if it was not yet (a load asks for it); -1 none */
static int lib_pick_row(void)
{
    int r = (int)(lib.pick - (int32_t)lib.vis[0].i);
    if (!lib_count() || r < 0 || r >= VIS)
        return -1;
    if (!lib.vis_ok[r] || lib.vis[r].i != (uint32_t)lib.pick)
        lib_row(r, (uint32_t)lib.pick);
    return lib.vis[r].id ? r : -1;
}

#include "audio.c"                       /* the tracks' sound */

static fat_file_t anlz_f;
/* a track's load reads for seconds (its rows, its analysis, its folders) from the same drive the other deck plays
 * from: that deck fed meanwhile, between whole reads (never inside one: fat.c's sector buffer is shared) */
static void load_feed(void)
{
    static uint32_t last;
    static uint8_t busy;
    uint32_t now = plat_ms();
    if (busy || now - last < 15u)
        return;
    busy = 1;
    last = now;
    au_step();
    busy = 0;
}
static int anlz_rd(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    load_feed();
    return fat_read(&lib.fs, ctx, off, buf, n);
}

/* n bytes of the heap, only with SPARE more left after them (WiFi's packets come from it too); 0 none */
#define SPARE 16384u
static void *spare(uint32_t n)
{
    void *p = malloc(n + SPARE);
    if (!p)
        return 0;
    free(p);
    return malloc(n);
}

/* the waveforms' buffers (kept for the next track): from the cache's ways used as RAM (fm1.toml cache_ram_ways, 8 KB:
 * two decks' worth) while they last, so the heap keeps its room for the sound and WiFi; then spare's */
static uint8_t *cr_base, *cr_next;
static uint32_t cr_left;
static void cr_init(void)
{
    const struct plat_cache_ram *c = plat_cache_ram();
    if (c && c->base && c->bytes)
        cr_base = cr_next = c->base, cr_left = c->bytes;
}
static void *keep(uint32_t n)
{
    n = (n + 3u) & ~3u;
    if (n <= cr_left) {
        void *p = cr_next;
        cr_next += n;
        cr_left -= n;
        return p;
    }
    return spare(n);
}
static int kept_cr(const void *p) { return cr_base && (const uint8_t *)p >= cr_base && (const uint8_t *)p < cr_next; }
static void let_go(void *p)            /* (the cache RAM's never given back: kept for the next track) */
{
    if (!kept_cr(p))
        free(p);
}

/* the .EXT next to the track's ANLZ0000.DAT: its sections' places (ext[k]) */
static void load_ext(int k, const char *dat, uint32_t id, track_t *t)
{
    char path[PDB_PATH];
    uint32_t hl[DB_EXT_N];
    size_t n = strlen(dat);
    int s;
    if (n < 4u || n >= sizeof path || strcmp(dat + n - 4, ".DAT"))
        return;
    memcpy(path, dat, n - 3);
    memcpy(path + n - 3, "EXT", 4);
    if (fat_open(&lib.fs, path, &ext[k].f))
        return;
    anlz_sections(anlz_rd, &ext[k].f, ext[k].f.size, "PWV3PWV5PSSI", DB_EXT_N, ext[k].off, ext[k].len, hl);
    anlz_ext_cues(anlz_rd, &ext[k].f, ext[k].f.size, t);
    ext[k].off[DB_PWV3] += hl[DB_PWV3];   /* (the detail: its entries only) */
    ext[k].len[DB_PWV3] -= hl[DB_PWV3];
    ext[k].id = id;
    if (ext[k].len[DB_PWV5] > hl[DB_PWV5] + 2u) {   /* the scrolling waveform: color, or else monochrome */
        sc[k].off = ext[k].off[DB_PWV5] + hl[DB_PWV5];
        sc[k].n = (ext[k].len[DB_PWV5] - hl[DB_PWV5]) / 2u;
        sc[k].bytes = 2;
    } else if (ext[k].len[DB_PWV3]) {
        sc[k].off = ext[k].off[DB_PWV3];
        sc[k].n = ext[k].len[DB_PWV3];
        sc[k].bytes = 1;
    } else
        return;
    if (!sc[k].buf)
        sc[k].buf = (uint8_t *)keep(SC_NB * SC_BLK * 2u);   /* (kept for the next track) */
    for (s = 0; s < SC_NB; s++)
        sc[k].tag[s] = -1;
    sc[k].id = sc[k].buf ? id : 0;
}

/* the main loop's: one block of a deck's scrolling waveform from the drive, if one on screen (or the next ahead) is
 * missing; while the sound is short of bytes, only one on screen, after 150 ms */
static void sc_serve(void)
{
    int k;
    for (k = 0; k < NDECK; k++) {
        scroll_t *s = &sc[k];
        const deck_t *d = &dk.deck[k];
        int32_t c, b, b0, b1, want = -1;
        uint32_t slot, i, n;
        int r, seen;
        if (!s->id || s->id != d->rekordbox_id || ext[k].id != s->id || lib.state != LIB_READY)
            continue;
        c = (int32_t)(deck_position(d, now_s()) * 0.15);
        b0 = (c - SPAN[set.zoom] / 2) / (int32_t)SC_BLK, b1 = (c + SPAN[set.zoom] / 2) / (int32_t)SC_BLK;
        for (b = b0 < 0 ? 0 : b0; b <= b1 + 1 && want < 0; b++)
            if ((uint32_t)b * SC_BLK < s->n && s->tag[(uint32_t)b % SC_NB] != b)
                want = b;
        if (want < 0) {
            s->miss_ms = 0;
            continue;
        }
        seen = want <= b1;
        if (seen && !s->miss_ms)
            s->miss_ms = plat_ms() | 1u;
        if (!au_slack() && !(seen && plat_ms() - s->miss_ms > (set.drives ? 150u : 1500u)))
            continue;
        slot = (uint32_t)want % SC_NB;
        n = s->n - (uint32_t)want * SC_BLK;
        if (n > SC_BLK)
            n = SC_BLK;
        s->tag[slot] = -1;
        r = fat_read(&lib.fs, &ext[k].f, s->off + (uint32_t)want * SC_BLK * s->bytes, s->buf + 2u * slot * SC_BLK,
                     n * s->bytes);
        if (r != (int)(n * s->bytes) || s->id != d->rekordbox_id)
            return;
        if (s->bytes == 1)               /* PWV3 (height, whiteness 3 bits) into PWV5's form: blue to white */
            for (i = n; i-- > 0;) {
                uint8_t v = s->buf[2u * slot * SC_BLK + i];
                uint32_t w = v >> 5u, h = v & 31u, e = w << 13 | w << 10 | 7u << 7 | h << 2;
                s->buf[2u * (slot * SC_BLK + i)] = (uint8_t)(e >> 8);
                s->buf[2u * (slot * SC_BLK + i) + 1u] = (uint8_t)e;
            }
        s->tag[slot] = want;
        s->miss_ms = 0;
        sc_dirty = 1;
        return;                          /* (one block a frame) */
    }
}

/* a track from the drive into deck d: its row, its key, its grid and memory points (ANLZ), stopped at 0 */
static int load_track(deck_t *d, uint32_t id)
{
    pdb_track_t pt;
    track_t t;
    grid_t old;
    int k = (int)(d - dk.deck);
    if (lib.state != LIB_READY || !pdb_track_by_id(&lib.db, id, &pt, PDB_WANT_ALL))
        return -1;
    memset(&t, 0, sizeof t);
    ascii(t.title, sizeof t.title, pt.title);
    ascii(t.artist, sizeof t.artist, pt.artist);
    t.dur_s = (int)pt.dur_s;
    t.has_bpm = pt.bpm100 > 0;
    t.bpm = pt.bpm100 / 100.0;
    t.has_key = (uint8_t)djl_key_parse(pt.key, &t.key);
    au_reserve(k, 0);                    /* (the sound's memory first: the waveforms take only what is left) */
    wave_n[k] = 0;
    ext[k].id = 0;
    sc[k].id = 0;
    load_feed();
    if (pt.anlz[0] && !fat_open(&lib.fs, pt.anlz, &anlz_f)) {
        load_feed();
        anlz_load(anlz_rd, &anlz_f, anlz_f.size, &t);
        if (!wave[k])
            wave[k] = (uint8_t *)keep(ANLZ_WAVE);   /* (kept for the next track; none: no waveform drawn) */
        if (wave[k])
            wave_n[k] = (uint16_t)anlz_preview(anlz_rd, &anlz_f, anlz_f.size, wave[k]);
    }
    load_feed();
    load_ext(k, pt.anlz, id, &t);
    load_feed();
    if (!t.grid.n && t.has_bpm && t.dur_s > 0)
        grid_constant(&t.grid, t.bpm, t.dur_s);
    deck_load(d, &t, id, now_s(), &old);
    grid_free(&old);
    d->has_cue_point = 1;                /* (the cue point on the first beat, the deck there) */
    d->cue_point_ms = t.grid.n ? grid_time(&t.grid, 0) : 0;
    if (d->cue_point_ms > 10000)
        d->cue_point_ms = 0;
    deck_seek(d, d->cue_point_ms, now_s());
    au_load(k, pt.file, d->gen);
    return 0;
}

void app_say(const char *a, const char *b)
{
    scpy(ui.msg[0], a ? a : "", sizeof ui.msg[0]);
    scpy(ui.msg[1], b ? b : "", sizeof ui.msg[1]);
    ui.msg_until = plat_ms() + 1500u;
    ui.redraw = 1;
    if (mode == MODE_FADER && ann_on()) {   /* (the screen reader, as FM1-JamFader has it) */
        char t[60];
        scpy(t, ui.msg[0], sizeof t);
        scpy(t + strlen(t), " ", 2);
        scpy(t + strlen(t), ui.msg[1], 28);
        ann_say(t, 0, ANN_NOW);
    }
}

static char *sput(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}
static char *put_int(char *d, int32_t v)
{
    char t[12];
    int k = 0;
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0)
        *d++ = '-';
    do
        t[k++] = (char)('0' + u % 10u);
    while (u /= 10u);
    while (k)
        *d++ = t[--k];
    *d = 0;
    return d;
}
static char *put_fix(char *d, int32_t v, int dec)   /* v / 10^dec with dec decimals */
{
    int32_t p = dec == 2 ? 100 : dec == 1 ? 10 : 1000;
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    char t[8];
    int k;
    if (v < 0)
        *d++ = '-';
    d = put_int(d, (int32_t)(u / (uint32_t)p));
    *d++ = '.';
    u %= (uint32_t)p;
    for (k = dec - 1; k >= 0; k--, u /= 10u)
        t[k] = (char)('0' + u % 10u);
    for (k = 0; k < dec; k++)
        *d++ = t[k];
    *d = 0;
    return d;
}
static char *put_time(char *d, int32_t ms)        /* m:ss.t */
{
    if (ms < 0)
        ms = 0;
    d = put_int(d, ms / 60000);
    *d++ = ':';
    *d++ = (char)('0' + ms / 10000 % 6);
    *d++ = (char)('0' + ms / 1000 % 10);
    *d++ = '.';
    *d++ = (char)('0' + ms / 100 % 10);
    *d = 0;
    return d;
}

/* where the deck is in its beat: the beat in the bar (1..4; 0 no grid) and how far into that beat (0 .. 1) */
static int bar_beat(const deck_t *d, double pos, double *frac)
{
    const grid_t *g = &d->track.grid;
    int32_t i = g->n ? grid_index_at(g, pos) : -1;
    *frac = 0;
    if (i < 0)
        return 0;
    if ((uint32_t)i + 1u < g->n) {
        double a = grid_time(g, (uint32_t)i), b = grid_time(g, (uint32_t)i + 1u);
        *frac = b > a ? (pos - a) / (b - a) : 0;
    }
    return grid_bar(g, (uint32_t)i);
}

static void beat_jump(deck_t *d, int dir)
{
    const grid_t *g = &d->track.grid;
    double t = now_s(), pos = deck_position(d, t);
    int32_t i, j, n = JUMPS[set.jump];
    if (!d->rekordbox_id)
        return;
    if (g->n < 2) {
        double beat = d->track.bpm > 0 ? 60000 / d->track.bpm : 500;
        deck_seek(d, pos + dir * n * beat < 0 ? 0 : pos + dir * n * beat, t);
    } else {
        i = grid_index_at(g, pos);
        if (i < 0)
            i = 0;
        j = clamp(i + dir * n, 0, (int32_t)g->n - 1);
        deck_seek(d, (double)grid_time(g, (uint32_t)j) + (pos - (double)grid_time(g, (uint32_t)i)), t);
    }
}

static double snap_beat(const deck_t *d, double pos)   /* the nearest beat of the grid (none: pos) */
{
    const grid_t *g = &d->track.grid;
    int32_t i = grid_index_at(g, pos);
    if (!set.quant)                      /* (QUANTIZE off: exactly there) */
        return pos;
    if (g->n && i < 0)
        return grid_time(g, 0);
    if (g->n && i >= 0) {
        double a = grid_time(g, (uint32_t)i), b = (uint32_t)i + 1u < g->n ? grid_time(g, (uint32_t)i + 1u) : a;
        return pos - a < b - pos ? a : b;
    }
    return pos;
}

/* ------------------------------------------------------------- loop sizes --- */
static double beat_ms_at(const deck_t *d, double pos)   /* the beat's length there (the grid's gap, or the BPM's) */
{
    const grid_t *g = &d->track.grid;
    int32_t i = grid_index_at(g, pos);
    if (g->n >= 2) {
        uint32_t k = i < 0 ? 0u : (uint32_t)i + 1u < g->n ? (uint32_t)i : g->n - 2u;
        return (double)(grid_time(g, k + 1u) - grid_time(g, k));
    }
    return d->track.bpm > 0 ? 60000 / d->track.bpm : 500;
}

/* the end of a loop of x8 / 8 beats from start, following the grid's beats (its tempo changes) */
static double loop_end_at(const deck_t *d, double start, int32_t x8)
{
    const grid_t *g = &d->track.grid;
    int32_t i = grid_index_at(g, start), j;
    double off, e;
    if (g->n < 2 || i < 0)
        return start + beat_ms_at(d, start) * x8 / 8;
    off = start - (double)grid_time(g, (uint32_t)i);
    j = i + x8 / 8;
    if ((uint32_t)j + 1u < g->n)
        e = grid_time(g, (uint32_t)j) + (double)(grid_time(g, (uint32_t)j + 1u) - grid_time(g, (uint32_t)j)) * (x8 % 8) / 8;
    else                                 /* (past the grid's end: its last beat's length on) */
        e = grid_time(g, g->n - 1u) + beat_ms_at(d, grid_time(g, g->n - 1u)) * ((j - (int32_t)g->n + 1) + (x8 % 8) / 8.0);
    return e + off;
}

static int32_t loop_x8(const deck_t *d)  /* the loop's length in eighths of a beat (0: none) */
{
    double b;
    if (!d->has_loop || d->loop_end_ms <= d->loop_start_ms)
        return 0;
    b = beat_ms_at(d, d->loop_start_ms);
    return b > 0 ? (int32_t)djl_round((d->loop_end_ms - d->loop_start_ms) * 8 / b) : 0;
}

static char *put_beats(char *q, int32_t x8)   /* 4, 1/2, 1/8, 3.5 ... */
{
    if (x8 % 8 == 0)
        return put_int(q, x8 / 8);
    if (x8 < 8 && 8 % x8 == 0)
        return put_int(sput(q, "1/"), 8 / x8);
    return put_fix(q, x8 * 125 / 100, 1);
}

/* ---------------------------------------------------------------- the tempo --- */
/* tempo.base: the pitch control, hundredths of a percent, +-10.00 %; the bend (the nudge keys, the jog) on top while it
 * lasts. Every change goes through tempo_apply, so what runs on underneath (slip, a roll) keeps the same speed */
#define PITCH_MAX 1000
#define BEND_PCT 4.0                     /* the nudge: this much away while held, then back */
#define JOG_MS 125u                      /* one jog step: the bend for this long (5 ms of the track) */
static struct {
    int32_t base;
    int8_t key, jog;                     /* the nudge keys' side; the jog's */
    uint32_t jog_until, sel_ms, zero_ms;
    uint8_t at_zero;
} tempo;

/* what runs on underneath: the deck as it would be with no roll (under) and with no slip (slipd). Copies of the deck,
 * so a loop running when the roll came goes on turning, and is there again after it */
static deck_t under, slipd;
static uint8_t rolling, slipping;        /* rolling: the roll's length, 1/16 beats; 0 none */
static double roll_start;

static double sync_bend(void);
static void sync_wait(void);
static void jam_play_starts(void);
static void line_from_deck(void);
static int jam_leads(void);
static void tempo_apply(void)
{
    double p = tempo.base / 100.0, t = now_s();
    p += (tempo.key ? tempo.key : tempo.jog) * BEND_PCT + sync_bend();
    if (p == D->pitch)
        return;
    deck_set_pitch(D, p, t);
    if (rolling)
        deck_set_pitch(&under, p, t);
    if (slipping)
        deck_set_pitch(&slipd, p, t);
    ui.redraw = 1;
}
static void tempo_set(int32_t v)
{
    tempo.base = clamp(v, -PITCH_MAX, PITCH_MAX);
    tempo_apply();
}
static void sync_by_hand(void);
static void tempo_turn(int32_t e)        /* SELECT: 0.05 % a step, 0.2 % turned fast; a stop at 0, then on past it */
{
    uint32_t now = plat_ms();
    int fast = e > 1 || e < -1 || now - tempo.sel_ms < 30u;
    int32_t v = tempo.base, n;
    tempo.sel_ms = now;
    if (tempo.at_zero && now - tempo.zero_ms < 250u)
        return;                          /* (held at 0 a moment) */
    tempo.at_zero = 0;
    n = v + e * (fast ? 20 : 5);
    if (v && ((v > 0 && n <= 0) || (v < 0 && n >= 0)))
        n = 0, tempo.at_zero = 1, tempo.zero_ms = now;
    sync_by_hand();
    if (n > PITCH_MAX || n < -PITCH_MAX)
        app_say("TEMPO", "END OF THE RANGE: 10 %");
    tempo_set(n);
}
static double base_bpm(void)             /* the track's BPM here, at the pitch control's tempo (no bend) */
{
    const grid_t *g = &D->track.grid;
    int32_t i = g->n ? grid_index_at(g, deck_position(D, now_s())) : -1;
    return (g->n ? grid_bpm(g, (uint32_t)(i < 0 ? 0 : i)) : D->track.bpm) * (1 + tempo.base / 10000.0);
}

/* ------------------------------------------------------------- slip and rolls --- */
static void take_back(const deck_t *u)   /* the deck where u is now, u's loop with it */
{
    double t = now_s(), pos = deck_position(u, t);
    D->loop_in = u->loop_in;
    deck_set_loop(D, u->has_loop, u->loop_start_ms, u->loop_end_ms, u->looping, t);
    deck_set_playing(D, u->playing, t);
    deck_seek(D, pos, t);
    ui.redraw = 1;
}
static void slip_begin(void)             /* the first thing done with SLIP on: the track runs on underneath from here */
{
    if (!ui.slip || slipping || !D->playing || D->cue_playing)
        return;
    slipd = *D;
    slipping = 1;
}
static void slip_drop(void) { slipping = ui.slip_hot = ui.slip_pause = 0; }
static void slip_end(void)               /* back to where the track would be (the loop kept for RELOOP) */
{
    double s = D->loop_start_ms, e = D->loop_end_ms;
    int has = D->has_loop;
    if (!slipping)
        return;
    slip_drop();
    take_back(&slipd);
    if (has && !D->has_loop)
        deck_set_loop(D, 1, s, e, 0, now_s());
}

static void roll_set(int len16)          /* a loop of len16/16 beat from the last such step before here */
{
    double t = now_s(), pos = deck_position(D, t), b, beat, len;
    const grid_t *g = &D->track.grid;
    int32_t gi = grid_index_at(g, pos);
    if (!D->rekordbox_id || (!D->playing && !rolling))
        return;
    b = g->n && gi >= 0 ? (double)grid_time(g, (uint32_t)gi) : pos;
    beat = beat_ms_at(D, pos);
    if (beat < 100)
        beat = 500;
    len = beat * len16 / 16.0;
    if (!rolling) {
        under = *D;
        roll_start = !set.quant ? pos : len16 >= 16 ? b : b + (double)(int32_t)((pos - b) / len) * len;
    }                                    /* (another length meanwhile: the same start) */
    rolling = (uint8_t)len16;
    D->loop_in = 0;
    deck_set_loop(D, 1, roll_start, roll_start + len, 1, t);
    pos = deck_position(D, t);
    if (pos >= roll_start + len)
        deck_seek(D, roll_start + djl_fmod(pos - roll_start, len), t);
    ui.redraw = 1;
}
static void roll_end(void)               /* where the track would be had it played on, in the loop it was in */
{
    if (!rolling)
        return;
    rolling = 0;
    ui.rollkey = 0;
    take_back(&under);
}

/* ---------------------------------------------------------------------- loops --- */
static void loop_off(void)
{
    if (slipping)
        slip_end();
    else
        deck_set_loop(D, 1, D->loop_start_ms, D->loop_end_ms, 0, now_s());
}
static void loop_on(double s, double e)  /* the loop set and on; a playhead past its end goes back in */
{
    double t = now_s(), pos;
    if (e > D->track.dur_s * 1000.0 && D->track.dur_s > 0)
        e = D->track.dur_s * 1000.0;
    if (e <= s + 1)
        return;
    slip_begin();
    deck_set_loop(D, 1, s, e, 1, t);
    D->loop_in = 0;
    pos = deck_position(D, t);
    if (pos >= e)
        deck_seek(D, s + djl_fmod(pos - s, e - s), t);
    else if (pos < s && !D->playing)
        deck_seek(D, s, t);              /* (playing just before the in-point: it runs into it) */
}
static void loop_in(void)                /* the in-point here (QUANTIZE: the nearest beat): OUT closes the loop */
{
    double t, pos;
    if (D->looping)
        loop_off();
    t = now_s(), pos = snap_beat(D, deck_position(D, t));
    deck_set_loop(D, 0, pos, pos, 0, t);
    D->loop_in = 1;
}
static void loop_out(void)
{
    double s = D->loop_start_ms, e;
    if (!D->loop_in && !D->has_loop) {
        app_say("LOOP", "IN FIRST");
        return;
    }
    e = snap_beat(D, deck_position(D, now_s()));
    if (e <= s + 1)                      /* (the nearest beat is the in-point: the next one) */
        e = loop_end_at(D, s, 8);
    loop_on(s, e);
}
static void reloop(void)                 /* in a loop: out of it; else back to the last one, on */
{
    if (!D->has_loop)
        return;
    if (D->looping)
        loop_off();
    else {
        slip_begin();
        deck_seek(D, D->loop_start_ms, now_s());
        loop_on(D->loop_start_ms, D->loop_end_ms);
    }
}
static void beat_loop(int beats)         /* from the beat playing, `beats` long; the same again: out of it */
{
    double pos = deck_position(D, now_s()), s;
    const grid_t *g = &D->track.grid;
    int32_t i = grid_index_at(g, pos);
    if (D->looping) {
        if (loop_x8(D) == beats * 8)
            loop_off();
        else
            loop_on(D->loop_start_ms, loop_end_at(D, D->loop_start_ms, beats * 8));
        return;
    }
    s = set.quant && g->n && i >= 0 ? (double)grid_time(g, (uint32_t)i) : pos;
    loop_on(s, loop_end_at(D, s, beats * 8));
}
static void jump_size(int dir)
{
    char t[16];
    set.jump = (uint8_t)clamp(set.jump + dir, 0, (int32_t)sizeof JUMPS - 1);
    set_later();
    sput(put_int(t, JUMPS[set.jump]), JUMPS[set.jump] == 1 ? " BEAT" : " BEATS");
    app_say("BEAT JUMP", t);
}
static void loop_resize(int dir)         /* halved (1/8 beat at least) or doubled (64 beats at most) */
{
    int32_t x = loop_x8(D);
    if (!D->has_loop || x <= 0) {        /* no loop: the beat jump's size instead */
        jump_size(dir);
        return;
    }
    x = dir > 0 ? x * 2 : x / 2;
    if (x < 1 || x > 512)
        return;
    if (D->looping)
        loop_on(D->loop_start_ms, loop_end_at(D, D->loop_start_ms, x));
    else
        deck_set_loop(D, 1, D->loop_start_ms, loop_end_at(D, D->loop_start_ms, x), 0, now_s());
}

/* ----------------------------------------------------------- cue, play, points --- */
static int at_end(void)
{
    return !D->playing && D->track.dur_s > 0 && deck_position(D, now_s()) >= D->track.dur_s * 1000.0 - 1;
}
/* the deck from ms on so that the point itself is the first thing heard: the sound is worked out AU_LAT ahead, and while
 * another sound plays it takes over AU_LEAD later (started straight at ms, a kick on the cue lost its first 12 ms) */
static void start_at(double ms, double t)
{
    uint32_t early = AU_LAT + (D->playing ? AU_LEAD : 0u);
    deck_seek(D, ms - early / 44.1 * (1 + D->pitch / 100), t);
    if (!D->playing)
        deck_set_playing(D, 1, t);
}
static void to_cue(void)                 /* at the cue point, stopped, out of any loop */
{
    double t = now_s();
    deck_set_playing(D, 0, t);
    D->looping = 0;
    deck_seek(D, D->has_cue_point ? D->cue_point_ms : 0, t);
}
static void cue_down(void)               /* playing: back to the cue point, stopped. Paused away from it: the cue point
                                          * here. Paused on it: plays while held */
{
    double t = now_s(), pos;
    roll_end();
    slip_drop();
    if ((D->playing && !D->cue_playing) || at_end()) {
        to_cue();
        return;
    }
    pos = deck_position(D, t);
    D->looping = 0;
    if (!D->has_cue_point || pos - D->cue_point_ms > 3 || D->cue_point_ms - pos > 3) {
        D->has_cue_point = 1;
        D->cue_point_ms = snap_beat(D, pos);
        deck_seek(D, D->cue_point_ms, t);
        return;
    }
    start_at(D->cue_point_ms, t);
    D->cue_playing = 1;
}
static void cue_up(void)                 /* let go: back to the cue point, stopped (unless PLAY took it on) */
{
    if (!D->cue_playing)
        return;
    roll_end();
    D->cue_playing = 0;
    to_cue();
}
static void play_key(void)
{
    roll_end();
    if (D->cue_playing) {
        D->cue_playing = 0;              /* (CUE held: it plays on) */
        jam_play_starts();
    }
    else if (D->playing) {
        slip_begin();
        ui.slip_pause = slipping;
        deck_set_playing(D, 0, now_s());
    } else if (slipping && ui.slip_pause)
        slip_end();                      /* (SLIP: from where the track would be) */
    else {
        if (at_end())
            to_cue();
        start_at(deck_position(D, now_s()), now_s());
        jam_play_starts();
    }
}
static double in_phase(double pos, double to)   /* QUANTIZE: to, moved so the beat goes on under it */
{
    const grid_t *g = &D->track.grid;
    double off = pos - snap_beat(D, pos), len = beat_ms_at(D, pos);
    if (!set.quant || !D->playing || D->cue_playing || g->n < 2 || off > len || off < -len)
        return to;
    off *= beat_ms_at(D, to) / len;
    return to + off < 0 ? to : to + off;
}
/* QUANTIZE, a pad pressed before the beat it means: the jump waits for that beat, as a player's does */
static struct { uint8_t n; double at; } hot_wait;
static void hot_down(int n, int clear)   /* a pad: set, the deck goes there playing; empty, set here; REC held, cleared */
{
    char t[12] = "HOT CUE A";
    double now = now_s();
    track_t *tr = &D->track;
    t[8] = (char)('A' + n);
    if (clear) {
        tr->hot_set &= (uint8_t)~(1u << n);
        app_say(t, "CLEARED");
        return;
    }
    roll_end();
    if (tr->hot_set >> n & 1u) {
        double to = in_phase(deck_position(D, now), tr->hot[n]);
        int beat = set.quant && D->playing && !D->cue_playing && D->track.grid.n > 1;   /* (kept in time) */
        double early = (tr->hot[n] - to) / (1 + D->pitch / 100);
        hot_wait.n = 0;
        if (beat && early > 30) {
            hot_wait.n = (uint8_t)(n + 1);
            hot_wait.at = now + (early - 15) / 1000;
            return;
        }
        if (ui.slip && D->playing && !D->cue_playing)
            slip_begin(), ui.slip_hot = (uint8_t)(n + 1);
        else
            slip_drop();
        D->cue_playing = 0;
        D->looping = 0;
        {
            int was = D->playing;
            if (beat)
                deck_seek(D, to, now);
            else
                start_at(to, now);
            sync_wait();
            if (!was)
                jam_play_starts();
        }
        if (tr->hot_end[n])              /* (a loop kept as a hot cue: into it) */
            deck_set_loop(D, 1, tr->hot[n], tr->hot_end[n], 1, now);
    } else {
        double pos = snap_beat(D, deck_position(D, now));
        tr->hot[n] = (uint32_t)(pos < 0 ? 0 : pos + 0.5);
        tr->hot_end[n] = 0;
        tr->hot_set |= (uint8_t)(1u << n);
        app_say(t, "SET HERE");
    }
}
static void hot_step(void)
{
    if (hot_wait.n && !D->playing)
        hot_wait.n = 0;
    if (hot_wait.n && now_s() >= hot_wait.at)
        hot_down(hot_wait.n - 1, 0);
}
static void memory_point(int dir)        /* the memory cue before / after: there, stopped, as the cue point */
{
    double pos = deck_position(D, now_s());
    int i, best = -1;
    for (i = 0; i < D->track.ncues; i++) {
        double c = D->track.cues[i];
        if (dir > 0 ? c > pos + 50 : c < pos - (D->playing ? 500 : 50))
            best = dir > 0 ? (best < 0 ? i : best) : i;
    }
    if (best < 0) {
        app_say("MEMORY CUE", D->track.ncues ? "NO MORE THAT WAY" : "NONE ON THIS TRACK");
        return;
    }
    roll_end();
    slip_drop();
    D->cue_playing = 0;
    D->has_cue_point = 1;
    D->cue_point_ms = D->track.cues[best];
    to_cue();
}
static void memory_key(void)             /* a memory cue here; on one already: taken away (on the FM-1 only: the drive is
                                          * never written) */
{
    uint32_t ms = (uint32_t)(snap_beat(D, deck_position(D, now_s())) + 0.5), k, n = D->track.ncues;
    char t[12];
    put_time(t, (int32_t)ms);
    for (k = 0; k < n; k++)
        if (D->track.cues[k] + 30u > ms && ms + 30u > D->track.cues[k]) {
            for (; k + 1u < n; k++)
                D->track.cues[k] = D->track.cues[k + 1u];
            D->track.ncues--;
            app_say("MEMORY CUE GONE", t);
            return;
        }
    if (n >= TRACK_CUES) {
        app_say("MEMORY CUE", "FULL: 16");
        return;
    }
    for (k = n; k > 0 && D->track.cues[k - 1u] > ms; k--)
        D->track.cues[k] = D->track.cues[k - 1u];
    D->track.cues[k] = ms;
    D->track.ncues++;
    app_say("MEMORY CUE", t);
}
static void search(double by)            /* the playhead moved, paused */
{
    double t = now_s(), p = deck_position(D, t) + by, end = D->track.dur_s * 1000.0;
    D->looping = 0;
    deck_seek(D, p < 0 ? 0 : end > 0 && p > end ? end : p, t);
    ui.redraw = 1;
}
static void jump_key(int dir)            /* (a loop running goes along: the same place in it, that far on) */
{
    double t = now_s(), was;
    roll_end();
    sync_wait();
    was = deck_position(D, t);
    if (D->looping) {
        int32_t x = loop_x8(D);
        double s, by;
        D->looping = 0;
        beat_jump(D, dir);
        by = deck_position(D, now_s()) - was;
        s = D->loop_start_ms + by;
        if (s < 0)
            s = 0;
        deck_set_loop(D, 1, s, loop_end_at(D, s + 0.5, x) - 0.5, 1, now_s());
    } else
        beat_jump(D, dir);
}

static void grid_key(void)               /* EDIT: the beat heard here (or the playhead, paused) is a bar's first. The grid
                                          * moves, not the sound; until another track is loaded (the drive is never
                                          * written) */
{
    int32_t by;
    uint32_t was = D->track.grid.n ? D->track.grid.t0 : 0;
    if (!D->rekordbox_id) {
        app_say("GRID", "NO TRACK LOADED");
        return;
    }
    if (grid_set_one(&D->track.grid, deck_position(D, now_s()), &by)) {
        app_say("GRID", D->track.grid.n ? "NO MEMORY" : "THIS TRACK HAS NONE");
        return;
    }
    if (D->has_cue_point && D->cue_point_ms == (double)was && (int32_t)was + by >= 0)
        D->cue_point_ms = (double)((int32_t)was + by);   /* (the cue point on the old first beat, as loaded: along) */
    hot_wait.n = 0;
    ui.grid_set = 1;
    ui.points++;
    sync_wait();                         /* (SYNC: held from here where it is; SEL off and on lines it up) */
    if (jam_leads() && D->playing && !D->cue_playing)
        line_from_deck();                /* the leader: the shared beat is the one just set */
    app_say("GRID", "BEAT 1 IS HERE");
}

static void deck_clear_state(void)       /* (a new track) */
{
    ui.grid_set = 0;
    rolling = 0;
    hot_wait.n = 0;
    slip_drop();
    ui.rollkey = 0;
    tempo.key = tempo.jog = 0;
    D->cue_playing = 0;
    sync_wait();
}
static void end_step(void)               /* the track over: stopped there */
{
    double t = now_s(), end = D->track.dur_s * 1000.0;
    if (D->playing && D->rekordbox_id && !D->looping && end > 0 && deck_position(D, t) >= end) {
        deck_set_playing(D, 0, t);
        deck_seek(D, end, t);
        slip_drop();
        D->cue_playing = 0;
    }
}
/* ----------------------------------------------------------------------- the jam --- */
#include "jam.c"
static void sync_by_hand(void)           /* the pitch knob: SYNC lets go */
{
    if (sy.on) {
        sy.on = 0;
        app_say("SYNC OFF", "PITCH BY HAND");
    }
}

/* --------------------------------------------------------------------- input --- */
static void usb_drives(int on)
{
    plat_usb_host(on);
#ifdef PLAT_HOST
    usb_host_on = on;
#endif
    lib_close();
    app_say("MUSIC FROM", on ? "USB STICK" : "COMPUTER");
}
/* the USB stick looked for again, as after a restart (BROWSE: SEL while there is no library; SETTINGS: its row) */
static uint8_t scan_said;                /* asked for: the port's "device lost" that follows is ours */
static void usb_scan(void)
{
    if (!set.drives) {
        app_say("RESCAN", "MUSIC IS FROM COMPUTER");
        return;
    }
    if (D->playing) {
        app_say("RESCAN", "PAUSE FIRST");
        return;
    }
    lib_close();
    scan_said = 1;
#ifndef PLAT_HOST
    usb_rescan();
#endif
    app_say("RESCAN", "LOOKING FOR THE STICK");
    ui.full = 1;
}
static int8_t jam_pick = -1;            /* JAM turned, not yet applied (SAVE) */
static int8_t src_pick = -1;             /* MUSIC FROM turned, not yet applied (SAVE) */
static void source_apply(void)
{
    if (src_pick < 0 || src_pick == (int8_t)set.drives)
        return;
    set.drives = (uint8_t)src_pick;
    src_pick = -1;
    set_save();
#ifndef PLAT_HOST
    if (!set.drives) {                   /* (back to the computer: by a restart, or its USB-MIDI stays silent) */
        app_say("MUSIC FROM", "COMPUTER: RESTARTING");
        mode_restart();
    }
#endif
    usb_drives(set.drives);
}
static void jam_apply(void)              /* (by a restart: the sound's memory made smaller first, for the radio) */
{
    if (jam_pick < 0)
        return;
    if (D->playing) {
        app_say("JAM", "PAUSE FIRST");
        return;
    }
    set.jam = (uint8_t)jam_pick;
    jam_pick = -1;
    set_save();
    app_say("JAM", "RESTARTING");
    mode_restart();
}
static void page(int p)
{
    src_pick = -1;
    jam_pick = -1;
    ui.page = p;
    ui.full = ui.redraw = 1;
}
enum { SR_SOURCE, SR_JAM, SR_JUMP, SR_TIME, SR_ZOOM, SR_SCAN, SET_ROWS };
static void set_change(int row, int32_t e)
{
    e = e > 0 ? 1 : -1;
    if (row == SR_SOURCE) {
        src_pick = (int8_t)(e > 0);
        if (src_pick == (int8_t)set.drives)
            src_pick = -1;
        return;
    }
    if (row == SR_JAM) {
        jam_pick = (int8_t)clamp((jam_pick >= 0 ? jam_pick : set.jam) + e, 0, 2);
        if (jam_pick == (int8_t)set.jam)
            jam_pick = -1;
        return;
    }
    if (row == SR_JUMP)
        set.jump = (uint8_t)clamp(set.jump + e, 0, (int32_t)sizeof JUMPS - 1);
    else if (row == SR_TIME)
        set.remain = e > 0;
    else if (row == SR_SCAN)
        return;                          /* (SAVE does it) */
    else
        set.zoom = (uint8_t)clamp(set.zoom + e, 0, 2);
    set_later();
}

static void load_pick(void)
{
    int r = lib_pick_row();
    if (r < 0) {
        app_say("NOT LOADED", "NO TRACK PICKED");
        return;
    }
    if (D->playing) {
        app_say("PLAYING", "PAUSE BEFORE LOADING");
        return;
    }
    deck_clear_state();
    if (load_track(D, lib.vis[r].id)) {
        app_say("NOT LOADED", lib.vis[r].title);
        return;
    }
    sy.mult = 1;
    if (sy.on)
        sync_match();
    tempo_apply();
    app_say("LOADED", lib.vis[r].title);
    page(PG_DECK);
}

static void draw_header(void);
#define K_HELD(k) (keys >> (k) & 1u)
static void deck_keys(uint32_t keys, uint32_t kd, uint32_t ku, uint32_t btn, uint32_t down, uint32_t up, int32_t pre)
{
    uint32_t now = plat_ms();
    int i, dir;
    if (kd & ((1u << 26) - 1u) & ~(1u << K_NUDGE_DN | 1u << K_NUDGE_UP) || down >> B_PLAY & 1u)
        hot_wait.n = 0;                  /* (another key: the pad waiting for its beat is off) */
    hot_step();
    if (kd >> K_CUE & 1u)
        cue_down();
    if (ku >> K_CUE & 1u)
        cue_up();
    if ((kd >> K_PLAY & 1u) || (down >> B_PLAY & 1u))
        play_key();
    if (kd & LOOP_KEYS)
        roll_end();
    if (kd >> K_LOOP_IN & 1u)
        loop_in();
    if (kd >> K_LOOP_OUT & 1u)
        loop_out();
    if (kd >> K_RELOOP & 1u)
        reloop();
    if (kd >> K_LOOP_HALF & 1u)
        loop_resize(-1);
    if (kd >> K_LOOP_DOUBLE & 1u)
        loop_resize(1);
    if (kd >> K_BEAT_LOOP & 1u)
        beat_loop(4);
    if (kd >> K_JUMP_BACK & 1u)
        jump_key(-1);
    if (kd >> K_JUMP_FWD & 1u)
        jump_key(1);
    if (down >> B_REC & 1u)              /* REC: a memory cue here (at its release; held + a pad: the pad cleared) */
        ui.rec_used = 0;
    for (i = 0; i < 8; i++) {
        if (kd >> HOTKEY[i] & 1u) {
            hot_down(i, btn >> B_REC & 1u);
            ui.rec_used |= btn >> B_REC & 1u;
        }
        if (ku >> HOTKEY[i] & 1u && ui.slip && hot_wait.n == i + 1)
            hot_wait.n = 0;
        if (ku >> HOTKEY[i] & 1u && ui.slip_hot == i + 1) {
            roll_end();
            slip_end();                  /* (SLIP: the pad let go, on where the track would be) */
        }
    }
    if (up >> B_REC & 1u && !ui.rec_used)
        memory_key();
    for (i = 0; i < NROLL; i++)
        if (kd >> ROLL[i].key & 1u) {
            roll_set(ROLL[i].len16);
            if (rolling)
                ui.rollkey = (uint8_t)(i + 1);
        }
    if (ui.rollkey && !K_HELD(ROLL[ui.rollkey - 1].key)) {   /* let go: another roll key held takes over, or out */
        int o = -1;
        for (i = 0; i < NROLL; i++)
            if (K_HELD(ROLL[i].key))
                o = i;
        if (o >= 0) {
            ui.rollkey = (uint8_t)(o + 1);
            roll_set(ROLL[o].len16);
        } else
            roll_end();
    }
    if (ui.page != PG_BROWSE) {          /* OCT- / OCT+: the memory cues */
        if (down >> B_OCTDN & 1u)
            memory_point(-1);
        if (down >> B_OCTUP & 1u)
            memory_point(1);
    } else
        pre = 0;                         /* (the list's there) */
    /* the nudge keys and the jog: playing, a bend; paused, a search */
    dir = (int)K_HELD(K_NUDGE_UP) - (int)K_HELD(K_NUDGE_DN);
    if (D->playing) {
        tempo.key = (int8_t)dir;
        if (pre) {
            int s = pre > 0 ? 1 : -1;
            uint32_t left = tempo.jog == s && (int32_t)(tempo.jog_until - now) > 0 ? tempo.jog_until - now : 0;
            left += JOG_MS * (uint32_t)(pre * s);
            tempo.jog = (int8_t)s;
            tempo.jog_until = now + (left > 1000u ? 1000u : left);
        }
        if (tempo.jog && (int32_t)(now - tempo.jog_until) >= 0)
            tempo.jog = 0;
    } else {
        double step = 0;
        tempo.key = tempo.jog = 0;
        if (kd & (1u << K_NUDGE_UP | 1u << K_NUDGE_DN)) {
            ui.fs_t0 = ui.fs_at = now;
            step = 10;
        } else if (dir && now - ui.fs_t0 > 350u)   /* (held: on at half speed, after 1.5 s at four times) */
            step = (double)(now - ui.fs_at) * (now - ui.fs_t0 > 1500u ? 4.0 : 0.5);
        if (dir) {
            ui.fs_at = now;
            if (step > 0)
                search(dir * step);
        }
        if (pre) {                       /* the jog: 10 ms a step, turned fast 100 ms */
            search(pre * (now - ui.jog_ms < 40u || pre > 1 || pre < -1 ? 100.0 : 10.0));
            ui.jog_ms = now;
        }
    }
    tempo_apply();
}

static void input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn, up = ui.btn & ~btn, keys = plat_keys(),
             kd = keys & ~ui.keys, ku = ui.keys & ~keys;
    int32_t sel = plat_enc(EN_SELECT), algo = plat_enc(EN_ALGO), pre = plat_enc(EN_PRESET);
    int32_t k1 = plat_enc(EN_K1), k2 = plat_enc(EN_K2), k3 = plat_enc(EN_K3);
    (void)plat_enc(EN_K4);
    ui.btn = btn;
    ui.keys = keys;
    if (down >> B_HOME & 1u)
        page(ui.page == PG_DECK ? PG_BROWSE : PG_DECK);
    if (down >> B_GLO & 1u)
        page(ui.page == PG_SET ? PG_DIAG : PG_SET);
    if (down >> B_ENV & 1u) {            /* the switches: on every page */
        D->master_tempo = set.keylock = !set.keylock;
        set_later();
        app_say("KEY LOCK", set.keylock ? "ON" : "OFF");
    }
    if (down >> B_LFO & 1u) {
        ui.slip = !ui.slip;
        if (!ui.slip)
            slip_drop();                 /* (it stays where it is heard) */
        app_say("SLIP", ui.slip ? "ON" : "OFF");
    }
    if (down >> B_FX & 1u)               /* FX held: the lead */
        ui.fx_t0 = plat_ms() | 1u;
    if (up >> B_FX & 1u && ui.fx_t0) {
        ui.fx_t0 = 0;
        app_say("LEAD", "HOLD FX TO TAKE IT");
    }
    if (btn >> B_FX & 1u && ui.fx_t0 && plat_ms() - ui.fx_t0 > 600u) {
        ui.fx_t0 = 0;
        lead_key();
    }
    if (down >> B_SEQ & 1u) {
        sync_by_hand();
        tempo_set(0);
        app_say("TEMPO", "BACK TO 0 %");
    }
    if (kd >> K_QUANT & 1u) {
        set.quant = !set.quant;
        set_later();
        app_say("QUANTIZE", set.quant ? "ON" : "OFF");
    }
    if (D->rekordbox_id)
        deck_keys(keys, kd, ku, btn, down, up, pre);
    switch (ui.page) {
    case PG_DECK:
        if (sel)
            tempo_turn(sel);
        if (algo && D->rekordbox_id) {
            roll_end();
            loop_resize(algo > 0 ? 1 : -1);
        }
        if (k1) {
            set.zoom = (uint8_t)clamp(set.zoom + (k1 > 0 ? 1 : -1), 0, 2);
            set_later();
        }
        if (k2)
            jump_size(k2 > 0 ? 1 : -1);
        if (k3 && D->rekordbox_id) {     /* through the track, a 64th of it a step: paused only */
            if (D->playing)
                app_say("SEARCH", "PAUSE FIRST");
            else
                search(k3 * D->track.dur_s * 1000.0 / 64.0);
        }
        if (down >> B_SEL & 1u)
            sync_key();
        if (down >> B_EDIT & 1u)
            grid_key();
        break;
    case PG_BROWSE:
        if (lib.state != LIB_READY) {
            if (down >> B_SEL & 1u && set.drives)
                usb_scan();
            break;
        }
        if ((sel || pre) && lib_rows())  /* PRESET: a screenful */
            lib.pick = clamp(lib.pick + sel + pre * (VIS - 1), 0, (int32_t)lib_rows() - 1);
        if (down >> B_OCTDN & 1u)
            lib_back();
        if (down & (1u << B_SAVE | 1u << B_OCTUP)) {
            if (lib.tracks)
                load_pick();
            else
                lib_enter();
        } else if (down >> B_SEL & 1u && lib.tracks) {
            static const char *const SN[] = {"PLAYLIST ORDER", "BY ARTIST", "BY BPM"};
            lib.sort = (lib.sort + 1) % 3;
            app_say("SORT", "SORTING...");
            draw_header();
            lib_sort_apply();
            lib.pick = 0;
            app_say("SORT", SN[lib.sort]);
            ui.full = 1;
        }
        break;
    case PG_SET:
        if (sel)
            ui.set_row = clamp(ui.set_row + sel, 0, SET_ROWS - 1);
        if (pre || algo)
            set_change(ui.set_row, pre ? pre : algo);
        if (down >> B_SAVE & 1u) {
            if (jam_pick >= 0)
                jam_apply();
            else if (src_pick < 0 && ui.set_row == SR_SCAN)
                usb_scan();
            else
                source_apply();
        }
        break;
    case PG_DIAG:
        if (down >> B_SEL & 1u) {
            dg_reset();
            app_say("DIAG", "COUNTING FROM NOW");
        }
        break;
    }
    if (btn || up || keys || ku || k1 || k2 || k3 || algo || sel || pre)
        ui.redraw = 1;
}
/* ------------------------------------------------------------------ the screen --- */
#define C_RED RGB(232, 76, 60)
#define C_GREEN RGB(80, 220, 120)
#define C_ORANGE RGB(255, 150, 40)
#define C_BLUE RGB(40, 150, 255)
#define C_MEM RGB(240, 40, 40)
static const uint16_t C_HOT[8] = {RGB(60, 220, 90), RGB(255, 150, 40), RGB(70, 140, 255), RGB(250, 220, 60),
                                  RGB(60, 220, 230), RGB(230, 80, 220), RGB(240, 70, 70), RGB(160, 110, 255)};

static void text_right(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text(x - text_w(f, s), y, f, s, c);
}
static int32_t tag(int32_t x, int32_t y, const char *s, int on, uint16_t col)   /* a switch: filled when on */
{
    int32_t w = text_w(&FONT_XS, s) + 10;
    cv_rect(x, y, w, 17, on ? col : C_LINE);
    cv_text(x + 5, y + 1, &FONT_XS, s, on ? C_BLACK : C_GRAY);
    return x + w + 4;
}
static void draw_header(void)
{
    static const char *const PG[] = {"", "BROWSE", "SETTINGS", "DIAGNOSTICS"};
    double f;
    int i, b;
    cv_begin(240, 22, C_BLACK);
    if (plat_ms() < ui.msg_until) {
        int32_t x = cv_text(6, 3, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 7, 4, &FONT_XS, ui.msg[1], C_HI);
    } else {
        int deck_jam = jam_on && ui.page == PG_DECK;
        int32_t x = cv_text(6, 3, &FONT_B, deck_jam ? jam_word() : APP_NAME,
                            !deck_jam ? C_BLUE : jam_leads() ? C_ORANGE : sy.on ? C_GREEN : C_GRAY);
        if (deck_jam && fade.from) {     /* on a fader: our number there and our volume */
            char n[16];
            uint32_t pc = (fade.gain * 100u + FADE_FULL / 2u) / FADE_FULL;
            sput(put_int(sput(fade.no ? put_int(n, fade.no) : sput(n, "-"), ":"), (int32_t)pc), "%");
            cv_text(x + 6, 4, &FONT_XS, n, !fade_heard(&fade, plat_ms()) || !pc ? C_RED : C_HI);
        } else if (deck_jam && jam.npeers) {
            char n[8];
            put_int(sput(n, "+"), jam.npeers);
            cv_text(x + 6, 4, &FONT_XS, n, C_HI);
        }
        cv_text(x + 8, 4, &FONT_XS, PG[ui.page], C_GRAY);
        if (ui.page == PG_DECK) {        /* the bar's four beats */
            b = D->rekordbox_id ? bar_beat(D, deck_position(D, now_s()), &f) : 0;
            for (i = 0; i < 4; i++)
                cv_rect(142 + i * 24, 7, 20, 8, i + 1 == b ? (i ? C_HI : C_RED) : C_LINE);
        }
    }
    cv_rect(0, 21, 240, 1, C_LINE);
    cv_blit(0, 0);
}

/* the deck: the title and artist (22), the scrolling waveform (60), the whole track (132), the BPM, the tempo and the
 * time (158), the switches and the pads (208) */
#define SW_H 70
#define SW_C 120
#define WV_X 4
#define WV_W 232
#define WV_H 16
static int32_t wv_x(double ms)
{
    return WV_X + clamp((int32_t)(ms / (D->track.dur_s * 1000.0) * WV_W), 0, WV_W - 1);
}
static void draw_title(void)
{
    char k[8];
    cv_begin(240, 38, C_BLACK);
    if (!D->rekordbox_id) {
        cv_text(6, 3, &FONT_B, "NO TRACK", C_GRAY);
        cv_text(6, 21, &FONT_XS, lib.state == LIB_READY ? "HOME: CHOOSE A TRACK" : lib.state == LIB_FAILED ? lib.why :
                set.drives ? "PLUG IN A USB STICK" : "START THE PLAYER ON THE COMPUTER", C_HI);
    } else {
        cv_text(6, 3, &FONT_B, D->track.title, C_WHITE);
        cv_text(6, 21, &FONT_XS, D->track.artist, C_GRAY);
        if (D->track.has_key) {
            djl_key_name(D->track.key, k);
            cv_rect(236 - text_w(&FONT_XS, k) - 6, 20, 80, 18, C_BLACK);
            text_right(236, 21, &FONT_XS, k, C_ORANGE);
        }
    }
    cv_blit(0, 22);
}
static uint16_t sw_color(int32_t v, int played)
{
    uint32_t r = (uint32_t)v >> 13 & 7u, g = (uint32_t)v >> 10 & 7u, b = (uint32_t)v >> 7 & 7u, s = played ? 20u : 36u;
    return RGB(r * s, g * s, b * s);
}
/* the waveform's canvas is half its height (the radio's memory): drawn twice, sw_y the half's first row */
static int32_t sw_y;
static void sw_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    int32_t a = clamp(y - sw_y, 0, SW_H / 2), b = clamp(y - sw_y + h, 0, SW_H / 2);
    if (b > a)
        cv_rect(x, a, w, b - a, c);
}
static void mark(double ms, double pos, double pxms, int32_t y, char name, uint16_t c)   /* a flag on the waveform */
{
    double fx = (ms - pos) * pxms;
    int32_t x;
    char t[2] = {name, 0};
    if (fx < -SW_C || fx > 239 - SW_C)
        return;
    x = SW_C + (int32_t)fx;
    sw_rect(x, 0, 1, SW_H, c);
    if (name) {
        sw_rect(x, y, 12, 14, c);
        cv_text(x + 3, y - 1 - sw_y, &FONT_XS, t, C_BLACK);
    } else
        sw_rect(x - 3, y, 7, 4, c);
}
static int32_t sw_x(double ms, double pos, double pxms)   /* a time's column, kept on the screen */
{
    double x = SW_C + (ms - pos) * pxms;
    return x < 0 ? 0 : x > 240 ? 240 : (int32_t)x;
}
static uint8_t sw_hgt[240];
static uint16_t sw_pix[240];              /* each column, worked out once for both halves */
static void draw_wave_half(void)
{
    const scroll_t *s = &sc[0];
    const grid_t *g = &D->track.grid;
    double pos = deck_position(D, now_s()), ce = pos * 0.15, k = (double)SPAN[set.zoom] / 240.0, pxms = 0.15 / k;
    int32_t x, bi, j, nb = set.zoom == 2 ? 24 : set.zoom ? 14 : 8;
    int n;
    cv_begin(240, SW_H / 2, C_BLACK);
    if (!D->rekordbox_id) {
        sw_rect(0, SW_H / 2, 240, 1, C_LINE);
        cv_blit(0, (uint32_t)(60 + sw_y));
        return;
    }
    if (D->has_loop && D->loop_end_ms > D->loop_start_ms) {
        int32_t a = sw_x(D->loop_start_ms, pos, pxms), b = sw_x(D->loop_end_ms, pos, pxms);
        if (b > a)
            sw_rect(a, 0, b - a, SW_H, D->looping ? (rolling ? RGB(80, 40, 0) : RGB(12, 64, 28)) : RGB(28, 28, 28));
    }
    bi = g->n ? grid_index_at(g, pos) : -1;
    for (j = bi - nb; g->n && j <= bi + nb; j++)
        if (j >= 0 && (uint32_t)j < g->n) {
            int one = grid_bar(g, (uint32_t)j) == 1;
            x = SW_C + (int32_t)(((double)grid_time(g, (uint32_t)j) - pos) * pxms);
            if (x < 0 || x > 239)
                continue;
            if (one)
                sw_rect(x, 0, 1, SW_H, C_LINE);
            sw_rect(x, 0, 1, one ? 7 : 4, one ? C_RED : C_GRAY);
            sw_rect(x, SW_H - (one ? 7 : 4), 1, one ? 7 : 4, one ? C_RED : C_GRAY);
        }
    if (s->id && s->id == D->rekordbox_id)
        for (x = 0; x < 240; x++) {
            if (sw_y) {
                if (sw_hgt[x])
                    sw_rect(x, SW_H / 2 - sw_hgt[x], 1, 2 * sw_hgt[x], sw_pix[x]);
                continue;
            }
            int32_t e0 = (int32_t)(ce + (x - SW_C) * k), e1 = (int32_t)(ce + (x + 1 - SW_C) * k), e, v, best = -1;
            uint32_t h = 0;
            if (e1 <= e0)
                e1 = e0 + 1;
            for (e = e0; e < e1; e++)
                if ((v = sc_at(s, e)) >= 0 && ((uint32_t)v >> 2 & 31u) >= h)
                    h = (uint32_t)v >> 2 & 31u, best = v;
            h = (h * (SW_H / 2 - 9) + 15u) / 31u;
            sw_hgt[x] = (uint8_t)(best >= 0 ? h : 0);
            sw_pix[x] = best >= 0 ? sw_color(best, x < SW_C) : 0;
            if (best >= 0 && h)
                sw_rect(x, SW_H / 2 - (int32_t)h, 1, 2 * (int32_t)h, sw_pix[x]);
        }
    else
        sw_rect(0, SW_H / 2, 240, 1, C_LINE);
    for (n = 0; n < D->track.ncues; n++)
        mark(D->track.cues[n], pos, pxms, SW_H - 4, 0, C_MEM);
    if (D->has_cue_point)
        mark(D->cue_point_ms, pos, pxms, SW_H - 9, 0, C_ORANGE);
    for (n = 0; n < 8; n++)
        if (D->track.hot_set >> n & 1u)
            mark(D->track.hot[n], pos, pxms, 0, (char)('A' + n), C_HOT[n]);
    sw_rect(SW_C - 1, 0, 3, SW_H, C_BLACK);
    sw_rect(SW_C, 0, 1, SW_H, C_WHITE);
    if (au_text(0)[0]) {
        sw_rect(6, 26, text_w(&FONT_XS, au_text(0)) + 10, 18, C_BLACK);
        cv_text(11, 28 - sw_y, &FONT_XS, au_text(0), au_state(0) == AU_FAILED ? C_ORANGE : C_WHITE);
    }
    cv_blit(0, (uint32_t)(60 + sw_y));
}
static void draw_wave(void)
{
    sw_y = 0;
    draw_wave_half();
    sw_y = SW_H / 2;
    draw_wave_half();
    sw_y = 0;
}
static void draw_whole(void)             /* the whole track, its points, the loop; slipping: where it would be */
{
    double t = now_s(), pos = deck_position(D, t);
    int32_t x, ph;
    uint32_t c;
    int n;
    cv_begin(240, 24, C_BLACK);
    if (D->rekordbox_id && D->track.dur_s > 0) {
        ph = wv_x(pos);
        if (wave_n[0] && wave[0])
            for (x = 0; x < WV_W; x++) {
                uint32_t c0 = (uint32_t)x * wave_n[0] / WV_W, c1 = (uint32_t)(x + 1) * wave_n[0] / WV_W, h = 0;
                for (c = c0; (c < c1 || c == c0) && c < wave_n[0]; c++)
                    if (wave[0][c] > h)
                        h = wave[0][c];
                h = (h * WV_H + 15u) / 31u;
                if (h)
                    cv_rect(WV_X + x, 4 + WV_H - (int32_t)h, 1, (int32_t)h, WV_X + x < ph ? C_DIM : C_BLUE);
            }
        if (D->has_loop && D->loop_end_ms > D->loop_start_ms) {
            int32_t a = wv_x(D->loop_start_ms), b = wv_x(D->loop_end_ms) + 1;
            cv_rect(a, 21, b - a > 2 ? b - a : 2, 3, D->looping ? C_GREEN : C_DIM);
        }
        for (n = 0; n < D->track.ncues; n++)
            cv_rect(wv_x(D->track.cues[n]) - 1, 21, 3, 3, C_MEM);
        for (n = 0; n < 8; n++)
            if (D->track.hot_set >> n & 1u)
                cv_rect(wv_x(D->track.hot[n]) - 1, 0, 3, 3, C_HOT[n]);
        if (D->has_cue_point)
            cv_rect(wv_x(D->cue_point_ms), 3, 1, 18, C_ORANGE);
        if (slipping || rolling)
            cv_rect(wv_x(deck_position(rolling ? &under : &slipd, t)), 0, 2, 24, C_HI);
        cv_rect(ph, 0, 2, 24, C_WHITE);
    }
    cv_blit(0, 132);
}
static void draw_numbers(void)           /* BPM and tempo, large; the time */
{
    char t[16], *q;
    double pos = deck_position(D, now_s()), left = D->track.dur_s * 1000.0 - pos;
    int bend = tempo.key ? tempo.key : tempo.jog;
    int32_t x;
    cv_begin(240, 48, C_BLACK);
    if (D->rekordbox_id) {
        put_fix(t, (int32_t)djl_round(base_bpm() * 100), 2);
        x = cv_text(6, 1, &FONT_M, t, C_WHITE);
        cv_text(x + 4, 8, &FONT_XS, "BPM", C_GRAY);
    }
    q = sput(t, tempo.base > 0 ? "+" : "");
    sput(put_fix(q, tempo.base, 2), "%");
    text_right(236, 1, &FONT_M, t, bend ? C_ORANGE : tempo.base ? C_HI : C_WHITE);
    if (D->rekordbox_id) {
        if (set.remain) {
            t[0] = '-';
            put_time(t + 1, (int32_t)(left > 0 ? left : 0));
        } else
            put_time(t, (int32_t)pos);
        x = cv_text(6, 29, &FONT_B, t, set.remain && left < 30000 ? C_RED : C_AMB);
        cv_text(x + 7, 30, &FONT_XS, set.remain ? "LEFT" : "PLAYED", C_GRAY);
        if (rolling) {
            q = sput(t, "ROLL ");
            if (rolling < 16)
                put_int(sput(q, "1/"), 16 / rolling);
            else
                put_int(q, rolling / 16);
            text_right(236, 29, &FONT_B, t, C_ORANGE);
        } else if (D->loop_in)
            text_right(236, 29, &FONT_B, "LOOP IN", C_GREEN);
        else if (D->has_loop) {
            put_beats(sput(t, "LOOP "), loop_x8(D));
            text_right(236, 29, &FONT_B, t, D->looping ? C_GREEN : C_GRAY);
        } else {
            put_int(sput(t, "JUMP "), JUMPS[set.jump]);
            text_right(236, 30, &FONT_XS, t, C_GRAY);
        }
    }
    cv_blit(0, 158);
}
static void draw_switches(void)
{
    int32_t x = 4, i;
    cv_begin(240, 32, C_BLACK);
    x = tag(x, 1, D->cue_playing ? "CUE" : D->playing ? "PLAY" : "PAUSE", D->rekordbox_id && D->playing, C_GREEN);
    x = tag(x, 1, "KEY LOCK", set.keylock, C_HI);
    x = tag(x, 1, "SLIP", ui.slip, slipping ? C_RED : C_BLUE);
    tag(x, 1, "QUANT", set.quant, C_ORANGE);
    for (i = 0; i < 8; i++)              /* the pads A..H */
        cv_rect(5 + i * 29, 23, 26, 5, D->track.hot_set >> i & 1u ? C_HOT[i] : C_LINE);
    cv_blit(0, 208);
}
static uint32_t mix(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
static void draw_deck(void)              /* (each part only when it changed) */
{
    static uint32_t was[5];
    double pos = deck_position(D, now_s());
    uint32_t st = mix(mix(mix(2166136261u, D->gen), (uint32_t)au_state(0)), (uint32_t)lib.state * 8u + set.drives),
             pts = mix(mix(mix(st, (uint32_t)D->cue_point_ms), (uint32_t)D->loop_start_ms), (uint32_t)D->loop_end_ms),
             h[5];
    int k;
    pts = mix(mix(pts, D->track.ncues | (uint32_t)D->track.hot_set << 8 | (uint32_t)rolling << 16 | (uint32_t)slipping << 24 |
                           (uint32_t)D->looping << 25 | (uint32_t)D->has_loop << 26 | (uint32_t)D->loop_in << 27 |
                           (uint32_t)D->has_cue_point << 28 | (uint32_t)set.zoom << 29), ui.points);
    h[0] = st;
    h[1] = mix(pts, (uint32_t)pos);
    h[2] = mix(mix(pts, (uint32_t)(pos / 250)), slipping || rolling ? plat_ms() / 200u : 0u);
    h[3] = mix(mix(mix(pts, (uint32_t)(pos / 100)), (uint32_t)tempo.base),
               (uint32_t)(tempo.key + 2) | (uint32_t)(tempo.jog + 2) << 4 | (uint32_t)set.remain << 8 | (uint32_t)set.jump << 9);
    h[4] = mix(pts, (uint32_t)(D->playing | D->cue_playing << 1 | set.keylock << 2 | ui.slip << 3 | set.quant << 4));
    for (k = 0; k < 5; k++) {
        if (h[k] == was[k] && !ui.full && !(k == 1 && sc_dirty))
            continue;
        was[k] = h[k];
        switch (k) {
        case 0: draw_title(); break;
        case 1: draw_wave(); sc_dirty = 0; break;
        case 2: draw_whole(); break;
        case 3: draw_numbers(); break;
        default: draw_switches();
        }
    }
}

static void footer(const char *a)
{
    cv_begin(240, 20, C_BLACK);
    cv_text(6, 3, &FONT_XS, a, C_GRAY);
    cv_blit(0, 220);
}
static const char *usbh_text(void);
static const char *usbh_why(char *t);
static uint8_t lib_pending;              /* rows on the screen not read yet: drawn again soon */
static void draw_browse(void)
{
    char t[48];
    int r, read = 0;
    uint32_t n = lib_rows(), top;
    cv_begin(240, 20, C_BLACK);
    if (lib.state == LIB_READY) {
        ascii(t, 34, lib_where());
        if (lib.tracks && lib.sort && lib.ord) {
            t[20] = 0;
            sput(t + strlen(t), lib.sort == PDB_BY_BPM ? " / BPM" : " / ARTIST");
        }
        cv_text(6, 2, &FONT_XS, t, C_HI);
        if (lib.tracks) {
            sput(put_int(t, (int32_t)n), n == 1 ? " TRACK" : " TRACKS");
            text_right(234, 2, &FONT_XS, t, C_GRAY);
        }
    } else
        cv_text(6, 2, &FONT_XS, lib.state == LIB_FAILED ? lib.why : lib.state == LIB_STARTING ? "READING..." :
                !set.drives ? "WAITING FOR THE COMPUTER" : "PLUG IN A USB STICK",
                lib.state == LIB_FAILED ? C_RED : C_GRAY);
    cv_blit(0, 24);
    if (lib.state != LIB_READY) {
        char u[64];
        sput(sput(u, "USB: "), usbh_text());
        cv_begin(240, 48, C_BLACK);
        cv_text(6, 0, &FONT_XS, u, C_AMB);
        cv_text(6, 16, &FONT_XS, drive_diag()[0] ? drive_diag() : "DRIVE: -", C_HI);
        cv_text(6, 32, &FONT_XS, usbh_why(u), C_GRAY);
        cv_blit(0, 46);
        footer(set.drives ? "SEL: RESCAN   GLO: SETTINGS   HOME: DECK" : "GLO: STICK OR COMPUTER   HOME: DECK");
        return;
    }
    top = lib.pick > VIS / 2 ? (uint32_t)lib.pick - VIS / 2 : 0;
    if (n > VIS && top + VIS > n)
        top = n - VIS;
    if (n <= VIS)
        top = 0;
    if (lib.tracks && lib.vis[0].i != top) {   /* scrolled: the rows already read move with it */
        static __typeof__(lib.vis[0]) old[VIS];
        uint8_t ok[VIS];
        int j;
        memcpy(old, lib.vis, sizeof old);
        memcpy(ok, lib.vis_ok, sizeof ok);
        for (r = 0; r < VIS; r++) {
            lib.vis_ok[r] = 0;
            lib.vis[r].i = top + (uint32_t)r;
            for (j = 0; j < VIS; j++)
                if (ok[j] && old[j].i == top + (uint32_t)r) {
                    lib.vis[r] = old[j];
                    lib.vis_ok[r] = 1;
                }
        }
    }
    lib_pending = 0;
    for (r = 0; r < VIS; r++) {
        uint32_t i = top + (uint32_t)r;
        int lit = (int32_t)i == lib.pick;
        uint16_t bg = lit ? C_LINE : C_BLACK;
        cv_begin(240, 21, bg);
        if (i < n && !lib.tracks) {
            int p = lib_child((int)i);
            ascii(t, sizeof t, p >= 0 ? lib.db.pl[p].name : "ALL TRACKS");
            if (p >= 0 && lib.db.pl[p].folder) {
                cv_rect(8, 5, 6, 3, C_ORANGE);
                cv_rect(8, 7, 13, 8, C_ORANGE);
            }
            cv_text(27, 3, &FONT_XS, t, lit ? C_WHITE : C_AMB);
        } else if (i < n) {
            if ((!lib.vis_ok[r] || lib.vis[r].i != i) && !read && (au_slack() || lit)) {
                lib_row(r, i);           /* (one row a frame, while the sound has bytes enough ahead: playback first) */
                read = 1;
            }
            if (lib.vis_ok[r] && lib.vis[r].i == i) {
                cv_text(6, 3, &FONT_XS, lib.vis[r].title, lit ? C_WHITE : C_AMB);
                cv_rect(162, 0, 78, 21, bg);
                cv_text(168, 3, &FONT_XS, lib.vis[r].key, C_ORANGE);
                put_fix(t, (int32_t)(lib.vis[r].bpm100 / 10u), 1);
                text_right(235, 3, &FONT_XS, t, C_GRAY);
            } else {
                cv_text(6, 3, &FONT_XS, "...", C_DIM);
                lib_pending = 1;
            }
        } else if (lib.tracks)
            lib.vis_ok[r] = 0;
        cv_blit(0, (uint32_t)(45 + 19 * r));
    }
    footer(lib.tracks ? "SAVE: LOAD   OCT-: BACK   SEL: SORT" : "SAVE: OPEN   OCT-: BACK   HOME: DECK");
}
static void draw_set(void)
{
    static const char *const NAME[SET_ROWS] = {"MUSIC FROM", "JAM", "BEAT JUMP", "TIME SHOWN", "WAVEFORM", "USB STICK"};
    static const char *const ZN[] = {"CLOSE", "NORMAL", "WIDE"};
    char t[32];
    int r;
    for (r = 0; r < SET_ROWS; r++) {
        int lit = r == ui.set_row;
        cv_begin(240, 24, lit ? C_LINE : C_BLACK);
        cv_text(10, 4, &FONT_XS, NAME[r], lit ? C_WHITE : C_GRAY);
        if (r == SR_SOURCE)
            sput(t, src_pick >= 0 ? (src_pick ? "USB STICK: PRESS SAVE" : "COMPUTER: PRESS SAVE")
                                  : set.drives ? "USB STICK" : "COMPUTER");
        else if (r == SR_JAM) {
            static const char *const JN[] = {"OFF", "HOST", "JOIN"};
            sput(sput(t, JN[jam_pick >= 0 ? jam_pick : set.jam]), jam_pick >= 0 ? ": PRESS SAVE" : "");
        } else if (r == SR_JUMP)
            sput(put_int(t, JUMPS[set.jump]), JUMPS[set.jump] == 1 ? " BEAT" : " BEATS");
        else if (r == SR_SCAN)
            sput(t, set.drives ? "RESCAN: PRESS SAVE" : "-");
        else
            sput(t, r == SR_TIME ? (set.remain ? "LEFT" : "PLAYED") : ZN[set.zoom]);
        text_right(230, 4, &FONT_XS, t, lit ? C_HI : C_AMB);
        cv_blit(0, (uint32_t)(26 + 24 * r));
    }
    cv_begin(240, 48, C_BLACK);
    cv_text(10, 0, &FONT_XS, "SELECT: ROW    PRESET: CHANGE", C_GRAY);
    cv_text(10, 16, &FONT_XS, "FROM DJ-FM 1500 BY F. OUTON, MPL-2.0", C_DIM);
    cv_text(10, 32, &FONT_XS, "NOT AFFILIATED WITH PIONEER DJ", C_DIM);
    cv_blit(0, 171);
    footer("GLO: DIAGNOSTICS   HOME: DECK");
}
/* the heap's largest free block (a few mallocs, each given back): what a buffer more could take */
static uint32_t heap_largest(void)
{
    uint32_t lo = 0, hi = 262144u;
    while (hi - lo > 1024u) {
        uint32_t mid = (lo + hi) / 2u;
        void *p = malloc(mid);
        if (p)
            free(p), lo = mid;
        else
            hi = mid;
    }
    return lo;
}

/* the diagnostics: what makes the sound skip (the drive's reads, the decks' buffers, the loop, the heap, USB) */
#define DG_LINES 12
static char dg_txt[DG_LINES][64];
static uint16_t dg_col[DG_LINES];
static void draw_diag(void)
{
    char *q;
    uint32_t secs = (plat_ms() - dg.since) / 1000u, cap, k;
    int n = 0, i;
    q = sput(put_int(dg_txt[n], (int32_t)secs), " S SINCE SEL   ");
    sput(put_int(q, (int32_t)(secs ? dg.frames / secs : 0)), " LOOPS/S");
    dg_col[n++] = C_GRAY;
    for (k = 0; k < NDECK; k++) {            /* each deck: the skips, its least decoded ahead, its window */
        uint32_t ahead = au_dg_window((int)k, &cap);
        int32_t least = au_dg.least[k];
        q = sput(put_int(sput(dg_txt[n], "DECK "), (int32_t)k + 1), "  SKIPS ");
        q = put_int(q, (int32_t)au_dg.skips[k]);
        q = sput(q, "  LEAST ");
        q = put_int(q, least >= (int32_t)AU_RING ? -1 : least * 1000 / 44100);
        q = sput(q, "MS  ");
        q = put_int(q, (int32_t)(ahead / 1024u));
        q = sput(q, "/");
        sput(put_int(q, (int32_t)(cap / 1024u)), "K");
        dg_col[n++] = au_dg.skips[k] ? C_RED : C_HI;
    }
    q = sput(put_int(sput(dg_txt[n], "READS "), (int32_t)dg.reads), "  AVG ");
    q = put_int(q, (int32_t)(dg.reads ? dg.read_ms * 10u / dg.reads : 0));   /* (tenths of a ms) */
    q = sput(q, "/10 MS  MAX ");
    sput(put_int(q, (int32_t)dg.read_max), " MS");
    dg_col[n++] = dg.read_max >= 100u ? C_ORANGE : C_HI;
    q = sput(put_int(sput(dg_txt[n], "READ FAILS "), (int32_t)dg.fails), "  SECTORS ");
    put_int(q, (int32_t)dg.sectors);
    dg_col[n++] = dg.fails ? C_RED : C_HI;
    q = sput(put_int(sput(dg_txt[n], "SLOW READS 50MS "), (int32_t)dg.slow[0]), "  200 ");
    q = sput(put_int(q, (int32_t)dg.slow[1]), "  500 ");
    put_int(q, (int32_t)dg.slow[2]);
    dg_col[n++] = dg.slow[1] || dg.slow[2] ? C_ORANGE : C_HI;
    q = sput(put_int(sput(dg_txt[n], "DROPS "), (int32_t)au_dg.drops), " RD ");   /* the skips, by what the loop was at */
    q = sput(put_int(q, (int32_t)au_dg.why[WH_SOUND_RD]), " LD ");
    q = sput(put_int(q, (int32_t)au_dg.why[WH_OTHER_RD]), " DE ");
    q = sput(put_int(q, (int32_t)au_dg.why[WH_DECODE]), " DR ");
    q = sput(put_int(q, (int32_t)au_dg.why[WH_DRAW]), " EL ");
    put_int(q, (int32_t)au_dg.why[WH_ELSE]);
    dg_col[n++] = au_dg.drops ? C_RED : C_HI;
    q = sput(put_int(sput(dg_txt[n], "LOOP MAX "), (int32_t)dg.loop_max), " MS   HEAP FREE ");
    sput(put_int(q, (int32_t)(heap_largest() / 1024u)), "K");
    dg_col[n++] = dg.loop_max >= 150u ? C_ORANGE : C_HI;
#ifndef PLAT_HOST
    {
        char u[64];
        sput(dg_txt[n], ud.n ? ud_text(u) : "USB: NO DEVICES TAKEN");
        dg_col[n++] = C_GREEN;
        if (hm.addr) {
            sput(dg_txt[n], hm_text(u));
            dg_col[n++] = C_HI;
        }
        if (msc.dev) {
            sput(sput(dg_txt[n], "DRIVE: "), msc_diag_text());
            dg_col[n++] = C_GRAY;
        }
    }
#endif
    if (jam_on) {
        static const char *const JS[] = {"ALONE", "LEADING", "FINDING", "LOCKED", "CARRYING"};
        q = sput(sput(sput(dg_txt[n], "JAM "), JS[jam.state]), " +");
        q = sput(put_int(q, jam.npeers), "  PING ");
        q = sput(put_fix(q, (int32_t)(jam.best_rtt / 100u), 1), "MS  OFF ");
        sput(put_fix(q, sy.err_us / 100, 1), "MS");
        dg_col[n++] = C_GREEN;
        q = sput(put_int(sput(dg_txt[n], "NET OUT "), (int32_t)jam_net_tx), "  IN ");
        q = sput(put_int(q, (int32_t)jam_net_rx), "  ERR ");
        q = sput(put_int(q, (int32_t)jam_net_err), "  SIGNAL ");
        put_int(q, plat_wifi_rssi());
        dg_col[n++] = jam_net_err ? C_ORANGE : C_HI;
    }
    for (i = 0; i < DG_LINES; i += 3) {  /* three lines a strip (the canvas: 48 rows) */
        int j;
        cv_begin(240, 48, C_BLACK);
        for (j = i; j < i + 3 && j < n; j++)
            cv_text(6, 1 + 16 * (j - i), &FONT_XS, dg_txt[j], dg_col[j]);
        cv_blit(0, (uint32_t)(24 + 16 * i));
    }
    footer("SEL: COUNT FROM NOW   GLO: BACK");
}

/* ------------------------------------------------------------------ the lights --- */
static void lights(void)
{
    uint32_t b = 0, k = 0, dim = 0, h;
    int i;
    b |= 1u << (ui.page == PG_DECK || ui.page == PG_BROWSE ? B_HOME : B_GLO);
    if (set.keylock)
        b |= 1u << B_ENV;
    if (ui.slip && (!slipping || plat_ms() / 200u & 1u))
        b |= 1u << B_LFO;                /* (blinking: the track runs on underneath) */
    if (D->playing)
        b |= 1u << B_PLAY;
    if (tempo.base)
        b |= 1u << B_SEQ;
    if (sy.on)
        b |= 1u << B_SEL;
    if (ui.grid_set)
        b |= 1u << B_EDIT;
    if (jam_on && jam_leads())
        b |= 1u << B_FX;
    *(set.quant ? &k : &dim) |= 1u << K_QUANT;
    if (D->rekordbox_id) {
        double c = D->cue_point_ms - deck_position(D, now_s()), fr;
        dim |= 1u << K_CUE | 1u << K_PLAY | 1u << K_NUDGE_DN | 1u << K_NUDGE_UP | 1u << K_BEAT_LOOP | 1u << K_JUMP_BACK |
               1u << K_JUMP_FWD | 1u << K_LOOP_IN | 1u << K_LOOP_HALF | 1u << K_LOOP_DOUBLE;
        if (D->playing) {                /* PLAY with the beat */
            int bb = bar_beat(D, deck_position(D, now_s()), &fr);
            if (!bb || fr < 0.3)
                k |= 1u << K_PLAY;
        }
        if (D->cue_playing || (!D->playing && D->has_cue_point && c > -3 && c < 3))
            k |= 1u << K_CUE;
        if (tempo.key)
            k |= 1u << (tempo.key > 0 ? K_NUDGE_UP : K_NUDGE_DN);
        if (D->loop_in || (D->looping && !rolling))
            k |= 1u << K_LOOP_IN;
        if (D->looping && !rolling)
            k |= 1u << K_LOOP_OUT | 1u << K_RELOOP | (loop_x8(D) == 32 ? 1u << K_BEAT_LOOP : 0u);
        else if (D->loop_in)
            dim |= 1u << K_LOOP_OUT;
        else if (D->has_loop)
            dim |= 1u << K_RELOOP;
        for (i = 0; i < 8; i++)          /* the pads: lit with a hot cue, dim without */
            *(D->track.hot_set >> i & 1u ? &k : &dim) |= 1u << HOTKEY[i];
        for (i = 0; i < NROLL; i++)
            *(ui.rollkey == i + 1 ? &k : &dim) |= 1u << ROLL[i].key;
    }
    dim &= ~k;
    h = mix(mix(b, k), dim);
    if (h != ui.light_h) {
        ui.light_h = h;
        plat_lights(b, k, ((1u << NB) - 1u) & ~b, dim, 1);
    }
}

/* ------------------------------------------------------------------ the output --- */
static int32_t fade_now = FADE_FULL;     /* the fader's volume as heard: a hard step takes 5 ms, or it would click */
#define FADE_STEP 19
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    const int32_t top = (1 << 22) - 1;
    uint32_t i;
    int32_t to = fade.id ? fade.gain : (int32_t)FADE_FULL;
    for (i = 0; i < 2u * n; i++)
        lr[i] = 0;
    if (mode != MODE_DECK)
        return;                          /* (the menu, the fader: no sound) */
    au_render(lr, n, master_q12);
    for (i = 0; i < 2u * n; i++)
        lr[i] = lr[i] > top ? top : lr[i] < -top ? -top : lr[i];
    if (to == (int32_t)FADE_FULL && fade_now == to)
        return;                          /* (no fader: the sound untouched) */
    for (i = 0; i < n; i++) {
        fade_now += to - fade_now > FADE_STEP ? FADE_STEP : to - fade_now < -FADE_STEP ? -FADE_STEP : to - fade_now;
        lr[2 * i] = ((lr[2 * i] >> 4) * fade_now) >> 8;
        lr[2 * i + 1] = ((lr[2 * i + 1] >> 4) * fade_now) >> 8;
    }
}
void app_yield(void)
{
    if (mode == MODE_DECK)
        au_yield();
}
void app_panic(void) {}

/* ------------------------------------------------------------------ the loop --- */
void app_init(void) {}
static void deck_ui_init(void)
{
    set_load();
    cr_init();
    deck_init(D, 1);
    D->master_tempo = set.keylock;
    if (set.jam)
        au_small();                      /* (the radio takes about 95 KB) */
    au_reserve(0, 0);                    /* (the sound's memory first, whole) */
    if (set.drives)
        usb_drives(1);
    jam_mem = heap_largest() / 1024u;
    jam_begin();
    page(PG_DECK);
    app_say(APP_NAME, set.jam == JM_HOST ? "JAM: HOST" : set.jam ? "JAM: JOIN" : "READY");
}

#include "fader.c"

/* ---- the menu: SELECT (or a knob beside it) turns, SAVE starts it */
#define PG_MENU 20
static void mode_start(int m)
{
    if (mset.mode != m || mset.again) {
        mset.mode = (uint8_t)m, mset.again = 0;
        plat_store_save(OBJ_MODE, &mset, sizeof mset);
    }
    ui.light_h = 0;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    if (m == MODE_FADER) {
        mode = MODE_FADER;
        fd_ui_init();
    } else {
        deck_ui_init();
        mode = MODE_DECK;                /* (the sound from here: its memory is there) */
    }
}
static void draw_menu(int pick)
{
    static const char *const NAME[2] = {"DJ DECK", "JAM FADER"};
    static const char *const WHAT[2] = {"PLAY TRACKS FROM A STICK OR COMPUTER", "CROSSFADE THE DECKS OF A JAM"};
    int k;
    cv_begin(240, 30, C_BLACK);
    fd_centre(0, 240, 6, &FONT_B, "CHOOSE A MODE", C_WHITE);
    cv_blit(0, 16);
    for (k = 0; k < 2; k++) {
        int lit = pick == MODE_DECK + k;
        uint16_t c = k ? C_ORANGE : C_BLUE;
        cv_begin(240, 48, C_BLACK);
        cv_rect(12, 0, 216, 48, lit ? c : C_LINE);
        fd_centre(12, 216, 5, &FONT_M, NAME[k], lit ? C_BLACK : C_GRAY);
        fd_centre(12, 216, 31, &FONT_XS, WHAT[k], lit ? C_BLACK : C_GRAY);
        cv_blit(0, (uint32_t)(62 + 62 * k));
    }
    cv_begin(240, 20, C_BLACK);
    fd_centre(0, 240, 3, &FONT_XS, "SELECT: CHOOSE     SAVE: START", C_GRAY);
    cv_blit(0, 204);
}
static void menu_input(void)
{
    uint32_t btn = plat_buttons(), down = btn & ~ui.btn;
    int32_t e = 0, i;
    for (i = 0; i < NE; i++) {
        int32_t t = plat_enc((int)i);
        if (i == EN_SELECT || i == EN_PRESET || i == EN_ALGO)
            e += t;
    }
    ui.btn = btn;
    ui.keys = plat_keys();
    if (e) {
        ui.set_row = e > 0 ? MODE_FADER : MODE_DECK;
        ui.redraw = 1;
    }
    if (down >> B_SAVE & 1u)
        ui.full = 1;                     /* (started by the next frame, not in here: it takes a while) */
}
static void menu_frame(void)
{
    midi_drop();
    menu_input();
    if (ui.full) {
        int m = ui.set_row;
        ui.set_row = 0;
        mode_start(m);
        return;
    }
    plat_lights(1u << B_SAVE, 0, ((1u << NB) - 1u) & ~(1u << B_SAVE), 0, 1);
    if (ui.redraw) {
        ui.redraw = 0;
        draw_menu(ui.set_row);
        if (ann_on())
            ann_say(ui.set_row == MODE_FADER ? "JAM FADER" : "DJ DECK", 0, ANN_NOW);
    }
}
void app_input_only(void)
{
    if (mode == MODE_DECK)
        input();
    else if (mode == MODE_FADER)
        fd_input();
    else
        menu_input();
}
void app_ui_init(void)
{
    mode_set_t s;
    pal[0] = RGB(34, 38, 50);            /* gfx.c's steps: slate greys, amber, cyan */
    pal[1] = RGB(84, 92, 112);
    pal[2] = RGB(160, 170, 190);
    pal[3] = RGB(214, 220, 232);
    pal[4] = RGB(90, 210, 255);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    if (plat_store_load(OBJ_MODE, &s, sizeof s) == (int)sizeof s && s.ver == MODE_VER &&
        (s.mode == MODE_DECK || s.mode == MODE_FADER))
        mset = s;
    if (mode || mset.again) {            /* (the screen again, or our own restart) */
        mode_start(mode ? mode : mset.mode);
        return;
    }
    ui.page = PG_MENU;
    ui.set_row = mset.mode;
    ui.btn = plat_buttons();             /* (a button held since power-on is no press) */
    ui.full = 0, ui.redraw = 1;
}

#ifndef PLAT_HOST
/* where felucca-bsp's last probe stopped (patches/0001: uh.why): the hub, its port and that port's status, the probes */
static const char *usbh_why(char *t)
{
    static const char *const W[] = {"", "NO DESCRIPTOR", "NO ADDRESS", "NO CONFIGURATION", "HUB: NO CONFIGURATION",
                                    "HUB: NO DESCRIPTOR", "HUB PORTS EMPTY", "LOW SPEED DEVICE", "PORT RESET FAILED",
                                    "PORT NOT ENABLED", "NOT TAKEN", "HUB: NO STATUS", "HUB BEHIND A HUB", "TAKEN"};
    static const char HX[] = "0123456789ABCDEF";
    char *q;
    int k;
    if (!uh.probes || !set.drives)
        return "";
    q = sput(t, uh.why < sizeof W / sizeof W[0] ? W[uh.why] : "?");
    if (uh.why == 1u && !uh.why_depth) {   /* the drive straight on the cable: why it did not answer, the tries */
        q = sput(q, uh.why_err == -1 ? " NO ANSWER" : uh.why_err == -2 ? " STALL" : uh.why_err == -3 ? " TIMEOUT" : " SHORT");
        q = put_int(sput(q, " X"), uh.why_try);
    }
    if (uh.why_port) {
        q = put_int(sput(q, " P"), uh.why_port);
        q = sput(q, " S");
        for (k = 12; k >= 0; k -= 4)
            *q++ = HX[(uh.why_st >> k) & 15u];
        *q = 0;
    }
    put_int(sput(q, " #"), uh.probes);
    return t;
}
#else
static const char *usbh_why(char *t) { (void)t; return ""; }
#endif

static int usbh_last = -1;             /* the USB host's last change (plat_usb_host_msg), for the screen */
static const char *usbh_text(void)
{
    static const char *const M[] = {"", "HOST ON", "HOST OFF", "DEVICE TAKEN", "NOTHING USABLE", "LOW SPEED: NO",
                                    "DEVICE LOST", "LOOKING AGAIN"};
    int st = plat_usb_host_state();
#ifndef PLAT_HOST
    if (set.drives && usb_trouble())     /* (plugged in, not answering) */
        return usb_trouble() == 1 ? "NO ANSWER, TRYING AGAIN" : "NO ANSWER. SEL: RESCAN";
#endif
    if (usbh_last > 0 && usbh_last < 8)
        return M[usbh_last];
    return st == USBH_OFF ? "PORT: COMPUTER" : st == USBH_LOOKING ? "LOOKING" : "CONNECTED";
}

static void drive_frame(void)
{
    int st, m = plat_usb_host_msg();
    if (scan_said) {
        scan_said = 0;
        usbh_last = 7;
        ui.redraw = 1;
    }
    if (m != USBH_MSG_NONE) {
        usbh_last = m == USBH_MSG_LOST && usbh_last == 7 ? 7 : m;   /* (the port started again by hand) */
        ui.redraw = 1;
    }
    st = drive_poll();
    if (st == 2 && lib.state == LIB_NONE) {
        lib.state = LIB_STARTING;
        ui.redraw = ui.full = 1;
        lib_open();
        ui.full = 1;
    } else if (st != 2 && (lib.state == LIB_READY || lib.state == LIB_STARTING)) {
        lib_close();
        app_say("USB", "MUSIC GONE");
        ui.full = 1;
    } else if (st != 2 && lib.state == LIB_FAILED && !st)
        lib.state = LIB_NONE;
#ifndef PLAT_HOST
    else if (st == 2 && lib.state == LIB_FAILED && set.drives && strcmp(lib.why, "NO MEMORY") && msc_try_other()) {
        lib.state = LIB_NONE;            /* (another of the hub's drives: its library looked for) */
        ui.full = 1;
    }
#endif
}

/* MIDI that comes in: not used, let go (a full ring holds the USB back, and with it the computer's drive) */
static void midi_drop(void)
{
    uint32_t pk;
    int port, n = 0;
    while (n++ < 256 && plat_midi_in(&pk, &port))
        ;
}

static void deck_frame(void);
void app_frame(void)
{
    if (mode == MODE_DECK)
        deck_frame();
    else if (mode == MODE_FADER)
        fd_frame();
    else
        menu_frame();
}
static void deck_frame(void)
{
    static uint32_t last_draw, last_frame;
    uint32_t now = plat_ms();
    if (last_frame && now - last_frame > dg.loop_max)
        dg.loop_max = now - last_frame;
    last_frame = now;
    dg.frames++;
    if (!dg.since)
        dg.since = now;
    midi_drop();
    input();
    dg_where = WH_ELSE;
#ifndef PLAT_HOST
    usbdev_frame(D->playing);
    if (ud.news) {
        char t[64];
        ud.news = 0;
        if (ud.n)
            app_say("USB", ud_text(t));
    }
#endif
    drive_frame();
    jam_frame();
    end_step();
    dg_where = WH_DECODE;
    au_step();
    dg_where = WH_ELSE;
    sc_serve();
    lights();
    if (ui.save_ms && (int32_t)(now - ui.save_ms) >= 0 && !D->playing) {   /* (the flash written only while paused) */
        ui.save_ms = 0;
        set_save();
    }
    if (ui.msg_until && now >= ui.msg_until)
        ui.msg_until = 0, ui.redraw = 1;
    if ((ui.page == PG_DECK || (ui.page == PG_BROWSE && lib_pending)) && now - last_draw >= 33u)
        ui.redraw = 1;
    if (now - last_draw >= (ui.page == PG_DIAG ? 500u : 1000u))
        ui.redraw = 1;
    if (ui.redraw && !ui.full && ui.page == PG_DECK &&
        (now - last_draw < 33u || (au_low() && now - last_draw < 200u)))
        return;                          /* (the sound short: the picture later) */
    if (ui.redraw) {
        ui.redraw = 0;
        last_draw = now;
        dg_where = WH_DRAW;
        if (ui.full)
            lcd_fill(0, 22, 240, 218, C_BLACK);
        draw_header();
        if (ui.page == PG_DECK)
            draw_deck();
        else if (ui.page == PG_BROWSE)
            draw_browse();
        else if (ui.page == PG_DIAG)
            draw_diag();
        else
            draw_set();
        ui.full = 0;
        dg_where = WH_ELSE;
    }
}

/* ----------------------------------------------------------- the host simulator --- */
#ifdef PLAT_HOST
/* "usbmac IMAGE FOLDER": a computer on the cable running fm1_drive.py, at the real one's speed (32 KB of data a second);
 * "usbmac out": gone */
static uint8_t mac_q[1 << 20];
static uint32_t mac_r, mac_w, mac_rate = 38;
static void mac_put(const uint8_t *f, uint32_t n)
{
    while (n--)
        mac_q[mac_w++ & (sizeof mac_q - 1u)] = *f++;
}
static void mac_data(uint8_t tag, uint32_t i, const uint8_t *b)
{
    uint8_t f[600] = {0xF0, 0x7D, 0x46, 0x44, 'D', tag, (uint8_t)i};
    uint32_t n = 7, j, k;
    for (j = 0; j < 512u; j += 7) {
        uint32_t g = n++;
        f[g] = 0;
        for (k = 0; k < 7u && j + k < 512u; k++)
            f[g] |= (uint8_t)((b[j + k] >> 7) << k), f[n++] = b[j + k] & 0x7Fu;
    }
    f[n++] = 0xF7;
    mac_put(f, n);
}
static uint32_t mac_b5(const uint8_t *p) { return p[0] | p[1] << 7 | p[2] << 14 | p[3] << 21 | (uint32_t)p[4] << 28; }
static int mac_send(const uint8_t *f, uint32_t n)
{
    uint8_t b[512];
    uint32_t i, j, k;
    if (!mac_img)
        return -1;
    if (f[4] == 'R' || f[4] == 'G') {
        FILE *h = f[4] == 'R' ? mac_img : mac_file[f[6] & 15];
        uint32_t off = f[4] == 'R' ? mac_b5(f + 6) * 512u : mac_b5(f + 7), c = f[n - 2];
        for (i = 0; i < c; i++) {
            memset(b, 0, sizeof b);
            if (h && !fseek(h, (long)(off + 512u * i), SEEK_SET) && !fread(b, 1, 512, h) && f[4] == 'R')
                printf("usbmac: a sector past the end\n");
            mac_data(f[5], i, b);
        }
    } else if (f[4] == 'O') {
        char p[512];
        uint8_t a[13] = {0xF0, 0x7D, 0x46, 0x44, 'S', f[5]};
        uint32_t z = 0, m = (uint32_t)strlen(mac_dir);
        FILE *h;
        strcpy(p, mac_dir);
        for (i = 6; i < n - 1u; i += 8)
            for (k = 0; k < 7u && i + 1 + k < n - 1u; k++)
                p[m++] = (char)(f[i + 1 + k] | (f[i] >> k & 1) << 7);
        p[m] = 0;
        h = fopen(p, "rb");
        if (h) {
            mac_nf = mac_nf % 14 + 1;
            if (mac_file[mac_nf])
                fclose(mac_file[mac_nf]);
            mac_file[mac_nf] = h;
            fseek(h, 0, SEEK_END), z = (uint32_t)ftell(h);
            a[6] = (uint8_t)mac_nf;
        } else
            printf("usbmac: no file %s\n", p);
        for (j = 0; j < 5; j++)
            a[7 + j] = z >> (7 * j) & 0x7Fu;
        a[12] = 0xF7;
        mac_put(a, 13);
    }
    return 0;
}
/* "jampeer lead BPM1000 [PHASE_MS]": another unit, leading; "jampeer follow"; "jampeer lead_take"; "jampeer tempo B"; "jampeer out" */
static jam_t jp;
static int jp_on;
static fade_tx_t fp;                     /* "fader on", "fader LEFT RIGHT POS" (us: 1), "fader out" */
static int fp_on;
static uint32_t jp_us(void) { return plat_ms() * 1000u + 123456789u; }
static void jam_sim(void)
{
    static struct { uint32_t due; uint8_t to, b[JAM_LEN]; } q[64];
    static int nq;
    uint8_t b[JAM_LEN];
    int i;
    if (!jam_sim_up)
        return;
    for (i = 0; i < nq;)
        if ((int32_t)(plat_ms() - q[i].due) >= 0) {
            if (q[i].to)
                jam_recv(&jp, q[i].b, JAM_LEN, jp_us());
            else
                jam_net_in(q[i].b, JAM_LEN);
            q[i] = q[--nq];
        } else
            i++;
    while (jam_net_out(b))
        if (nq < 64 && jp_on)
            q[nq].due = plat_ms() + 2u + (uint32_t)rand() % 9u, q[nq].to = 1, memcpy(q[nq++].b, b, JAM_LEN);
    while (fp_on && fade_send(&fp, plat_ms(), b))
        if (nq < 64)
            q[nq].due = plat_ms() + 2u + (uint32_t)rand() % 9u, q[nq].to = 0, memcpy(q[nq++].b, b, JAM_LEN);
    while (jp_on && jam_step(&jp, jp_us(), b))
        if (nq < 64)
            q[nq].due = plat_ms() + 2u + (uint32_t)rand() % 9u, q[nq].to = 0, memcpy(q[nq++].b, b, JAM_LEN);
}
#include "fader_sim.c"
void app_host_reboot(void) { mode = MODE_NONE; mset.again = 0; mset.mode = MODE_DECK; }
int app_host_waits(void) { return mac_img != 0; }
void app_host_ms(void)
{
    uint32_t i, s;
    if (mode == MODE_FADER) {
        fd_host_ms();
        return;
    }
    jam_sim();
    if (mac_img && plat_ms() % 1000u == 0) {
        uint8_t h[11] = {0xF0, 0x7D, 0x46, 0x44, 'H'};
        fseek(mac_img, 0, SEEK_END), s = (uint32_t)(ftell(mac_img) / 512);
        for (i = 0; i < 5; i++)
            h[5 + i] = s >> (7 * i) & 0x7Fu;
        h[10] = 0xF7;
        mac_put(h, 11);
    }
    for (i = 0; i < mac_rate && mac_r != mac_w; i++)
        app_sysex_byte(mac_q[mac_r++ & (sizeof mac_q - 1u)]);
}
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)c, (void)d;
    if (mode == MODE_FADER)
        return fd_host_cmd(cmd, a, b, c, d);
    if (!strcmp(cmd, "jampeer")) {
        if (!strcmp(a, "out"))
            jp_on = 0;
        else if (!strcmp(a, "tempo"))
            jam_tempo(&jp, (uint32_t)atoi(b));
        else if (!strcmp(a, "take"))
            jam_take_lead(&jp);
        else if (!strcmp(a, "say"))      /* playing: 1, 0 */
            jam_say(&jp, atoi(b), "BEAT 1");
        else {
            jam_init(&jp, 5, JAM_DRUMS, "DRUMS", jp_us());
            jp_on = jam_sim_up = 1;
            jam_say(&jp, 1, "BEAT 1");
            if (!strcmp(a, "lead"))
                jam_take_lead(&jp), jam_lead_timeline(&jp, jp_us(), 0, (uint32_t)atoi(b));
        }
        return 1;
    }
    if (!strcmp(cmd, "fader")) {
        jam_sim_up = 1;
        fp_on = strcmp(a, "out") != 0;
        fp.id = 0xF0001234u, fp.deck[0] = jam.id, fp.deck[1] = 77u;
        if (!strcmp(a, "on"))
            fp.on = 0;
        else if (fp_on)
            fp.on = 1, fp.left = (uint8_t)atoi(a), fp.right = (uint8_t)atoi(b), fp.pos = (uint8_t)atoi(c);
        fade_changed(&fp);
        return 1;
    }
    if (!strcmp(cmd, "usbmac")) {
        if (mac_img)
            fclose(mac_img), mac_img = 0;
        mac_r = mac_w;
        if (strcmp(a, "out")) {
            mac_img = fopen(a, "rb");
            strcpy(mac_dir, b);
            if (!mac_img)
                printf("usbmac: no image %s\n", a);
        }
        return 1;
    }
    if (strcmp(cmd, "usbdisk"))
        return 0;
    if (disk)
        fclose(disk), disk = 0;
    disk_on = 0;
    if (strcmp(a, "out")) {
        disk = fopen(a, "rb");
        if (!disk)
            printf("usbdisk: no file %s\n", a);
        disk_on = disk != 0;
    }
    return 1;
}
int app_expect(const char *what, int *got)
{
    double t = now_s(), pos = deck_position(D, t);
    if (!strcmp(what, "mode")) { *got = mode; return 1; }
    if (!strcmp(what, "menu_pick")) { *got = mode ? 0 : ui.set_row; return 1; }
    if (mode == MODE_FADER)
        return fd_expect(what, got);
    if (!strcmp(what, "lib")) *got = lib.state;
    else if (!strcmp(what, "tracks")) *got = (int)lib_count();
    else if (!strcmp(what, "rows")) *got = (int)lib_rows();
    else if (!strcmp(what, "in_tracks")) *got = lib.tracks;
    else if (!strcmp(what, "loaded")) *got = (int)D->rekordbox_id;
    else if (!strcmp(what, "playing")) *got = D->playing;
    else if (!strcmp(what, "cue_playing")) *got = D->cue_playing;
    else if (!strcmp(what, "grid")) *got = (int)D->track.grid.n;
    else if (!strcmp(what, "beat")) { double f; *got = bar_beat(D, pos, &f); }   /* 1..4 */
    else if (!strcmp(what, "grid_t0")) *got = (int)D->track.grid.t0;
    else if (!strcmp(what, "tempo")) *got = tempo.base;
    else if (!strcmp(what, "pitch100")) *got = (int)djl_round(D->pitch * 100);
    else if (!strcmp(what, "bpm100")) *got = (int)djl_round(base_bpm() * 100);
    else if (!strcmp(what, "position")) *got = (int)pos;
    else if (!strcmp(what, "under")) *got = (int)deck_position(&under, t);
    else if (!strcmp(what, "slip_pos")) *got = (int)deck_position(&slipd, t);
    else if (!strcmp(what, "cue")) *got = D->has_cue_point ? (int)D->cue_point_ms : -1;
    else if (!strcmp(what, "cues")) *got = D->track.ncues;
    else if (!strcmp(what, "hot_set")) *got = D->track.hot_set;
    else if (!strcmp(what, "looping")) *got = D->looping;
    else if (!strcmp(what, "has_loop")) *got = D->has_loop;
    else if (!strcmp(what, "loop_x8")) *got = loop_x8(D);
    else if (!strcmp(what, "loop_start")) *got = (int)D->loop_start_ms;
    else if (!strcmp(what, "loop_len")) *got = (int)(D->loop_end_ms - D->loop_start_ms);
    else if (!strcmp(what, "in_loop")) *got = pos >= D->loop_start_ms && pos < D->loop_end_ms;
    else if (!strcmp(what, "roll")) *got = rolling;
    else if (!strcmp(what, "jam")) *got = jam.state;
    else if (!strcmp(what, "peers")) *got = jam.npeers;
    else if (!strcmp(what, "sync")) *got = sy.on;
    else if (!strcmp(what, "mult")) *got = sy.mult;
    else if (!strcmp(what, "apart")) {   /* the track against the OTHER unit's beat, by its own clock: tenths of ms */
        int32_t q = 0;
        const grid_t *g = &D->track.grid;
        int32_t i = grid_index_at(g, pos);
        double f = (pos - grid_time(g, (uint32_t)i)) / beat_ms_at(D, pos);
        uint32_t b = ((uint32_t)i << 16) + (uint32_t)(f * 65536);
        b = sy.mult == 2 ? b * 2u : b;
        q = (int16_t)(uint16_t)(b - jam_beat(&jp, jp_us()));
        *got = (int)(q / 65536.0 * 60000.0 / (jp.line.mbpm / 1000.0) * 10);
    }
    else if (!strcmp(what, "bars")) {    /* the track's bar against the OTHER unit's, ms */
        int32_t b = 0;
        deck_bar(&b);
        *got = (int)(((int32_t)((uint32_t)b - jam_beat(&jp, jp_us())) << 14 >> 14) / 65536.0 * 60000000.0 / jp.line.mbpm);
    }
    else if (!strcmp(what, "gain")) *got = fade_now;
    else if (!strcmp(what, "deck_no")) *got = fade.no;
    else if (!strcmp(what, "slip")) *got = ui.slip;
    else if (!strcmp(what, "slipping")) *got = slipping;
    else if (!strcmp(what, "quant")) *got = set.quant;
    else if (!strcmp(what, "keylock")) *got = set.keylock;
    else if (!strcmp(what, "jump")) *got = JUMPS[set.jump];
    else if (!strcmp(what, "zoom")) *got = set.zoom;
    else if (!strcmp(what, "page")) *got = ui.page;
    else if (!strcmp(what, "wave")) *got = wave_n[0];
    else if (!strcmp(what, "heap_kb")) *got = (int)(heap_largest() / 1024u);
    else if (!strcmp(what, "window_kb")) *got = au ? (int)(au[0].in_cap / 1024u) : 0;
    else if (!strcmp(what, "pads")) { int i; *got = 0; for (i = 0; i < AU_PADS; i++) *got += pads[i].n != 0; }
    else if (!strcmp(what, "skips")) *got = (int)au_dg.skips[0];
    else if (!strcmp(what, "phase")) {   /* how far from the nearest beat, ms */
        const grid_t *g = &D->track.grid;
        int32_t i = grid_index_at(g, pos);
        double a = pos - grid_time(g, (uint32_t)(i < 0 ? 0 : i)), l = beat_ms_at(D, pos);
        *got = (int)(a > l / 2 ? a - l : a);
    }
    else if (!strcmp(what, "audio")) *got = au_state(0);   /* 4: ready (AU_READY) */
    else if (!strcmp(what, "audio_run")) *got = au && au[0].run;
    else if (!strcmp(what, "audio_err")) {   /* the render against the deck now, ms (in a loop: the short way round) */
        const au_t *v = au ? &au[0] : 0;
        if (!v || v->state != AU_READY)
            *got = 9999;
        else {
            double e = (double)(int32_t)(au_target(v, D) - au_map(v, v->r)) * 1000.0 / v->hz;
            if (D->looping) {
                double l = D->loop_end_ms - D->loop_start_ms;
                while (e > l / 2) e -= l;
                while (e < -l / 2) e += l;
            }
            *got = (int)e;
        }
    }
    else
        return 0;
    return 1;
}
#undef malloc
#undef free
#undef calloc
#endif
