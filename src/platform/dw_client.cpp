// license:BSD-3-Clause
// copyright-holders:reyco
// The DriveWire client: the machine's Becker port (emu/becker.h) to a DriveWire server
// (pyDriveWire, DW4, lwwire, FujiNet-PC) over TCP, after TTGO-VGA32-COCO's dw_client.cpp.
// Plain lwIP sockets on a task of its own, core 0, low priority.
//
// The wake: this task polls. While connected it waits in select() for the socket to be
// readable (so a reply goes into the ring as soon as it lands) with a 1 ms timeout, and
// each pass takes what the CoCo wrote. Core 1 does nothing for it beyond the ring push: no
// FreeRTOS call, no per-line check, nothing more in IRAM. The cost of polling is a wake a
// millisecond on core 0 while connected; the latency it adds (<= 1 ms) is small next to the
// frame pacing: core 1 runs a frame of CoCo time in a burst, then sleeps (docs/perf.md).
//
// Nothing here prints from the task: it updates the state under s_lock and dwTick
// (sysTask, once a second) logs.
#include <Arduino.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "lwip/api.h"
#include "lwip/sockets.h"
#include "platform/platform.h"

namespace {

constexpr uint32_t kStack = 3072;
constexpr UBaseType_t kPriority = 1;
constexpr int kConnectTimeoutMs = 3000;
constexpr int kPollUs = 1000;
constexpr uint32_t kSlowReplyMs = 400;
constexpr int kErrClosed = ECONNRESET;      // the server closed the connection

DwLink s_link;
SemaphoreHandle_t s_lock;
NetDw s_cfg;
bool s_enabled;
TaskHandle_t s_task;
std::atomic<uint32_t> s_toServer{0}, s_fromServer{0}, s_maxReplyMs{0}, s_slowReplies{0};
// The socket buffers, off the stack and taken from the heap only when DriveWire is on, so
// Network Off and DriveWire off don't pay for them in static DRAM.
constexpr size_t kBufSize = 512;
uint8_t *s_txBuf, *s_rxBuf;

struct Lock {
    Lock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { if (s_lock) xSemaphoreGive(s_lock); }
};

uint32_t now() { return millis(); }

bool wifiUp() { return wifiState() == WifiState::Connected; }

// A connected, non-blocking TCP socket, or -1 with *err (0: the name did not resolve).
int openSocket(int* err)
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

    const int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) {
        *err = errno;
        return -1;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 && errno != EINPROGRESS) {
        *err = errno;
        close(s);
        return -1;
    }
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
    return s;
}

enum class End : uint8_t { Reset, Wifi, Error };

// Moves bytes until a CoCo reset, WiFi going away or a socket error (*err).
End runLink(int s, int* err)
{
    emu::Becker& b = g_machine.becker;
    size_t txLen = 0, txOff = 0;
    uint32_t rxAt = 0;          // when server bytes went into the ring, 0: all read
    for (uint32_t pass = 0;; pass++) {
        if (b.resetRequested()) return End::Reset;
        if ((pass & 63) == 0 && !wifiUp()) return End::Wifi;

        if (rxAt && b.rxPending() == 0) {
            const uint32_t dt = now() - rxAt;
            if (dt > s_maxReplyMs.load(std::memory_order_relaxed)) s_maxReplyMs.store(dt, std::memory_order_relaxed);
            if (dt > kSlowReplyMs) s_slowReplies.fetch_add(1, std::memory_order_relaxed);
            rxAt = 0;
        }

        // CoCo -> server.
        bool txBlocked = false;
        for (;;) {
            if (txOff == txLen) {
                txLen = b.txPop(s_txBuf, kBufSize);
                txOff = 0;
                if (!txLen) break;
            }
            const int n = send(s, s_txBuf + txOff, txLen - txOff, MSG_DONTWAIT);
            if (n > 0) {
                txOff += size_t(n);
                s_toServer.fetch_add(uint32_t(n), std::memory_order_relaxed);
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                txBlocked = true;
                break;
            } else {
                *err = n < 0 ? errno : kErrClosed;
                return End::Error;
            }
        }

        // Server -> CoCo: only what the ring takes, the rest stays in the socket (TCP
        // flow control).
        // Only this task shrinks rxSpace (core 1 only grows it), so a push of at most space
        // takes all of it: rxPush's count needs no check.
        size_t space = b.rxSpace();
        while (space) {
            if (b.resetRequested()) return End::Reset;      // nothing more of the old session
            const int n = recv(s, s_rxBuf, space < kBufSize ? space : kBufSize, MSG_DONTWAIT);
            if (n > 0) {
                b.rxPush(s_rxBuf, size_t(n));
                s_fromServer.fetch_add(uint32_t(n), std::memory_order_relaxed);
                if (!rxAt) rxAt = now() | 1;
                space -= size_t(n);
            } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                break;
            } else {
                *err = n < 0 ? errno : kErrClosed;
                return End::Error;
            }
        }

        fd_set rd, wr;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        if (space) FD_SET(s, &rd);
        if (txBlocked) FD_SET(s, &wr);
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
        const int s = openSocket(&err);
        if (s < 0) {
            Lock lock;
            s_link.failed(err, now());
            continue;
        }
        // A reset before the link came up needs no new connection: the rings are empty.
        b.clearReset();
        b.setLinkUp(true);
        {
            Lock lock;
            s_link.connected();
        }
        const End end = runLink(s, &err);
        close(s);               // a FIN: a server with one slot frees it
        b.setLinkUp(false);
        Lock lock;
        if (end == End::Reset) {
            b.clearReset();
            s_link.resetDrop(); // and at once again
        } else if (end == End::Wifi) {
            s_link.waitWifi();
        } else {
            s_link.failed(err, now());
        }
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
    if (!s_txBuf || !s_rxBuf) {
        Serial.println("dw: no memory for the socket buffers, DriveWire off");
        heap_caps_free(s_txBuf);
        heap_caps_free(s_rxBuf);
        s_txBuf = s_rxBuf = nullptr;
        Lock lock;
        s_link.failed(ENOMEM, now());
        return;
    }
    if (xTaskCreatePinnedToCore(dwTask, "dw", kStack, nullptr, kPriority, &s_task, 0) != pdPASS) {
        Serial.println("dw: cannot start the client task, DriveWire off");
        Lock lock;
        s_link.failed(ENOMEM, now());
        s_task = nullptr;
    }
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
    Lock lock;
    out->connects = s_link.connects();
}

void dwTick()
{
    if (!s_enabled) return;
    static uint32_t logged = 0;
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
    Serial.printf("dw: to server=%u from server=%u coco read=%u wrote=%u txDropped=%u underruns=%u connects=%u "
                  "maxReplyMs=%u slow=%u",
                  unsigned(d.toServer), unsigned(d.fromServer), unsigned(d.cocoRead), unsigned(d.cocoWrote),
                  unsigned(d.txDropped), unsigned(d.underruns), unsigned(d.connects), unsigned(d.maxReplyMs),
                  unsigned(s_slowReplies.load(std::memory_order_relaxed)));
#ifdef VGA_STATS
    // Only here: uxTaskGetStackHighWaterMark is IRAM code the plain build otherwise doesn't link.
    Serial.printf(" stackFree=%u", s_task ? unsigned(uxTaskGetStackHighWaterMark(s_task)) : 0u);
#endif
    Serial.println();
}
