/* xsdk_net_socket.c - x63: sm64coopdx's direct-connection network (src/pc/network/socket/socket.c) on IPv4.
 *
 * The upstream code uses one dual-stack IPv6 socket; xsdk's sockets (XAM's) have no IPv6, so this is the same network
 * system with struct sockaddr_in. Same behaviour otherwise: one non-blocking UDP socket, bound to the host port when
 * hosting, sending to the join address when joining; address slots per player.
 *
 * Note: packets carry the sender's memory as is (pc/network/packets), and the 360 is big-endian, so a 360 and a PC
 * don't understand each other's packets until the byte-order layer (next step) is in.
 *
 * Logged (xsdk log): the socket, bind and join address, the first receive errors, and received datagrams: the first
 * 20, then one line per second with a count. */
#ifdef TARGET_XSDK
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "pc/network/network.h"
#include "pc/configfile.h"
#include "pc/debuglog.h"
#include "pc/djui/djui.h"
#include "xsdk/log.h"
#include "xsdk_platform.h"
#include <zlib.h>
#include <poll.h>
#include <time.h>
#include <pthread.h>
#include "xsdk/net.h"
#include "xsdk/thread.h"

/* XAM's largest socket buffers (63 KB; its own are 16 KB): read as the network starts, before main */
const XsdkNetworkLimits xsdk_network_limits = { 0, 0, 63, 63 };

char gGetHostName[MAX_CONFIG_STRING] = "";

static int sSock = -1;
static struct sockaddr_in sAddr[MAX_PLAYERS];
static uint32_t sRxCount, sRxLogged, sRxSecondCount, sRxErrLogged;
static unsigned int sRxLastLogMs;

static const char *xn_addr_str(const struct sockaddr_in *a) {
    static char s[INET_ADDRSTRLEN + 8];
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &a->sin_addr, ip, sizeof(ip));
    snprintf(s, sizeof(s), "%s:%u", ip, (unsigned)ntohs(a->sin_port));
    return s;
}

/* configJoinIp: a dotted address, or a name for getaddrinfo; IPv4 only */
static bool xn_resolve(struct in_addr *out) {
    if (configJoinIp[0] == '[') {   /* "[addr]" as upstream allows */
        for (int i = 0; i < MAX_CONFIG_STRING && configJoinIp[i]; i++) {
            if (configJoinIp[i] == ']') { configJoinIp[i] = '\0'; memmove(configJoinIp, configJoinIp + 1, MAX_CONFIG_STRING - 1); break; }
        }
    }
    if (inet_pton(AF_INET, configJoinIp, out) == 1) { return true; }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    int e = getaddrinfo(configJoinIp, NULL, &hints, &res);
    if (e != 0 || !res) {
        xsdk_log_write("net: can't resolve '%s' (%d)", configJoinIp, e);
        return false;
    }
    for (struct addrinfo *i = res; i; i = i->ai_next) {
        if (i->ai_addr && i->ai_addr->sa_family == AF_INET) {
            *out = ((struct sockaddr_in *)i->ai_addr)->sin_addr;
            freeaddrinfo(res);
            return true;
        }
    }
    freeaddrinfo(res);
    xsdk_log_write("net: '%s' has no IPv4 address", configJoinIp);
    return false;
}

void xsdk_packet_le_selftest(void); /* xsdk_packet_le_test.c */
static void xn_rx_start(void);

