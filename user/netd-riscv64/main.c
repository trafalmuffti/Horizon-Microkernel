/*
 * main.c – Horizon network daemon (netd).
 *
 * netd drives a virtio-net device (the RISC-V port's NIC) and exposes a
 * BSD-like socket interface to other Horizon processes via the SVC_NET
 * IPC service.
 *
 * Architecture
 * ────────────
 *  1. Initialise the virtio-net driver (finds the device among the
 *     virtio-mmio slots; the MAC comes from its config space).
 *  2. Initialise wolfIP (static allocation, no heap required).
 *  3. Wire the virtio-net poll/send callbacks into the wolfIP link-layer device.
 *  4. Register as SVC_NET so other processes can find us via svcid(SVC_NET).
 *  5. Claim the device's PLIC IRQ so the kernel delivers hardware interrupts
 *     as messages from IPORT_KERNEL.
 *  6. Event loop: block on wait(IPORT_ANY); on wakeup either
 *       • process a hardware interrupt (drain RX ring, tick wolfIP), or
 *       • dispatch a socket IPC request from a client process.
 *
 * Deferred replies
 * ────────────────
 * wolfIP is non-blocking.  If NET_CMD_ACCEPT or NET_CMD_RECV would block
 * (wolfIP returns -EAGAIN), netd saves the caller's IPC port in a per-socket
 * waiter table and delays the reply until wolfIP fires a CB_EVENT_READABLE
 * callback for that socket.
 *
 * Timer source
 * ────────────
 * wolfIP_poll() requires a monotonically increasing millisecond counter.  We
 * derive it from the RISC-V time CSR, whose rate the kernel measures
 * from the device tree and reports via tscfreq().  The constant is only
 * used for retransmit timeouts; slightly wrong values just mean slightly
 * different backoff intervals.
 */

#include <sys/svc.h>
#include <sys/sched.h>
#include <sys/msg.h>
#include <sys/io.h>
#include <horizon/ipc.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <malloc.h>

#include "virtio_net.h"
#include "net_svc.h"
#include "../util-i586/time.h"
#include "wolfip.h"  /* Horizon wrapper – silences LOG, sets freestanding config */
#include "config.h"  /* WOLFIP_DEFAULT_IP / _MASK / _GW; wolfip.h does not pull this in */

/* ── Configuration ──────────────────────────────────────────────────────── */

/* Maximum payload bytes for a deferred recv reply */
#define RECV_BUF_SIZE 2048U

/* Maximum concurrent open sockets (index is SOCKET_UNMARK(fd)) */
#define MAX_OPEN_SOCKETS 256

/*
 * wolfIP's IP protocol number for ICMP.  wolfIP defines WI_IPPROTO_ICMP
 * privately inside wolfip.c, so we repeat the IANA value here.
 */
#define WOLFIP_PROTO_ICMP 1

/* Longest hostname accepted by NET_CMD_RESOLVE */
#define MAX_HOSTNAME 128

/* ── Global state ───────────────────────────────────────────────────────── */

static virtio_net_t g_ne;        /* virtio-net driver state                  */
static struct wolfIP *g_ip;     /* wolfIP stack instance (static allocation) */

/*
 * Per-socket waiter table.
 * Indexed by the raw socket index (SOCKET_UNMARK(fd)).
 * A non-zero waiter means a client is blocked on this socket.
 */
typedef struct {
    ipcport_t waiter;      /* IPC port of the blocked client (0 = none)   */
    int       wait_cmd;    /* Which command is pending                     */
    uint32_t  wait_maxlen; /* For NET_CMD_RECV: requested byte count       */
    uint32_t  deadline_ms; /* Give up at this time (0 = wait indefinitely) */
} sock_waiter_t;

static sock_waiter_t g_waiters[MAX_OPEN_SOCKETS];

/*
 * Pending DNS query.
 *
 * wolfIP's nslookup() callback signature carries no user-supplied context
 * argument, so the port of the blocked client is held here.  wolfIP keeps a
 * single DNS query slot per stack instance, so one pending request at a time
 * is the natural limit.
 */
static ipcport_t g_dns_waiter;      /* 0 = no query in flight */
static uint16_t  g_dns_id;          /* query id handed back by nslookup() */
static uint32_t  g_dns_deadline_ms; /* give up at this time (0 = never)   */

