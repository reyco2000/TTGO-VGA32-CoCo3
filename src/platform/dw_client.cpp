// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/dw_client.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The DriveWire client: the Becker port to a DriveWire server over TCP.
// ============================================================================

// The DriveWire client: the machine's Becker port (emu/becker.h) to a DriveWire server
// (pyDriveWire, DW4, lwwire, FujiNet-PC) over TCP, after TTGO-VGA32-COCO's dw_client.cpp.
// Plain lwIP sockets on a task of its own, core 0, low priority.
//
// The wake (docs/perf.md "DriveWire"): core 1 does nothing for it beyond the ring push: no
// FreeRTOS call, no per-line check, nothing more in IRAM. While a reply is awaited or bytes
// are moving, the task waits in select() on the socket with a 1 ms timeout, so a reply goes
// into the ring as soon as it lands. Otherwise (DwPacer, dw_logic.h) it sleeps a tick at a
// time and only looks at the tx ring, with one recv every 500 ms to see the socket is still
// there: a select() every ms cost core 0 about 50 points of load (board, 0d46156).
//
// A CoCo reset keeps the connection: pyDriveWire and FujiNet-PC serve one connection at a
// time and ignore a new one while the old is open, so a reconnect locked the board out until
// the server was restarted. rx and the old request are flushed (the port shows nothing
// waiting meanwhile, emu/becker.h), the bytes the server still sends for the old request are
// drained until 50 ms pass quietly (DwResync), and the next DriveWire command resyncs the
// server.
//
// With no server (not yet connected, or dropped) the CoCo's writes wait in the tx ring and
// go when the link is up, so a CoCo waiting in HDB-DOS's DWRead carries on by itself.
// Deliberate closes are graceful (closeGraceful: FIN, then a short wait); dwShutdown is the
// one for a restart.
//
// What a new connection sends first (Task 52), one rule: the server gets the bytes the CoCo
// wrote that no server has answered, in order, when they are one whole HDB-DOS disk request.
// That is (1) the unanswered copy (DwReplay, dw_logic.h): the bytes sent since the server's
// last byte, as a server restart or a lost server takes a request that went out in full with
// the old connection, then (2) the rest of the chunk taken from the tx ring (s_chunk, its
// sent part is in the copy), then (3) the tx ring. (1) goes only when it is one OP_READEX,
// OP_REREADEX, OP_WRITE or OP_REWRITE, whole with nothing queued or its start with exactly its
// rest in (2) (more queued: the CoCo has moved on), with the standard ROM, less than
// DwReplay::kMaxAgeMs old and tried on fewer than kMaxTries connections; it stays until the
// server's first byte, so a replay into a stale server's backlog goes again on the next
// connection. Otherwise it is dropped (replaySkipped) and only (2) and (3) go, as before
// Task 52, less a skipped request's rest at the front of (2), which would go out as a
// fragment. No copy after a reply's first byte (the CoCo may have taken part of the reply),
// after a CoCo reset (the old request is dropped, with the chunk), or past kBufSize
// unanswered bytes (an overflow). A write may so reach the server twice: the same sector
// again, no harm.
//
// The board connects from one fixed local port (Task 53, DwLocalPort in dw_logic.h): after a
// power cycle its first SYN meets the dead connection a single-connection server still
// serves, the server's challenge ACK draws lwIP's RST, the server drops the dead connection,
// and lwIP's SYN, sent again at once, connects (same IP, no server restart). When the fixed
// port is busy on the board (its own TIME_WAIT, or a FIN_WAIT after a WiFi loss) a try goes
// from an ephemeral port; the link then goes back to the fixed port at the first idle moment
// once it is free (Task 53b, DwPortReturn), so the session does not stay on a port the
// board's next boot does not use.
//
// Nothing here prints from the task: it updates the state under s_lock and dwTick
// (sysTask, once a second) logs.
//
// The byte trace (Task 45e, platform.h dwTraceEnable): the port ring is pushed by core 1
// (emu/becker.h) and the net ring by this task, under s_lock, so the debug server can free it
// at any time; both buffers are in PSRAM and exist only while the debug server runs.
#include <Arduino.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "lwip/api.h"
#include "lwip/sockets.h"
#include "platform/platform.h"