static bool ns_xn_initialize(enum NetworkType networkType, UNUSED bool reconnecting) {
    static bool selftested;
    if (!selftested) { selftested = true; xsdk_packet_le_selftest(); } /* network byte order (step 2) */
    unsigned int port = (networkType == NT_CLIENT) ? configJoinPort : configHostPort;
    if (port == 0) { port = DEFAULT_PORT; }
    memset(sAddr, 0, sizeof(sAddr));

    sSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sSock < 0) {
        xsdk_log_write("net: socket failed: errno %d", errno);
        return false;
    }
    if (fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK) < 0) {
        xsdk_log_write("net: non-blocking mode failed: errno %d", errno);
        close(sSock);
        sSock = -1;
        return false;
    }

    if (networkType == NT_SERVER) {
        int reuse = 1;
        setsockopt(sSock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        struct sockaddr_in rx;
        memset(&rx, 0, sizeof(rx));
        rx.sin_family = AF_INET;
        rx.sin_port = htons(port);
        rx.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(sSock, (struct sockaddr *)&rx, sizeof(rx)) != 0) {
            xsdk_log_write("net: bind to port %u failed: errno %d", port, errno);
            close(sSock);
            sSock = -1;
            return false;
        }
        xsdk_log_write("net: hosting, UDP port %u", port);
    } else if (networkType == NT_CLIENT) {
        struct in_addr a;
        if (!xn_resolve(&a)) {
            close(sSock);
            sSock = -1;
            return false;
        }
        sAddr[0].sin_family = AF_INET;
        sAddr[0].sin_port = htons(port);
        sAddr[0].sin_addr = a;
        xsdk_log_write("net: joining %s", xn_addr_str(&sAddr[0]));
        snprintf(configJoinIp, MAX_CONFIG_STRING, "%s", gGetHostName[0] ? gGetHostName : configJoinIp);
        djui_connect_menu_open();
        gNetworkType = NT_CLIENT;
    }

    xn_rx_start();
    if (networkType == NT_CLIENT) {
        network_send_mod_list_request();
    }
    return true;
}

static s64 ns_xn_get_id(UNUSED u8 localId) { return 0; }

static char *ns_xn_get_id_str(u8 localId) {
    if (localId == UNKNOWN_LOCAL_INDEX) { localId = 0; }
    static char id_str[INET_ADDRSTRLEN] = { 0 };
    inet_ntop(AF_INET, &sAddr[localId].sin_addr, id_str, sizeof(id_str));
    return id_str;
}

static void ns_xn_save_id(u8 localId, UNUSED s64 networkId) {
    SOFT_ASSERT(localId > 0);
    SOFT_ASSERT(localId < MAX_PLAYERS);
    sAddr[localId] = sAddr[0];
    xsdk_log_write("net: player slot %u is %s", (unsigned)localId, xn_addr_str(&sAddr[localId]));
}

static void ns_xn_clear_id(u8 localId) {
    if (localId == 0) { return; }
    SOFT_ASSERT(localId < MAX_PLAYERS);
    memset(&sAddr[localId], 0, sizeof(sAddr[localId]));
}

static void *ns_xn_dup_addr(u8 localIndex) {
    void *address = malloc(sizeof(struct sockaddr_in));
    memcpy(address, &sAddr[localIndex], sizeof(struct sockaddr_in));
    return address;
}

/* family, port and address only: what recvfrom fills in the rest of the struct doesn't matter */
static bool xn_same(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_family == b->sin_family && a->sin_port == b->sin_port && a->sin_addr.s_addr == b->sin_addr.s_addr;
}

static bool ns_xn_match_addr(void *addr1, void *addr2) {
    return xn_same((const struct sockaddr_in *)addr1, (const struct sockaddr_in *)addr2);
}

/* the first 48 bytes as hex (packets are zlib-compressed: scripts/net-decode.py reads these lines) */
static void xn_hex(char *out, const u8 *data, int n) {
    int k = 0;
    for (int i = 0; i < n && i < 48; i++) k += snprintf(out + k, 4, "%02X ", data[i]);
    out[k] = '\0';
}

/* packet type of a datagram: the first byte of its zlib-compressed body (255 = not zlib or empty) */
static u8 xn_type(const u8 *data, int n) {
    u8 out = 255;
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (inflateInit(&z) != Z_OK) { return 255; }
    z.next_in = (Bytef *)data;
    z.avail_in = (uInt)n;
    z.next_out = &out;
    z.avail_out = 1;
    inflate(&z, Z_SYNC_FLUSH);
    if (z.avail_out != 0) { out = 255; }
    inflateEnd(&z);
    return out;
}