static void dns_result_cb(uint32_t ip)
{
    struct msg resp;

    if (!g_dns_waiter)
        return;

    memset(&resp, 0, sizeof(resp));
    resp.to   = g_dns_waiter;
    resp.code = (msgdata_t)ip;  /* 0 means lookup failed */
    send(&resp);

    g_dns_waiter = 0;
}

/*
 * expire_waiters - fail any deferred request whose deadline has passed.
 *
 * Without this a client blocks forever whenever the event it is waiting for
 * never arrives: an ICMP echo that is filtered, a DNS server that does not
 * answer, a connection that is never accepted. A ping that hangs is worse
 * than a ping that reports failure, so every deferred reply is bounded.
 */
static void expire_waiters(uint32_t now)
{
    struct msg resp;
    int i;

    for (i = 0; i < MAX_OPEN_SOCKETS; i++) {
        sock_waiter_t *w = &g_waiters[i];

        if (!w->waiter || !w->deadline_ms)
            continue;
        /* Signed comparison tolerates the counter wrapping. */
        if ((int32_t)(now - w->deadline_ms) < 0)
            continue;

        memset(&resp, 0, sizeof(resp));
        resp.to   = w->waiter;
        resp.code = (msgdata_t)(uint32_t)-1;  /* timed out */
        send(&resp);
        w->waiter = 0;
    }

    if (g_dns_waiter && g_dns_deadline_ms &&
            (int32_t)(now - g_dns_deadline_ms) >= 0) {
        memset(&resp, 0, sizeof(resp));
        resp.to   = g_dns_waiter;
        resp.code = 0;                        /* 0 = lookup failed */
        send(&resp);
        g_dns_waiter = 0;
    }
}

/* ── wolfIP link-layer callbacks ────────────────────────────────────────── */

static int ll_poll(struct wolfIP_ll_dev *ll, void *buf, uint32_t len)
{
    (void)ll;
    return virtio_net_rx(&g_ne, buf, len);
}

static int ll_send(struct wolfIP_ll_dev *ll, void *buf, uint32_t len)
{
    (void)ll;
    return virtio_net_tx(&g_ne, buf, (uint16_t)(len > 0xFFFFU ? 0xFFFFU : len));
}

/* ── wolfIP socket event callback ───────────────────────────────────────── */

static void socket_event_cb(int fd, uint16_t events, void *arg)
{
    int           idx = SOCKET_UNMARK(fd);
    sock_waiter_t *w;
    struct msg    resp;

    (void)arg;

    if (idx < 0 || idx >= MAX_OPEN_SOCKETS)
        return;

    w = &g_waiters[idx];
    if (!w->waiter)
        return;

    /* ── Deferred accept ── */
    if ((events & CB_EVENT_READABLE) && w->wait_cmd == NET_CMD_ACCEPT) {
        struct wolfIP_sockaddr_in addr;
        socklen_t addrlen = sizeof(addr);
        int new_fd = wolfIP_sock_accept(g_ip, fd,
                                        (struct wolfIP_sockaddr *)&addr,
                                        &addrlen);
        if (new_fd >= 0) {
            wolfIP_register_callback(g_ip, new_fd, socket_event_cb, NULL);
            memset(&resp, 0, sizeof(resp));
            resp.to   = w->waiter;
            resp.code = (msgdata_t)new_fd;
            send(&resp);
            w->waiter = 0;
        }
        return;
    }

    /* ── Deferred recv ── */
    if ((events & CB_EVENT_READABLE) && w->wait_cmd == NET_CMD_RECV) {
        static uint8_t recv_buf[RECV_BUF_SIZE];
        uint32_t want = w->wait_maxlen;
        if (want > RECV_BUF_SIZE)
            want = RECV_BUF_SIZE;

        int ret = wolfIP_sock_recv(g_ip, fd, recv_buf, want, 0);
        if (ret > 0) {
            memset(&resp, 0, sizeof(resp));
            resp.to            = w->waiter;
            resp.code          = (msgdata_t)ret;
            resp.payload.buf   = recv_buf;
            resp.payload.size  = (size_t)ret;
            send(&resp);
            w->waiter = 0;
        }
        return;
    }

    /* ── Deferred connect: wolfIP reports a completed handshake as writable ── */
    if ((events & CB_EVENT_WRITABLE) && w->wait_cmd == NET_CMD_WAITCONN) {
        memset(&resp, 0, sizeof(resp));
        resp.to   = w->waiter;
        resp.code = 0;
        send(&resp);
        w->waiter = 0;
        return;
    }

    /* ── Connection closed while client was waiting ── */
    if (events & CB_EVENT_CLOSED) {
        memset(&resp, 0, sizeof(resp));
        resp.to   = w->waiter;
        resp.code = (msgdata_t)(uint32_t)-1; /* error sentinel */
        send(&resp);
        w->waiter = 0;
    }
}

