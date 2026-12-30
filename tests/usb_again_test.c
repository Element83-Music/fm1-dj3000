/* SPDX-License-Identifier: MPL-2.0 */
/* A USB stick slow to answer, looked for again: the device's own code (felucca-bsp's USB host, app/usbmsc.c) on the
 * bsp's model of the USB controller (base/bsp/tests/usb_host_test.c), with a stick's bulk side added here. It shows
 * the logic; how a real stick behaves only a real FM-1 tells. */
#include <stdint.h>
int app_usb_other(uint8_t addr, uint8_t mps, const uint8_t *cfg, uint32_t len);
void app_usb_begin(void);
void plat_yield(void);
#define FELUCCA_USB_HOST_OTHER app_usb_other
#define FELUCCA_USB_HOST_BEGIN app_usb_begin
#define FELUCCA_USB_HOST_YIELD plat_yield
#define main bsp_main
#include "../base/bsp/tests/usb_host_test.c"
#undef main
static void au_idle(void) {}
#include "../app/usbmsc.c"

static uint32_t no_medium;               /* TEST UNIT READY fails "medium not present" this many times more */
static uint8_t cmd[16], phase;           /* 0 waits for a CBW, 1 data, 2 status */
void plat_yield(void)                    /* the stick's bulk endpoints */
{
    static uint8_t bad;
    uint8_t out[36] = {0}, n = 0;
    if (bus_dead || by_addr(common[0]) != &dev[STICK])
        return;
    if (regs[1][17] & 1u) {
        const uint8_t *c = ep_tadr[1];
        if (ep_cnt[1] != 31u || memcmp(c, "USBC", 4))
            return;
        memcpy(cmd, c + 15, 16);
        phase = c[8] ? 1 : 2;
        bad = 0;
        if (cmd[0] == 0 && no_medium)
            no_medium--, bad = 1;
        regs[1][17] = 0;
        return;
    }
    if (!(regs[1][20] & 0x20u) || !phase)
        return;
    if (phase == 1) {
        n = cmd[0] == 0x12 ? 36 : cmd[0] == 0x03 ? 18 : 8;
        if (cmd[0] == 0x03)
            out[2] = 2, out[12] = 0x3A;
        if (cmd[0] == 0x25)
            out[2] = 0x10, out[6] = 2;   /* 512-byte sectors */
        phase = 2;
    } else {
        memcpy(out, "USBS", 4);
        out[12] = bad;
        n = 13;
        phase = 0;
    }
    memcpy(ep_radr[1], out, n);
    regs[1][22] = n, regs[1][23] = 0;
    regs[1][20] = 1;
}

static void run(uint32_t ms, int busy)   /* the main loop */
{
    uint32_t t = fm1_ms;
    while (fm1_ms - t < ms) {
        fm1_ms++;
        usb_host_task(fm1_ms);
        usbdev_frame(busy);
        msc_poll();
    }
}
static void start(void)
{
    memset(&uh, 0, sizeof uh), memset(&uw, 0, sizeof uw), memset(&msc, 0, sizeof msc), memset(&ud, 0, sizeof ud);
    devices_init();
    no_medium = phase = bus_dead = 0;
    line_state = 0;
    usb_host_switch(1);
    run(500, 0);
}
static void plug(int in) { line_state = in ? 2u : 0u; root = in ? STICK : -1; }
#define OK(x) do { if (!(x)) { printf("FAIL %s:%d  %s\n", name, __LINE__, #x); return 1; } } while (0)
#define T(s) name = s; printf("      %s\n", s); start()

int main(void)
{
    const char *name;
    uint32_t r;
    T("a good stick is read at once");
    plug(1), run(3000, 0);
    OK(msc.ready && !uw.n && !usb_trouble());
    T("a stick that starts to answer late is read by itself");
    plug(1), bus_dead = 1, run(6000, 0);
    OK(!msc.ready && usb_trouble() == 1);
    bus_dead = 0, run(6000, 0);
    OK(msc.ready && !usb_trouble());
    T("the tries by itself end; a rescan by hand reads it");
    plug(1), bus_dead = 1, run(60000, 0);
    OK(usb_trouble() == 2 && uw.n == USB_AGAIN);
    r = root_resets, run(20000, 0);
    OK(root_resets == r);
    bus_dead = 0, run(10000, 0);
    OK(!msc.ready);
    usb_rescan(), run(3000, 0);
    OK(msc.ready && !usb_trouble());
    T("no tries while a track plays");
    plug(1), bus_dead = 1, run(3000, 1);
    r = root_resets, run(20000, 1);
    OK(root_resets == r && usb_trouble() == 1);
    T("unplugged and in again: the tries start from nothing");
    plug(1), bus_dead = 1, run(60000, 0), plug(0), run(1000, 0);
    OK(!uw.n && !usb_trouble());
    bus_dead = 0, plug(1), run(3000, 0);
    OK(msc.ready);
    T("a stick that says 'no medium' while it starts is waited for");
    no_medium = 8, plug(1), run(4000, 0);
    OK(msc.ready);
    T("an empty reader is passed over; the next stick in its place is read");
    no_medium = 1000000, plug(1), run(10000, 0);
    OK(!msc.ready && !msc.dev && uh.other);
    plug(0), run(1000, 0);
    OK(!uh.other);
    no_medium = 0, plug(1), run(3000, 0);
    OK(msc.ready);
    T("a rescan of a stick that is being read reads it again");
    plug(1), run(3000, 0);
    r = root_resets, usb_rescan();
    OK(!msc.ready);
    run(3000, 0);
    OK(msc.ready && root_resets > r);
    T("a stick on a hub that missed an answer");
    dev[HUB].port_dev[2] = STICK + 1, root = HUB, line_state = 2, bus_dead = 1, run(2500, 0);
    OK(usb_trouble() == 1);
    bus_dead = 0, run(8000, 0);
    OK(msc.ready);
    T("a hub with nothing on it is not reset again and again");
    root = HUB, line_state = 2, run(3000, 0);
    r = root_resets, run(20000, 0);
    OK(root_resets == r && !usb_trouble());
    dev[HUB].port_dev[2] = STICK + 1, dev[HUB].port_chg[2] = 1, run(5000, 0);
    OK(msc.ready);
    T("a keyboard is not a stick that failed");
    root = KBD, line_state = 2, run(20000, 0);
    OK(!uw.n && !usb_trouble());
    printf("all passed\n");
    return 0;
}