/* packets by type, both ways: one line every 2 s while there is traffic (net-decode.py names the types) */
static unsigned short sTypeTx[256], sTypeRx[256];
static unsigned int sTypeLastMs;
static void xn_count(bool sent, const u8 *data, int n) {
    if (n <= 0) { return; }
    (sent ? sTypeTx : sTypeRx)[xn_type(data, n)]++;
    const unsigned int now = xsdk_ms();
    if (sTypeLastMs == 0) { sTypeLastMs = now; }
    if (now - sTypeLastMs < 2000) { return; }
    char line[1024];
    int k = snprintf(line, sizeof(line), "net types (2 s): sent");
    for (int t = 0; t < 256; t++) {
        if (sTypeTx[t] && k < (int)sizeof(line) - 16) { k += snprintf(line + k, sizeof(line) - k, " %d:%u", t, sTypeTx[t]); }
    }
    k += snprintf(line + k, sizeof(line) - k, "; received");
    for (int t = 0; t < 256; t++) {
        if (sTypeRx[t] && k < (int)sizeof(line) - 16) { k += snprintf(line + k, sizeof(line) - k, " %d:%u", t, sTypeRx[t]); }
    }
    xsdk_log_write("%s", line);
    memset(sTypeTx, 0, sizeof(sTypeTx));
    memset(sTypeRx, 0, sizeof(sTypeRx));
    sTypeLastMs = now;
}

static void xn_log_rx(const struct sockaddr_in *from, const u8 *data, int n, u8 localIndex) {
    sRxCount++;
    sRxSecondCount++;
    xn_count(false, data, n);
    if (sRxLogged < 20) {
        sRxLogged++;
        char hex[48 * 3 + 1];
        xn_hex(hex, data, n);
        xsdk_log_write("net: received %d bytes from %s (player slot %d): %s", n,
                       xn_addr_str(from), localIndex == UNKNOWN_LOCAL_INDEX ? -1 : (int)localIndex, hex);
        return;
    }
    const unsigned int now = xsdk_ms();
    if (now - sRxLastLogMs >= 1000) {
        xsdk_log_write("net: %u datagrams received in the last second (%u in all)", (unsigned)sRxSecondCount,
                       (unsigned)sRxCount);
        sRxLastLogMs = now;
        sRxSecondCount = 0;
    }
}

/* Receive thread (x71). A host sends the whole mod list at once (a few thousand datagrams); the game thread
   empties the socket once a frame, so XAM's buffer overflowed and the host gave up after 15 resends of what
   was lost. This thread waits on the socket (hardware thread 3) and moves each datagram into a 4 MB ring;
   ns_xn_update takes them from there. */
#define XN_RING_BYTES (4u << 20)
typedef struct { unsigned short len; unsigned short pad; struct sockaddr_in from; } XnRec;
static u8 *sRing;
static unsigned int sRingHead, sRingTail, sRingUsed;   /* byte offsets; records are 4-aligned */
static unsigned int sRingDropped, sRingPeak, sRingCount;
static pthread_mutex_t sRingLock = PTHREAD_MUTEX_INITIALIZER;
static volatile int sRxRun;
static HANDLE sRxThread;
#define XN_WRAP 0xFFFF

static unsigned int xn_rec_size(unsigned int len) { return (sizeof(XnRec) + len + 3u) & ~3u; }

static void xn_ring_put(const struct sockaddr_in *from, const u8 *data, int n) {
    unsigned int need = xn_rec_size((unsigned)n);
    pthread_mutex_lock(&sRingLock);
    unsigned int at = sRingHead, extra = 0;
    if (at + need + sizeof(XnRec) > XN_RING_BYTES) { extra = XN_RING_BYTES - at; at = 0; } /* wrap */
    if (sRingUsed + extra + need + sizeof(XnRec) > XN_RING_BYTES) {
        sRingDropped++;
        pthread_mutex_unlock(&sRingLock);
        return;
    }
    if (extra) { ((XnRec *)(sRing + sRingHead))->len = XN_WRAP; }
    XnRec *r = (XnRec *)(sRing + at);
    r->len = (unsigned short)n;
    r->from = *from;
    memcpy(r + 1, data, (size_t)n);
    sRingHead = at + need;
    sRingUsed += extra + need;
    sRingCount++;
    if (sRingCount > sRingPeak) { sRingPeak = sRingCount; }
    pthread_mutex_unlock(&sRingLock);
}