/* ── IPC request dispatcher ─────────────────────────────────────────────── */

static void handle_request(const struct msg *req)
{
    struct msg resp;
    memset(&resp, 0, sizeof(resp));
    resp.to   = req->from;
    resp.code = (msgdata_t)(uint32_t)-1; /* default: error */

    switch (req->code) {

    /* ── NET_CMD_IPCONFIG ── */
    case NET_CMD_IPCONFIG: {
        ip4 ip   = (ip4)req->args[0];
        ip4 mask = (ip4)req->args[1];
        ip4 gw   = (ip4)req->args[2];
        wolfIP_ipconfig_set(g_ip, ip, mask, gw);
        resp.code = 0;
        send(&resp);
        break;
    }

    /* ── NET_CMD_SOCKET ── */
    case NET_CMD_SOCKET: {
        int wtype, wproto;
        int fd;

        switch ((int)req->args[0]) {
        case NET_SOCK_STREAM:
            wtype = IPSTACK_SOCK_STREAM; wproto = 0;
            break;
        case NET_SOCK_ICMP:
            /* wolfIP exposes ICMP as SOCK_DGRAM with protocol 1 */
            wtype = IPSTACK_SOCK_DGRAM;  wproto = WOLFIP_PROTO_ICMP;
            break;
        default:
            wtype = IPSTACK_SOCK_DGRAM;  wproto = 0;
            break;
        }

        fd = wolfIP_sock_socket(g_ip, AF_INET, wtype, wproto);
        if (fd >= 0) {
            int idx = SOCKET_UNMARK(fd);
            if (idx < MAX_OPEN_SOCKETS) {
                g_waiters[idx].waiter = 0;
                wolfIP_register_callback(g_ip, fd, socket_event_cb, NULL);
            }
        }
        resp.code = (msgdata_t)fd;
        send(&resp);
        break;
    }

    /* ── NET_CMD_BIND ── */
    case NET_CMD_BIND: {
        int       fd   = (int)req->args[0];
        uint32_t  ip   = req->args[1];
        uint16_t  port = (uint16_t)req->args[2];
        struct wolfIP_sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family       = AF_INET;
        addr.sin_port         = ee16(port);
        addr.sin_addr.s_addr  = ee32(ip);
        resp.code = (msgdata_t)wolfIP_sock_bind(g_ip, fd,
                                                (struct wolfIP_sockaddr *)&addr,
                                                sizeof(addr));
        send(&resp);
        break;
    }

    /* ── NET_CMD_LISTEN ── */
    case NET_CMD_LISTEN: {
        int fd = (int)req->args[0];
        resp.code = (msgdata_t)wolfIP_sock_listen(g_ip, fd, 4);
        send(&resp);
        break;
    }

    /* ── NET_CMD_ACCEPT (may defer) ── */
    case NET_CMD_ACCEPT: {
        int fd = (int)req->args[0];
        struct wolfIP_sockaddr_in addr;
        socklen_t addrlen = sizeof(addr);
        int new_fd = wolfIP_sock_accept(g_ip, fd,
                                        (struct wolfIP_sockaddr *)&addr,
                                        &addrlen);
        if (new_fd >= 0) {
            int idx = SOCKET_UNMARK(new_fd);
            if (idx < MAX_OPEN_SOCKETS) {
                g_waiters[idx].waiter = 0;
                wolfIP_register_callback(g_ip, new_fd, socket_event_cb, NULL);
            }
            resp.code = (msgdata_t)new_fd;
            send(&resp);
        } else {
            /* Defer: save waiter and do not send a reply yet */
            int idx = SOCKET_UNMARK(fd);
            if (idx >= 0 && idx < MAX_OPEN_SOCKETS) {
                g_waiters[idx].waiter   = req->from;
                g_waiters[idx].wait_cmd = NET_CMD_ACCEPT;
            } else {
                send(&resp); /* Can't defer, send error */
            }
        }
        break;
    }

    /* ── NET_CMD_CONNECT ── */
    case NET_CMD_CONNECT: {
        int      fd   = (int)req->args[0];
        uint32_t ip   = req->args[1];
        uint16_t port = (uint16_t)req->args[2];
        struct wolfIP_sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family       = AF_INET;
        addr.sin_port         = ee16(port);
        addr.sin_addr.s_addr  = ee32(ip);
        int rc = wolfIP_sock_connect(g_ip, fd,
                                     (struct wolfIP_sockaddr *)&addr,
                                     sizeof(addr));

        /*
         * A TCP connect cannot complete synchronously: wolfIP emits the SYN
         * and reports -EAGAIN to mean "in progress". That is success for
         * this command, which only promises the SYN was queued; the caller
         * learns the outcome from NET_CMD_WAITCONN.
         *
         * Passing the -EAGAIN through made clients read it as failure and
         * close the socket, so the SYN|ACK came back to a closed socket and
         * wolfIP answered it with a reset, killing every connection just as
         * the peer accepted it.
         */
        resp.code = (msgdata_t)((rc == -(WOLFIP_EAGAIN)) ? 0 : rc);
        send(&resp);
        break;
    }

    /* ── NET_CMD_SEND ── */
    case NET_CMD_SEND: {
        int fd = (int)req->args[0];
        if (!req->payload.buf || req->payload.size == 0U) {
            resp.code = 0;
            send(&resp);
            break;
        }
        resp.code = (msgdata_t)wolfIP_sock_send(g_ip, fd,
                                                req->payload.buf,
                                                req->payload.size,
                                                0);
        send(&resp);
        break;
    }

    /* ── NET_CMD_RECV (may defer) ── */
    case NET_CMD_RECV: {
        static uint8_t recv_buf[RECV_BUF_SIZE];
        int      fd     = (int)req->args[0];
        uint32_t maxlen = req->args[1];
        int      ret;

        if (maxlen == 0U || maxlen > RECV_BUF_SIZE)
            maxlen = RECV_BUF_SIZE;

        ret = wolfIP_sock_recv(g_ip, fd, recv_buf, maxlen, 0);
        if (ret > 0) {
            resp.code          = (msgdata_t)ret;
            resp.payload.buf   = recv_buf;
            resp.payload.size  = (size_t)ret;
            send(&resp);
        } else if (ret == -(WOLFIP_EAGAIN)) {
            /* Defer */
            int idx = SOCKET_UNMARK(fd);
            if (idx >= 0 && idx < MAX_OPEN_SOCKETS) {
                uint32_t timeout = req->args[2];
                g_waiters[idx].waiter      = req->from;
                g_waiters[idx].wait_cmd    = NET_CMD_RECV;
                g_waiters[idx].wait_maxlen = maxlen;
                g_waiters[idx].deadline_ms =
                    timeout ? (clock_ms() + timeout) : 0;
            } else {
                send(&resp);
            }
        } else {
            resp.code = (msgdata_t)ret;
            send(&resp);
        }
        break;
    }

    /* ── NET_CMD_CLOSE ── */
    case NET_CMD_CLOSE: {
        int fd  = (int)req->args[0];
        int idx = SOCKET_UNMARK(fd);
        if (idx >= 0 && idx < MAX_OPEN_SOCKETS)
            g_waiters[idx].waiter = 0;
        resp.code = (msgdata_t)wolfIP_sock_close(g_ip, fd);
        send(&resp);
        break;
    }

    /* ── NET_CMD_WAITCONN (may defer) ── */
    case NET_CMD_WAITCONN: {
        int fd  = (int)req->args[0];
        int idx = SOCKET_UNMARK(fd);

        if (wolfIP_sock_can_write(g_ip, fd) > 0) {
            resp.code = 0;      /* already established */
            send(&resp);
        } else if (idx >= 0 && idx < MAX_OPEN_SOCKETS) {
            uint32_t timeout = req->args[1];
            g_waiters[idx].waiter      = req->from;
            g_waiters[idx].wait_cmd    = NET_CMD_WAITCONN;
            g_waiters[idx].deadline_ms = timeout ? (clock_ms() + timeout) : 0;
        } else {
            send(&resp);
        }
        break;
    }

    /* ── NET_CMD_RESOLVE (may defer) ── */
    case NET_CMD_RESOLVE: {
        char hostname[MAX_HOSTNAME];
        size_t n;

        resp.code = 0; /* 0 = failure for this command */

        if (!req->payload.buf || req->payload.size == 0U) {
            send(&resp);
            break;
        }
        if (g_dns_waiter) {
            /* A query is already in flight; wolfIP holds only one slot. */
            send(&resp);
            break;
        }

        n = req->payload.size;
        if (n >= sizeof(hostname))
            n = sizeof(hostname) - 1U;
        memcpy(hostname, req->payload.buf, n);
        hostname[n] = '\0';

        /* Park the caller before issuing the query: wolfIP may answer
         * from cache and invoke the callback synchronously. */
        g_dns_waiter = req->from;
        g_dns_deadline_ms = req->args[0] ? (clock_ms() + req->args[0]) : 0;

        if (nslookup(g_ip, hostname, &g_dns_id, dns_result_cb) < 0) {
            if (g_dns_waiter) {   /* callback did not already reply */
                g_dns_waiter = 0;
                send(&resp);
            }
        }
        break;
    }

    default:
        send(&resp);
        break;
    }
}