namespace {

constexpr uint32_t kStack = 3072;
constexpr UBaseType_t kPriority = 1;
constexpr int kConnectTimeoutMs = 3000;
constexpr uint32_t kReplaySendMs = 3000;   // replay(): room in the socket, at most
constexpr int kPollUs = 1000;
constexpr uint32_t kWifiCheckMs = 100;
constexpr uint32_t kCloseWaitMs = 200;     // closeGraceful: the server's FIN, at most
constexpr uint32_t kSlowReplyMs = 400;
constexpr int kErrClosed = ECONNRESET;      // the server closed the connection
// TCP keepalive (Task 49), so a server that vanished (powered off, off WiFi) is found: after
// kKeepIdleS with nothing received, a probe every kKeepIntvlS, and lwIP aborts the connection
// when kKeepCnt go unanswered, about 5 + 3 * 2 = 11 s (on lwIP's 500 ms slow timer) after the
// server's last segment; the next recv or send then fails with ECONNABORTED ("Server lost",
// dw_logic.h). No reply timeout: some DriveWire commands get no reply. The abort fires with
// sent data still unacked too: lwIP 2.1's tcp_slowtmr (and ESP-IDF 4.4's fork) checks only
// SOF_KEEPALIVE, the state (ESTABLISHED or CLOSE_WAIT) and tcp_ticks - pcb->tmr, and pcb->tmr
// moves only when a segment comes in (tcp_input), not on a send or a retransmission. A live
// server's TCP answers the probes itself, so a slow reply is not a loss.
constexpr int kKeepIdleS = 5, kKeepIntvlS = 2, kKeepCnt = 3;

DwLink s_link;
SemaphoreHandle_t s_lock;
NetDw s_cfg;
bool s_enabled;
TaskHandle_t s_task;
std::atomic<bool> s_shutdownReq{false}, s_shutdownDone{false};
std::atomic<uint32_t> s_resyncs{0}, s_resyncDiscarded{0};
std::atomic<uint32_t> s_toServer{0}, s_fromServer{0}, s_maxReplyMs{0}, s_slowReplies{0};
std::atomic<uint32_t> s_replays{0}, s_replayOverflows{0}, s_replaySkipped{0};     // DwReplay's counts, for dwStats
std::atomic<int> s_keepaliveErr{0};     // a keepalive setsockopt's errno, for dwTick to log once
// Tries that went from an ephemeral port, the fixed one busy (openSocket), and the last errno.
std::atomic<uint32_t> s_portFallbacks{0};
std::atomic<int> s_portFallbackErr{0};
// Moves back to the fixed port (DwPortReturn, this task only), mirrored for dwStats.
DwPortReturn s_portReturn;
std::atomic<uint32_t> s_portReturns{0};
// The socket buffers, off the stack and taken from the heap only when DriveWire is on, so
// Network Off and DriveWire off don't pay for them in static DRAM.
// s_replayBuf: DwReplay's copy (the header), as big as the tx ring.
constexpr size_t kBufSize = 512;
uint8_t *s_txBuf, *s_rxBuf, *s_replayBuf;
DwReplay s_replay;          // this task only

struct Lock {
    Lock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { if (s_lock) xSemaphoreGive(s_lock); }
};

uint32_t now() { return millis(); }

// --- the trace (platform.h) -------------------------------------------------------------
// s_portBuf and s_netBuf: set and freed only by dwTraceEnable (the debug server's start and
// stop, so never while a handler copies). s_netBuf also under s_lock, for this task's pushes.
emu::TraceRing<emu::BeckerEvent> s_portRing;
emu::TraceRing<emu::DwNetEvent> s_netRing;
emu::BeckerEvent* s_portBuf;
emu::DwNetEvent* s_netBuf;
std::atomic<bool> s_netOn{false};   // a lock-free look first, so off costs this task nothing

void netEvent(emu::DwNetEv kind, const uint8_t* p, size_t n)
{
    if (!s_netOn.load(std::memory_order_relaxed)) return;
    emu::DwNetEvent e{uint32_t(esp_timer_get_time()), uint16_t(n > 0xFFFF ? 0xFFFF : n), kind, {}};
    if (p) memcpy(e.data, p, n < sizeof e.data ? n : sizeof e.data);
    Lock lock;
    if (s_netBuf) s_netRing.push(e);
}

void barrierOnCore1(void*) {}

bool wifiUp() { return wifiState() == WifiState::Connected; }

// One try's socket, non-blocking, its connect under way, or -1 with *err. fixed: from
// DwLocalPort::kPort (SO_REUSEADDR, bind); *busy then says that the fixed port could not be
// used for this try (DwLocalPort::fallBack), so the caller tries again from an ephemeral one.
int startConnect(const sockaddr_in& to, bool fixed, int* err, bool* busy)
{
    *busy = false;
    const int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) {
        *err = errno;
        return -1;
    }
    auto fail = [&](DwLocalPort::Step step) {
        *err = errno;
        *busy = fixed && DwLocalPort::fallBack(step, *err);
        close(s);
        return -1;
    };
    if (fixed) {
        const int one = 1;
        if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) != 0) return fail(DwLocalPort::Step::Option);
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        local.sin_port = htons(DwLocalPort::kPort);
        if (bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof local) != 0) return fail(DwLocalPort::Step::Bind);
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    // lwIP's tcp_connect refuses a 4-tuple still in use (EADDRINUSE) at once, before any SYN.
    if (connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0 && errno != EINPROGRESS)
        return fail(DwLocalPort::Step::Connect);
    return s;
}

