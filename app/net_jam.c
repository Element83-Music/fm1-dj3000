/* SPDX-License-Identifier: MPL-2.0 */
/* The jam's datagrams (fm1.toml net: built apart, with lwIP's headers): one task, one UDP port, everything broadcast.
 * The tasks take turns with the main loop (fm1-base's shim), so the jam itself (jam.c) is shared with no lock. */
#include <stdint.h>
#include <string.h>
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "plat.h"
#include "fm1jam.h"
extern int jam_net_out(uint8_t *b);              /* jam.c: the next datagram to send, 0 none */
extern void jam_net_in(const uint8_t *b, uint32_t n);
static volatile int started;
volatile uint32_t jam_net_tx, jam_net_rx, jam_net_err;

static void run(void *p)
{
    static uint8_t b[128];
    int s = -1;
    (void)p;
    for (;;) {
        struct timeval tv = {0, 2000};
        struct sockaddr_in a;
        struct netif *nif = netif_default;
        uint32_t ip = nif ? ip4_addr_get_u32(netif_ip4_addr(nif)) : 0;
        fd_set rd;
        int n;
        if (s < 0) {
            int on = 1;
            s = socket(AF_INET, SOCK_DGRAM, 0);
            if (s >= 0) {
                setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
                setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
                memset(&a, 0, sizeof a);
                a.sin_len = sizeof a;
                a.sin_family = AF_INET;
                a.sin_port = htons(JAM_PORT);
                a.sin_addr.s_addr = htonl(INADDR_ANY);
                if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
                    closesocket(s);
                    s = -1;
                }
            }
            if (s < 0) {
                tv.tv_sec = 1;
                select(0, 0, 0, 0, &tv);
                continue;
            }
        }
        FD_ZERO(&rd);
        FD_SET(s, &rd);
        if (select(s + 1, &rd, 0, 0, &tv) > 0)
            while ((n = recvfrom(s, b, sizeof b, MSG_DONTWAIT, 0, 0)) > 0) {
                jam_net_rx++;
                jam_net_in(b, (uint32_t)n);
            }
        while (ip && jam_net_out(b)) {
            memset(&a, 0, sizeof a);
            a.sin_len = sizeof a;
            a.sin_family = AF_INET;
            a.sin_port = htons(JAM_PORT);
            a.sin_addr.s_addr = ip | ~ip4_addr_get_u32(netif_ip4_netmask(nif));
            if (sendto(s, b, JAM_LEN, 0, (struct sockaddr *)&a, sizeof a) < 0) {
                jam_net_err++;
                break;
            }
            jam_net_tx++;
        }
    }
}
int jam_net_start(void)
{
    if (started)
        return 0;
    if (plat_net_task(run, 0, "fm1jam"))
        return -1;
    started = 1;
    return 0;
}