/* ── Entry point ────────────────────────────────────────────────────────── */

int main(void)
{
    int i;

    /* ── 1. Initialise virtio-net ── */
    memset(&g_ne, 0, sizeof(g_ne));
    if (virtio_net_init(&g_ne) < 0)
        return 1; /* Device not found */

    /* ── 2. Initialise wolfIP (static allocation, no malloc) ── */
    wolfIP_init_static(&g_ip);

    /* ── 3. Wire virtio-net into wolfIP link-layer device ── */
    {
        struct wolfIP_ll_dev *ll = wolfIP_getdev(g_ip);
        for (i = 0; i < 6; i++)
            ll->mac[i] = g_ne.mac[i];
        memcpy(ll->ifname, "vt0", 4);
        ll->mtu          = 1500;
        ll->non_ethernet = 0;
        ll->poll         = ll_poll;
        ll->send         = ll_send;
    }

    /* ── 4. Static IP configuration (QEMU user-mode defaults) ── */
    wolfIP_ipconfig_set(g_ip,
                        atoip4(WOLFIP_DEFAULT_IP),
                        atoip4(WOLFIP_DEFAULT_MASK),
                        atoip4(WOLFIP_DEFAULT_GW));

    /* ── 5. Clear waiter table ── */
    memset(g_waiters, 0, sizeof(g_waiters));

    /* ── 6. Register as SVC_NET ── */
    if (svcown(SVC_NET) < 0)
        return 1;

    /* ── 7. Claim the device IRQ so the kernel delivers packets as messages ── */
    if (svcown(SVC_IRQ(g_ne.irq)) < 0)
        return 1;

    /* ── 8. Main service loop ──
     *
     * This polls rather than blocking in wait(). A TCP/IP stack has its own
     * notion of time: retransmits, DHCP and DNS retries and connection
     * timeouts only fire when wolfIP_poll() is called. Blocking until an IRQ
     * or an IPC request arrived meant the stack was ticked only when someone
     * else happened to make something happen, so a lost DNS reply was never
     * retried and the query simply hung.
     *
     * Horizon offers a driver no timer to wake on - IRQ 0 belongs to the
     * kernel scheduler, and claiming it would displace the scheduler's own
     * handler - so the loop yields instead. The round-robin scheduler keeps
     * every other thread running, and polling the NIC each pass also makes
     * the IRQ an optimisation rather than a correctness requirement.
     */
    while (true) {
        struct msg req;
        long       payload_sz;
        uint32_t   now;

        /* peek() is non-blocking: it reports "nothing queued" as (size_t)-1,
         * so read it through a signed type before testing. */
        payload_sz = (long)peek();

        if (payload_sz >= 0) {
            memset(&req, 0, sizeof(req));

            if (payload_sz > 0) {
                req.payload.buf  = malloc((size_t)payload_sz);
                req.payload.size = (size_t)payload_sz;
            }

            if (req.payload.size && !req.payload.buf) {
                yield();
                continue;
            }

            if (recv(&req) >= 0) {
                if (req.from == IPORT_KERNEL)
                    virtio_net_irq_ack(&g_ne);   /* device IRQ; RX drained below */
                else
                    handle_request(&req);
            }

            if (req.payload.buf)
                free(req.payload.buf);
        }

        /* Drain the NIC and tick the stack every pass, so timers and
         * retransmits make progress with or without external events. */
        {
            static uint8_t pkt_buf[1536];
            int pkt_len;

            while ((pkt_len = virtio_net_rx(&g_ne, pkt_buf, sizeof(pkt_buf))) > 0)
                wolfIP_recv(g_ip, pkt_buf, (uint32_t)pkt_len);
        }

        now = clock_ms();
        wolfIP_poll(g_ip, now);
        expire_waiters(now);

        yield();
    }

    return 0;
}