// Whether no pcb on the board has DwLocalPort::kPort (DwPortReturn). A bind on a scratch
// socket without SO_REUSEADDR: lwIP's tcp_bind then checks every pcb list, TIME_WAIT
// included, and with INADDR_ANY any pcb on that port fails it (ERR_USE, EADDRINUSE). A bound,
// unconnected pcb is CLOSED, so close() frees it at once (tcp_close_shutdown), no TIME_WAIT.
// Any other failure (no socket free) counts as busy: the link stays where it is.
bool fixedPortFree()
{
    const int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return false;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(DwLocalPort::kPort);
    const bool ok = bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof local) == 0;
    close(s);
    return ok;
}

// A connected, non-blocking TCP socket, or -1 with *err (0: the name did not resolve).
// From DwLocalPort::kPort (the header of dw_logic.h: that clears a single-connection server's
// dead connection after a power cycle), or, when that port cannot be used for this try, from
// an ephemeral port: counted in s_portFallbacks, the errno kept for dwTick's log. *fixed:
// the socket is from kPort.
int openSocket(int* err, bool* fixed)
{
    // netconn_gethostbyname, not getaddrinfo, which would link more libc for a port number
    // this code doesn't need. An IPv4 address is taken as it is, a name goes to DNS.
    ip_addr_t ip;
    if (netconn_gethostbyname(s_cfg.host, &ip) != ERR_OK || !IP_IS_V4(&ip)) {
        *err = 0;
        return -1;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = ip_2_ip4(&ip)->addr;
    addr.sin_port = htons(s_cfg.port);

    DwLocalPort::Try t;
    const int s = DwLocalPort::open([&](bool fromFixed, int* e, bool* busy) { return startConnect(addr, fromFixed, e, busy); },
                                    err, &t);
    *fixed = t.fixed;
    if (t.fellBack) {
        s_portFallbackErr.store(t.fixedErr, std::memory_order_relaxed);
        s_portFallbacks.fetch_add(1, std::memory_order_relaxed);
    }
    if (s < 0) return -1;
    fd_set wr;
    FD_ZERO(&wr);
    FD_SET(s, &wr);
    timeval tv{kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
    const int r = select(s + 1, nullptr, &wr, nullptr, &tv);
    int soErr = 0;
    socklen_t len = sizeof soErr;
    if (r <= 0) soErr = r == 0 ? ETIMEDOUT : errno;
    else if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soErr, &len) != 0) soErr = errno;
    if (soErr) {
        *err = soErr;
        close(s);
        return -1;
    }
    const int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    const int idle = kKeepIdleS, intvl = kKeepIntvlS, cnt = kKeepCnt;
    if (setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one) != 0
        || setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle) != 0
        || setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl) != 0
        || setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt) != 0) {
        int none = 0;
        s_keepaliveErr.compare_exchange_strong(none, errno ? errno : -1, std::memory_order_relaxed);
    }
    return s;
}

// FIN to the server, wait (briefly) for its own, then close: a server with one slot frees it.
void closeGraceful(int s)
{
    shutdown(s, SHUT_WR);
    const uint32_t t0 = now();
    while (now() - t0 < kCloseWaitMs) {
        const int n = recv(s, s_rxBuf, kBufSize, MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) break;
        if (n < 0) vTaskDelay(pdMS_TO_TICKS(5));
    }
    close(s);
}