/* the oldest datagram into data/from; its length, or -1 with none */
static int xn_ring_get(struct sockaddr_in *from, u8 *data) {
    int n = -1;
    pthread_mutex_lock(&sRingLock);
    if (sRingCount) {
        XnRec *r = (XnRec *)(sRing + sRingTail);
        if (r->len == XN_WRAP) {
            sRingUsed -= XN_RING_BYTES - sRingTail;
            sRingTail = 0;
            r = (XnRec *)sRing;
        }
        n = r->len;
        *from = r->from;
        memcpy(data, r + 1, (size_t)n);
        unsigned int sz = xn_rec_size((unsigned)n);
        sRingTail += sz;
        sRingUsed -= sz;
        sRingCount--;
        if (!sRingCount) { sRingHead = sRingTail = sRingUsed = 0; }
    }
    pthread_mutex_unlock(&sRingLock);
    return n;
}

static uint32_t xn_rx_thread(void *arg) {
    (void)arg;
    static u8 data[PACKET_LENGTH + 1];
    while (sRxRun) {
        struct pollfd pf = { sSock, POLLIN, 0 };
        if (poll(&pf, 1, 20) <= 0) { continue; }
        for (;;) {
            struct sockaddr_in from;
            socklen_t fromLen = sizeof(from);
            memset(&from, 0, sizeof(from));
            int n = recvfrom(sSock, data, PACKET_LENGTH + 1, 0, (struct sockaddr *)&from, &fromLen);
            if (n < 0) {
                if (errno != EWOULDBLOCK && errno != EAGAIN && errno != ECONNRESET && sRxErrLogged < 5) {
                    sRxErrLogged++;
                    xsdk_log_write("net: recvfrom failed: errno %d", errno);
                }
                break;
            }
            xn_ring_put(&from, data, n);
        }
    }
    return 0;
}

static void xn_rx_start(void) {
    if (!sRing) { sRing = (u8 *)malloc(XN_RING_BYTES); }
    if (!sRing) { xsdk_log_write("net: no memory for the receive ring: the game thread reads the socket"); return; }
    sRingHead = sRingTail = sRingUsed = sRingCount = 0;
    int want = 256 * 1024, got = 0;
    socklen_t gl = sizeof(got);
    int rc = setsockopt(sSock, SOL_SOCKET, SO_RCVBUF, &want, sizeof(want));
    getsockopt(sSock, SOL_SOCKET, SO_RCVBUF, &got, &gl);
    sRxRun = 1;
    NTSTATUS st = xsdk_thread_create_on(&sRxThread, 64 * 1024, xn_rx_thread, NULL, 3);
    if (st < 0) { sRxRun = 0; sRxThread = 0; }
    xsdk_log_write("net: receive thread %s (hardware thread 3); socket receive buffer %d bytes (asked %d: %s)",
                   sRxRun ? "started" : "failed", got, want, rc == 0 ? "ok" : "refused");
}