// PortReturn: closed to reconnect from the fixed port (DwPortReturn).
enum class End : uint8_t { Wifi, Error, Shutdown, PortReturn };

// What was taken from the tx ring and not yet all sent (DwChunk). It outlives a connection:
// after a drop its rest goes on the next one, after the unanswered copy that holds its sent
// part (the header's rule). Only a CoCo reset drops it.
DwChunk s_chunk;

size_t popTx(uint8_t* p, size_t max) { return g_machine.becker.txPop(p, max); }

// Mirrored for dwStats only where they change: an overflow in pushTx, a new connection.
void replayCounts()
{
    s_replays.store(s_replay.replays(), std::memory_order_relaxed);
    s_replayOverflows.store(s_replay.overflows(), std::memory_order_relaxed);
    s_replaySkipped.store(s_replay.skipped(), std::memory_order_relaxed);
}

// One connection's state: the reply timing and the pacing.
struct Conn {
    int s;
    uint32_t rxAt = 0;          // when server bytes went into the ring, 0: all read
    bool unanswered = false;    // bytes sent since the server's last byte (DwPortReturn)
    DwPacer pacer;
};

// Sends what the CoCo wrote. *blocked: the socket took less than all of it. False on an error.
bool pushTx(Conn& c, int* err, bool* blocked)
{
    *blocked = false;
    for (;;) {
        if (!s_chunk.refill(popTx)) return true;
        const int n = send(c.s, s_chunk.rest(), s_chunk.restLen(), MSG_DONTWAIT);
        if (n > 0) {
            const uint32_t t = now();
            netEvent(emu::DwNetEv::Send, s_chunk.rest(), size_t(n));
            if (s_replay.sent(s_chunk.rest(), size_t(n), t)) replayCounts();
            s_chunk.sent(size_t(n));
            s_toServer.fetch_add(uint32_t(n), std::memory_order_relaxed);
            c.pacer.sent(t);
            c.unanswered = true;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            *blocked = true;
            return true;
        } else {
            *err = n < 0 ? errno : kErrClosed;
            return false;
        }
    }
}

// Server -> CoCo: only what the ring takes, the rest stays in the socket (TCP flow control).
// *space: what is left in the ring. False on an error or a close.
bool pullRx(Conn& c, int* err, size_t* space)
{
    emu::Becker& b = g_machine.becker;
    // Only this task shrinks rxSpace (core 1 only grows it), so a push of at most space
    // takes all of it: rxPush's count needs no check.
    *space = b.rxSpace();
    while (*space) {
        if (b.resetRequested()) return true;    // nothing more of the old session
        const int n = recv(c.s, s_rxBuf, *space < kBufSize ? *space : kBufSize, MSG_DONTWAIT);
        if (n > 0) {
            netEvent(emu::DwNetEv::Recv, s_rxBuf, size_t(n));
            b.rxPush(s_rxBuf, size_t(n));
            s_replay.received();        // answered: never replayed
            s_fromServer.fetch_add(uint32_t(n), std::memory_order_relaxed);
            const uint32_t t = now();
            if (!c.rxAt) c.rxAt = t | 1;
            c.pacer.received(t);
            c.unanswered = false;
            *space -= size_t(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return true;
        } else {
            *err = n < 0 ? errno : kErrClosed;
            return false;
        }
    }
    return true;
}

// A CoCo reset, on the same connection: rx flushed, the old request (the unsent rest of it,
// and the ring's bytes from before the reset) dropped, the old reply drained until it has
// been quiet DwResync::kQuietMs. Until the end the port shows nothing waiting; what the CoCo
// writes meanwhile is kept and sent after.
bool resync(Conn& c, int* err)
{
    emu::Becker& b = g_machine.becker;
    b.setLinkUp(false);         // the rx flush; tx's pre-reset bytes go at clearReset
    s_chunk.drop();             // and so does the unsent rest of the old request
    s_replay.reset();           // and its unanswered copy
    c.rxAt = 0;
    DwResync r;
    r.start(now());
    while (!r.done(now())) {
        const int n = recv(c.s, s_rxBuf, kBufSize, MSG_DONTWAIT);
        if (n > 0) {
            netEvent(emu::DwNetEv::Recv, s_rxBuf, size_t(n));     // the old reply, thrown away
            r.got(uint32_t(n), now());
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            vTaskDelay(1);
        } else {
            *err = n < 0 ? errno : kErrClosed;
            b.clearReset();
            return false;
        }
    }
    s_resyncs.fetch_add(1, std::memory_order_relaxed);
    s_resyncDiscarded.fetch_add(r.discarded(), std::memory_order_relaxed);
    b.clearReset();
    b.setLinkUp(true);
    c.pacer.start(now());
    return true;
}

// The unanswered copy on the new connection, if the header's rule lets it go (at most
// kReplaySendMs for room in the socket, which takes kBufSize at once in practice). The chunk
// is topped up first, so DwReplay sees what is queued behind the copy; a skipped request's
// rest is dropped from the chunk's front, so it never goes out alone. False on an error:
// the copy is kept for the next connection, as no server has it.
bool replay(Conn& c, int* err)
{
    if (s_replay.pending()) s_chunk.topUp(popTx);
    const size_t len = s_replay.start(now(), !s_cfg.romTimeout, s_chunk.restLen());
    s_chunk.discard(s_replay.skippedRest());
    replayCounts();             // a skip
    const uint8_t* p = s_replay.data();
    size_t off = 0;
    const uint32_t t0 = now();
    while (off < len) {
        const int n = send(c.s, p + off, len - off, MSG_DONTWAIT);
        if (n > 0) {
            off += size_t(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (now() - t0 >= kReplaySendMs) {
                *err = ETIMEDOUT;
                return false;
            }
            fd_set wr;
            FD_ZERO(&wr);
            FD_SET(c.s, &wr);
            timeval tv{0, 10000};
            if (select(c.s + 1, nullptr, &wr, nullptr, &tv) < 0) {
                *err = errno;
                return false;
            }
            continue;
        }
        *err = n < 0 ? errno : kErrClosed;
        return false;
    }
    if (len) {
        const uint32_t t = now();
        netEvent(emu::DwNetEv::Replay, p, len);
        s_toServer.fetch_add(uint32_t(len), std::memory_order_relaxed);
        s_replay.replayed(t);
        c.pacer.sent(t);            // its reply is due
        c.unanswered = true;
        replayCounts();
    }
    return true;
}

// Moves bytes until WiFi goes away, a socket error (*err), dwShutdown, or an idle moment to go
// back to the fixed port (DwPortReturn). The unanswered copy goes first (the header's rule).
End runLink(int s, int* err)
{
    emu::Becker& b = g_machine.becker;
    Conn c;
    c.s = s;
    c.pacer.start(now());
    if (!replay(c, err)) return End::Error;
    uint32_t wifiAt = now();
    for (;;) {
        if (s_shutdownReq.load(std::memory_order_acquire)) return End::Shutdown;
        if (b.resetRequested() && !resync(c, err)) return End::Error;
        uint32_t t = now();
        if (t - wifiAt >= kWifiCheckMs) {
            wifiAt = t;
            if (!wifiUp()) return End::Wifi;
        }
        if (c.rxAt && b.rxPending() == 0) {
            const uint32_t dt = t - c.rxAt;
            if (dt > s_maxReplyMs.load(std::memory_order_relaxed)) s_maxReplyMs.store(dt, std::memory_order_relaxed);
            if (dt > kSlowReplyMs) s_slowReplies.fetch_add(1, std::memory_order_relaxed);
            c.rxAt = 0;
        }

        // Idle: a tick's sleep and a look at the tx ring, no lwIP but the liveness recv. Bytes
        // the CoCo has not read yet don't count: with the menu open it may not read them for
        // minutes.
        if (!c.pacer.active(t) && !b.txPending() && s_chunk.done()) {
            if (c.pacer.livenessDue(t)) {
                size_t space;
                if (!pullRx(c, err, &space)) return End::Error;
            }
            // Nothing in flight: no request sent unanswered (a CoCo in DWRead), nothing queued,
            // nothing the CoCo has not read (the close's rx flush would lose it). Nothing is
            // sent after this look: a request the CoCo writes from here on stays in the tx
            // ring and goes first on the new connection. t again: the recv may have stamped
            // the pacer later than t.
            t = now();
            // g_paused: an atomic that emuTask (core 1) writes and this task (core 0) only loads.
            // A stale true (just resumed) only delays the move.
            const DwPortReturn::Link l{c.pacer.active(t), b.rxPending() != 0,
                                       c.unanswered || s_replay.pending() != 0, b.resetRequested(),
                                       g_paused.load(std::memory_order_acquire), c.pacer.quietFor(t)};
            if (s_portReturn.checkDue(l, t) && s_portReturn.move(fixedPortFree())) {
                s_portReturns.store(s_portReturn.returns(), std::memory_order_relaxed);
                return End::PortReturn;
            }
            vTaskDelay(1);
            continue;
        }

        bool blocked;
        if (!pushTx(c, err, &blocked)) return End::Error;
        size_t space;
        if (!pullRx(c, err, &space)) return End::Error;
        // Waiting on the socket only while a reply is due or bytes are moving; else a tick.
        t = now();
        if (!blocked && !c.pacer.awaiting(t) && (!space || !c.pacer.active(t))) {
            vTaskDelay(1);
            continue;
        }
        fd_set rd, wr;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        if (space) FD_SET(s, &rd);
        if (blocked) FD_SET(s, &wr);
        timeval tv{0, kPollUs};
        if (select(s + 1, &rd, &wr, nullptr, &tv) < 0) {
            *err = errno;
            return End::Error;
        }
    }
}

void dwTask(void*)
{
    emu::Becker& b = g_machine.becker;
    for (;;) {
        if (s_shutdownReq.load(std::memory_order_acquire)) {
            s_shutdownDone.store(true, std::memory_order_release);
            vTaskDelay(portMAX_DELAY);  // the board is about to restart
            continue;
        }
        if (!wifiUp()) {
            {
                Lock lock;
                s_link.waitWifi();
            }
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
        bool wait;
        {
            Lock lock;
            wait = s_link.state() == DwState::Failed && !s_link.retryDue(now());
            if (!wait) s_link.connecting();
        }
        if (wait) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        int err = 0;
        bool fixed;
        const int s = openSocket(&err, &fixed);
        if (s < 0) {
            Lock lock;
            s_link.failed(err, now());
            continue;
        }
        s_portReturn.connected(fixed, now());
        // A reset while the link was down needs no drain: drop the old request (the chunk and
        // the unanswered copy), keep what the CoCo wrote since. Otherwise what is queued is
        // the request the CoCo waits on, sent by the header's rule: the copy, the chunk's rest,
        // the ring. Keyed off clearReset's own answer, so a reset that lands just before it
        // is never consumed without the drop.
        if (b.clearReset()) {
            s_chunk.drop();
            s_replay.reset();
        }
        b.setLinkUp(true);
        {
            Lock lock;
            s_link.connected();
        }
        netEvent(emu::DwNetEv::Connect, nullptr, 0);
        const End end = runLink(s, &err);
        b.setLinkUp(false);
        netEvent(emu::DwNetEv::Close, nullptr, end == End::Error ? size_t(err) : 0);
        if (end == End::Error) close(s);    // it failed: nothing to say goodbye to
        else closeGraceful(s);
        Lock lock;
        if (end == End::Shutdown) s_link.shutDown();
        else if (end == End::Wifi) s_link.waitWifi();
        else if (end == End::Error) s_link.failed(err, now());
        // PortReturn: the next pass connects at once (Connecting, from the fixed port).
    }
}

} // namespace

void dwBegin(bool network, DwCfg cfg, const NetDw& dw)
{
    s_cfg = dw;
    s_enabled = network && cfg == DwCfg::Ok;
    s_lock = xSemaphoreCreateMutex();
    s_link.configure(network, cfg, dw.host, dw.port);
    if (!s_enabled) return;
    s_txBuf = static_cast<uint8_t*>(heap_caps_malloc(kBufSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    s_rxBuf = static_cast<uint8_t*>(heap_caps_malloc(kBufSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    s_replayBuf = static_cast<uint8_t*>(heap_caps_malloc(kBufSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!s_txBuf || !s_rxBuf || !s_replayBuf) {
        Serial.println("dw: no memory for the socket buffers, DriveWire off");
        heap_caps_free(s_txBuf);
        heap_caps_free(s_rxBuf);
        heap_caps_free(s_replayBuf);
        s_txBuf = s_rxBuf = s_replayBuf = nullptr;
        Lock lock;
        s_link.failed(ENOMEM, now());
        return;
    }
    s_replay.attach(s_replayBuf, kBufSize);
    s_chunk.attach(s_txBuf, kBufSize);
    if (xTaskCreatePinnedToCore(dwTask, "dw", kStack, nullptr, kPriority, &s_task, 0) != pdPASS) {
        Serial.println("dw: cannot start the client task, DriveWire off");
        Lock lock;
        s_link.failed(ENOMEM, now());
        s_task = nullptr;
    }
}

bool dwShutdown(uint32_t timeoutMs)
{
    if (!s_task) return true;
    s_shutdownReq.store(true, std::memory_order_release);
    const uint32_t t0 = now();
    while (!s_shutdownDone.load(std::memory_order_acquire)) {
        if (now() - t0 >= timeoutMs) return false;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return true;
}

bool dwEnabled() { return s_enabled; }
const NetDw& dwConfig() { return s_cfg; }

DwState dwState()
{
    Lock lock;
    return s_link.state();
}

void dwStatusText(char* out, size_t n)
{
    Lock lock;
    s_link.text(out, n);
}

void dwStats(DwStats* out)
{
    const emu::Becker& b = g_machine.becker;
    out->toServer = s_toServer.load(std::memory_order_relaxed);
    out->fromServer = s_fromServer.load(std::memory_order_relaxed);
    out->cocoRead = b.bytesToCoco();
    out->cocoWrote = b.bytesFromCoco();
    out->txDropped = b.txDropped();
    out->underruns = b.underruns();
    out->maxReplyMs = s_maxReplyMs.load(std::memory_order_relaxed);
    out->resyncs = s_resyncs.load(std::memory_order_relaxed);
    out->resyncDiscarded = s_resyncDiscarded.load(std::memory_order_relaxed);
    out->replays = s_replays.load(std::memory_order_relaxed);
    out->replayOverflows = s_replayOverflows.load(std::memory_order_relaxed);
    out->replaySkipped = s_replaySkipped.load(std::memory_order_relaxed);
    out->portFallbacks = s_portFallbacks.load(std::memory_order_relaxed);
    out->portReturns = s_portReturns.load(std::memory_order_relaxed);
    Lock lock;
    out->connects = s_link.connects();
    out->lost = s_link.lost();
}

void dwTick()
{
    if (!s_enabled) return;
    static uint32_t logged = 0;
    static bool keepaliveLogged = false;
    static uint32_t fallbacksLogged = 0, returnsLogged = 0;
    if (!keepaliveLogged) {
        const int e = s_keepaliveErr.load(std::memory_order_relaxed);
        if (e) {
            keepaliveLogged = true;
            Serial.printf("dw: TCP keepalive not set (%d), a lost server goes unnoticed\n", e);
        }
    }
    const uint32_t fallbacks = s_portFallbacks.load(std::memory_order_relaxed);
    if (fallbacks != fallbacksLogged) {
        fallbacksLogged = fallbacks;
        Serial.printf("dw: local port %u not usable (%d), the try went from an ephemeral port (portFallbacks=%u)\n",
                      unsigned(DwLocalPort::kPort), s_portFallbackErr.load(std::memory_order_relaxed), unsigned(fallbacks));
    }
    const uint32_t returns = s_portReturns.load(std::memory_order_relaxed);
    if (returns != returnsLogged) {
        returnsLogged = returns;
        Serial.printf("dw: local port %u free again, the link idle: reconnecting from it (portReturns=%u)\n",
                      unsigned(DwLocalPort::kPort), unsigned(returns));
    }
    char text[80];
    uint32_t changes;
    DwState st;
    uint32_t delay;
    {
        Lock lock;
        changes = s_link.changes();
        st = s_link.state();
        delay = s_link.lastRetryDelayMs();
        s_link.text(text, sizeof text);
    }
    const bool changed = changes != logged;
    logged = changes;
    if (changed) {
        if (st == DwState::Failed) Serial.printf("dw: %s, retry in %u s\n", text, unsigned(delay / 1000));
        else Serial.printf("dw: %s\n", text);
    }
#ifndef VGA_STATS
    if (!changed) return;
#endif
    DwStats d;
    dwStats(&d);
    Serial.printf("dw: to server=%u from server=%u coco read=%u wrote=%u txDropped=%u underruns=%u connects=%u lost=%u "
                  "maxReplyMs=%u slow=%u resets=%u discarded=%u replays=%u replayOverflows=%u replaySkipped=%u portFallbacks=%u portReturns=%u",
                  unsigned(d.toServer), unsigned(d.fromServer), unsigned(d.cocoRead), unsigned(d.cocoWrote),
                  unsigned(d.txDropped), unsigned(d.underruns), unsigned(d.connects), unsigned(d.lost), unsigned(d.maxReplyMs),
                  unsigned(s_slowReplies.load(std::memory_order_relaxed)), unsigned(d.resyncs),
                  unsigned(d.resyncDiscarded), unsigned(d.replays), unsigned(d.replayOverflows),
                  unsigned(d.replaySkipped), unsigned(d.portFallbacks), unsigned(d.portReturns));
#ifdef VGA_STATS
    // Only here: uxTaskGetStackHighWaterMark is IRAM code the plain build otherwise doesn't link.
    Serial.printf(" stackFree=%u", s_task ? unsigned(uxTaskGetStackHighWaterMark(s_task)) : 0u);
#endif
    Serial.println();
}

// --- the trace --------------------------------------------------------------------------

bool dwTraceEnable(bool on)
{
    emu::Becker& b = g_machine.becker;
    if (!on) {
        if (!s_portBuf && !s_netBuf) return true;
        b.setTrace(nullptr, nullptr);
        s_netOn.store(false, std::memory_order_relaxed);
        // Core 1 may be inside a push: a frame boundary (or a pause tick) on core 1 after the
        // detach means it is out. Without that answer, keep the buffers (detached).
        if (!debugRunOnCore1(barrierOnCore1, nullptr, 1000)) {
            Serial.println("dw: core 1 did not answer, the Becker trace stays allocated (detached)");
            return false;
        }
        emu::BeckerEvent* const port = s_portBuf;
        emu::DwNetEvent* net;
        {
            Lock lock;
            net = s_netBuf;
            s_netBuf = nullptr;
            s_netRing.attach(nullptr, 0);
        }
        s_portBuf = nullptr;
        s_portRing.attach(nullptr, 0);
        heap_caps_free(port);
        heap_caps_free(net);
        return true;
    }
    if (!s_enabled) return false;
    // Buffers kept by an off that core 1 did not answer are used again, never freed here.
    emu::BeckerEvent* port = s_portBuf;
    emu::DwNetEvent* net = s_netBuf;
    if (!port) port = static_cast<emu::BeckerEvent*>(heap_caps_malloc(kDwTracePort * sizeof(emu::BeckerEvent), MALLOC_CAP_SPIRAM));
    if (!net) net = static_cast<emu::DwNetEvent*>(heap_caps_malloc(kDwTraceNet * sizeof(emu::DwNetEvent), MALLOC_CAP_SPIRAM));
    if (!port || !net) {
        if (port != s_portBuf) heap_caps_free(port);
        if (net != s_netBuf) heap_caps_free(net);
        Serial.println("dw: no PSRAM for the Becker trace");
        return false;
    }
    // The port ring is not attached to the port yet (or was detached), so core 1 is not
    // pushing into it.
    s_portBuf = port;
    s_portRing.attach(s_portBuf, kDwTracePort);
    {
        Lock lock;
        s_netBuf = net;
        s_netRing.attach(net, kDwTraceNet);
    }
    s_netOn.store(true, std::memory_order_relaxed);
    b.setTrace(&s_portRing, g_machine.traceStamp());
    return true;
}

size_t dwTraceCopyPort(emu::BeckerEvent* out, size_t max, uint32_t* lost)
{
    if (!s_portBuf) {
        if (lost) *lost = 0;
        return 0;
    }
    return s_portRing.copy(out, max, lost);
}

size_t dwTraceCopyNet(emu::DwNetEvent* out, size_t max, uint32_t* lost)
{
    Lock lock;
    return s_netRing.copy(out, max, lost);  // 0, *lost 0, when off
}

void dwTraceClear()
{
    s_portRing.clear();
    Lock lock;
    s_netRing.clear();
}

bool dwTraceActive() { return s_netOn.load(std::memory_order_relaxed); }