static void ns_xn_update(void) {
    if (gNetworkType == NT_NONE || sSock < 0) { return; }
    static unsigned int sRingLogMs;
    if (sRxRun && xsdk_ms() - sRingLogMs >= 2000 && (sRingPeak > 64 || sRingDropped)) {
        sRingLogMs = xsdk_ms();
        xsdk_log_write("net: receive ring: peak %u datagrams waiting, %u dropped (ring full)", sRingPeak, sRingDropped);
        sRingPeak = 0;
    }
    for (;;) {
        static u8 data[PACKET_LENGTH + 1];
        struct sockaddr_in from;
        socklen_t fromLen = sizeof(from);
        memset(&from, 0, sizeof(from));
        int n;
        if (sRxRun) {
            n = xn_ring_get(&from, data);
            if (n < 0) { break; }
        } else {
            n = recvfrom(sSock, data, PACKET_LENGTH + 1, 0, (struct sockaddr *)&from, &fromLen);
        }
        if (n < 0) {
            if (errno != EWOULDBLOCK && errno != EAGAIN && errno != ECONNRESET && sRxErrLogged < 5) {
                sRxErrLogged++;
                xsdk_log_write("net: recvfrom failed: errno %d", errno);
            }
            break;
        }
        u8 localIndex = UNKNOWN_LOCAL_INDEX;
        for (int i = 1; i < MAX_PLAYERS; i++) {
            if (xn_same(&from, &sAddr[i])) { localIndex = i; break; }
        }
        xn_log_rx(&from, data, n, localIndex);
        if (n > PACKET_LENGTH) { continue; }   /* too long for a packet: not ours */
        sAddr[0] = from;
        network_receive(localIndex, &sAddr[0], data, (u16)n);
    }
}

static int ns_xn_send(u8 localIndex, void *address, u8 *data, u16 dataLength) {
    if (sSock < 0) { return -1; }
    if (localIndex != 0) {
        if (gNetworkType == NT_SERVER && gNetworkPlayers[localIndex].type != NPT_CLIENT) { return -1; }
        if (gNetworkType == NT_CLIENT && gNetworkPlayers[localIndex].type != NPT_SERVER) { return -1; }
    }
    struct sockaddr_in *to = &sAddr[localIndex];
    if (localIndex == 0 && address != NULL) { to = (struct sockaddr_in *)address; }
    int rc = sendto(sSock, data, dataLength, 0, (struct sockaddr *)to, sizeof(*to));
    xn_count(true, data, dataLength);
    static int sTxLogged;
    if (sTxLogged < 20) {
        sTxLogged++;
        char hex[48 * 3 + 1];
        xn_hex(hex, data, dataLength);
        xsdk_log_write("net: sent %u bytes to %s (player slot %u): rc %d, errno %d: %s", (unsigned)dataLength,
                       xn_addr_str(to), (unsigned)localIndex, rc, rc < 0 ? errno : 0, hex);
    }
    if (rc >= 0 || errno == EWOULDBLOCK || errno == EAGAIN) { return 0; }
    static int sTxErrLogged;
    if (sTxErrLogged < 5) {
        sTxErrLogged++;
        xsdk_log_write("net: sendto %s failed: errno %d (packet type %u, %u bytes)", xn_addr_str(to), errno,
                       (unsigned)data[0], (unsigned)dataLength);
    }
    return -1;
}

static void ns_xn_get_lobby(char *destination, u32 destLength) {
    if (destLength) { destination[0] = '\0'; }
}

static void ns_xn_shutdown(UNUSED bool reconnecting) {
    if (sRxRun) {
        sRxRun = 0;
        struct timespec ts = { 0, 80 * 1000 * 1000 };   /* the thread's poll waits at most 20 ms */
        nanosleep(&ts, NULL);
        sRxThread = 0;
    }
    if (sSock >= 0) { close(sSock); }
    sSock = -1;
    memset(sAddr, 0, sizeof(sAddr));
    xsdk_log_write("net: socket closed");
}

struct NetworkSystem gNetworkSystemSocket = {
    .initialize       = ns_xn_initialize,
    .get_id           = ns_xn_get_id,
    .get_id_str       = ns_xn_get_id_str,
    .save_id          = ns_xn_save_id,
    .clear_id         = ns_xn_clear_id,
    .dup_addr         = ns_xn_dup_addr,
    .match_addr       = ns_xn_match_addr,
    .update           = ns_xn_update,
    .send             = ns_xn_send,
    .get_lobby_id     = ns_xn_get_lobby,
    .get_lobby_secret = ns_xn_get_lobby,
    .shutdown         = ns_xn_shutdown,
    .requireServerBroadcast = true,
    .name             = "Socket",
};
#endif
