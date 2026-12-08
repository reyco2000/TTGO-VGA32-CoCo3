// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/dw_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The DriveWire client's state, as dw_client.cpp drives it. Host-tested.
// ============================================================================

// The DriveWire client's state, as dw_client.cpp drives it and the WiFi screen shows it.
// Nothing of the board: the native tests run it, the time a millisecond count (wraps fine).
//
//   Off          the port is not enabled this boot (Network Off, or drivewire= not on)
//   NoHost       drivewire=on with no dw_host= ("No host")
//   BadConfig    dw_host= or dw_port= that can't be used ("Bad network.cfg")
//   WaitWifi     enabled, the station not connected yet
//   Connecting   resolving the name / TCP connect under way
//   Connected    the link is up
//   Failed       the resolve, the connect or the link failed with an errno (0: the name did
//                not resolve), and a new try is due: 1 s after the first failure, then 2,
//                4, 8, 16, and 30 s from then on. A connection sets it back to 1 s.
//                ECONNABORTED shows as "Server lost": lwIP aborted the connection, after the
//                keepalive probes (dw_client.cpp) or the retransmissions went unanswered.
#pragma once
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "platform/net_config.h"

enum class DwState : uint8_t { Off, NoHost, BadConfig, WaitWifi, Connecting, Connected, Failed };

class DwLink {
public:
    static constexpr uint32_t kFirstRetryMs = 1000, kMaxRetryMs = 30000;
    static constexpr int kErrLost = ECONNABORTED;   // lwIP gave up on the server (ERR_ABRT)

    // At boot: what network.cfg gave (only Ok and Network On makes it WaitWifi).
    void configure(bool network, DwCfg cfg, const char* host, uint16_t port)
    {
        snprintf(host_, sizeof host_, "%s", host ? host : "");
        port_ = port;
        if (!network || cfg == DwCfg::Off) set(DwState::Off);
        else if (cfg == DwCfg::NoHost) set(DwState::NoHost);
        else if (cfg != DwCfg::Ok) set(DwState::BadConfig);
        else set(DwState::WaitWifi);
    }
    bool enabled() const { return state_ >= DwState::WaitWifi; }

    // The station lost its IP (or has none yet): wait for it, no backoff owed.
    void waitWifi()
    {
        if (enabled() && state_ != DwState::WaitWifi) set(DwState::WaitWifi);
    }
    void connecting() { set(DwState::Connecting); }
    void connected()
    {
        delayMs_ = kFirstRetryMs;
        connects_++;
        set(DwState::Connected);
    }
    // dwShutdown closed the connection for a restart: Off from here.
    void shutDown() { set(DwState::Off); }
    // A failure (err 0: no address for the name): the next try in delayMs.
    // A lost server while Connected counts in lost().
    void failed(int err, uint32_t nowMs)
    {
        if (state_ == DwState::Connected && err == kErrLost) lost_++;
        err_ = err;
        retryAt_ = nowMs + delayMs_;
        lastDelayMs_ = delayMs_;
        delayMs_ = delayMs_ * 2 > kMaxRetryMs ? kMaxRetryMs : delayMs_ * 2;
        set(DwState::Failed);
    }
    // While Failed: true once the next try is due.
    bool retryDue(uint32_t nowMs) const { return state_ == DwState::Failed && int32_t(nowMs - retryAt_) >= 0; }

    DwState state() const { return state_; }
    int err() const { return err_; }
    uint32_t lastRetryDelayMs() const { return lastDelayMs_; }
    uint32_t connects() const { return connects_; }
    uint32_t lost() const { return lost_; }         // connections lwIP aborted (kErrLost)
    uint32_t changes() const { return changes_; }   // up on every change, for the log

    // The WiFi panel's DriveWire line: Off, No host, Bad network.cfg, Waiting for WiFi,
    // Connecting host:port, Connected host:port, Server lost, Failed (errno), Failed (DNS).
    void text(char* out, size_t n) const
    {
        switch (state_) {
        case DwState::Off:        snprintf(out, n, "Off"); break;
        case DwState::NoHost:     snprintf(out, n, "No host"); break;
        case DwState::BadConfig:  snprintf(out, n, "Bad network.cfg"); break;
        case DwState::WaitWifi:   snprintf(out, n, "Waiting for WiFi"); break;
        case DwState::Connecting: snprintf(out, n, "Connecting %s:%u", host_, unsigned(port_)); break;
        case DwState::Connected:  snprintf(out, n, "Connected %s:%u", host_, unsigned(port_)); break;
        default:
            if (err_ == kErrLost) snprintf(out, n, "Server lost");
            else if (err_) snprintf(out, n, "Failed (%d)", err_);
            else snprintf(out, n, "Failed (DNS)");
            break;
        }
    }

private:
    void set(DwState s)
    {
        state_ = s;
        changes_++;
    }

    DwState state_ = DwState::Off;
    char host_[kDwHostMax + 1] = {};
    uint16_t port_ = kDwDefaultPort;
    int err_ = 0;
    uint32_t retryAt_ = 0, delayMs_ = kFirstRetryMs, lastDelayMs_ = 0, connects_ = 0, lost_ = 0, changes_ = 0;
};

// The board's local TCP port (Task 53). Every connection goes from kPort, so after a power
// cycle, a flash or a reset the board's first SYN carries the 4-tuple of the connection the
// server still holds (a power cycle sends no FIN). The server's TCP answers a SYN on an
// established connection with a challenge ACK (RFC 5961 4.2; Linux tcp_validate_incoming),
// lwIP has no such connection and answers that ACK with a RST (tcp_in.c, SYN_SENT), whose
// sequence number is the server's RCV.NXT, so the server drops its dead connection; lwIP
// sends its SYN again at once, and the board connects to a server free again. kPort is
// below lwIP's ephemeral range (0xC000-0xFFFF), so no other socket of the board is ever
// given it. The 4-tuple holds the board's IP, so two boards on one server don't clash.
//
// The socket gets SO_REUSEADDR (lwIP SO_REUSE is on), so the board's own TIME_WAIT (2 MSL,
// 120 s, after a close the board started) does not fail the bind; lwIP's tcp_connect still
// refuses the same 4-tuple while that TIME_WAIT (or a closing connection) lasts, with
// EADDRINUSE. Then, and when the option or the bind fail, that try goes from an ephemeral
// port (fallBack), and it is counted. Other connect errors are the try's own. After a close
// the board started with the server reachable, the server got the FIN and holds nothing
// stale; after a WiFi loss the FIN may not have gone, so the server may still hold the old
// 48504 connection, and the link must go back to 48504 later (DwPortReturn), or the next
// power cycle would meet a stale connection the fixed port cannot clear.
struct DwLocalPort {
    static constexpr uint16_t kPort = 48504;
    enum class Step : uint8_t { Option, Bind, Connect };
    static bool fallBack(Step step, int err) { return step != Step::Connect || err == EADDRINUSE; }

    // What open() did: fixed, the socket is from kPort; fellBack, kPort could not be used
    // (fixedErr, that try's errno) and the try went from an ephemeral port.
    struct Try {
        bool fixed = true, fellBack = false;
        int fixedErr = 0;
    };
    // One connection try, as openSocket makes it. start(fixed, &err, &busy) is startConnect:
    // a socket with its connect under way, or -1 with *err, *busy when kPort was the reason.
    template <class Start>
    static int open(Start&& start, int* err, Try* t)
    {
        *t = Try{};
        bool busy = false;
        const int s = start(true, err, &busy);
        if (s >= 0 || !busy) return s;
        t->fixed = false;
        t->fellBack = true;
        t->fixedErr = *err;
        return start(false, err, &busy);
    }
};

// Back to the fixed port after a fallback (Task 53b). A connection from an ephemeral port
// lives until the next drop, maybe hours: a power cycle then meets the server's stale
// connection on that port, which the board's SYN from kPort does not name, and the old hang
// is back. So while the link is on an ephemeral port, at an idle moment (idle(): nothing in
// flight either way, the CoCo has read everything, no reset pending, the machine not paused,
// and kMoveQuietMs without a byte either way, running time only) and at most every
// kCheckMs, the caller asks whether kPort is free on the board (no lwIP pcb has it: its
// TIME_WAIT or a FIN_WAIT after a WiFi loss is gone); if so (move), it closes the link
// gracefully and reconnects from kPort at once. The server sees a FIN and accepts the new
// connection; one it still held on kPort is cleared by the SYN, as after a power cycle.
// connected() says where each new connection is from.
class DwPortReturn {
public:
    static constexpr uint32_t kCheckMs = 10000;
    // No byte either way for this long, with the machine running (not paused for any of it): a
    // READEX has a moment where only the CoCo is owed (its checksum after the 256 data bytes),
    // which the pacer's 20 ms cannot tell from idle once the emulator has been stopped there.
    static constexpr uint32_t kMoveQuietMs = 2000;
    struct Link {
        bool active;            // DwPacer: a reply due, or bytes moving in the last kQuietMs
        bool rxUnread;          // the CoCo has not read all the server sent
        bool unanswered;        // bytes sent on this connection since the server's last (or a copy held)
        bool resetPending;      // a CoCo reset not yet resynced
        bool paused;            // the machine is paused (g_paused: menu, debug API, screenshot)
        uint32_t quietMs;       // ms since the last byte either way (DwPacer::quietFor)
    };
    static bool idle(const Link& l) { return !(l.active || l.rxUnread || l.unanswered || l.resetPending || l.paused); }

    void connected(bool fixed, uint32_t nowMs)
    {
        away_ = !fixed;
        checkAt_ = nowMs;
        pausedAt_ = nowMs - kMoveQuietMs;
    }
    // Each idle look while connected: true when the caller checks kPort now. Every look
    // while paused restarts the quiet, so it counts running time only.
    bool checkDue(const Link& l, uint32_t nowMs)
    {
        if (l.paused) pausedAt_ = nowMs;
        if (!away_ || !idle(l) || nowMs - checkAt_ < kCheckMs) return false;
        const uint32_t sincePause = nowMs - pausedAt_;
        if ((l.quietMs < sincePause ? l.quietMs : sincePause) < kMoveQuietMs) return false;
        checkAt_ = nowMs;
        return true;
    }
    // The check's answer. True: close and reconnect from kPort (counted in returns()).
    bool move(bool portFree)
    {
        if (!portFree) return false;
        away_ = false;
        returns_++;
        return true;
    }
    bool away() const { return away_; }
    uint32_t returns() const { return returns_; }

private:
    bool away_ = false;
    uint32_t checkAt_ = 0, pausedAt_ = 0, returns_ = 0;
};

// How the client waits while connected (dw_client.cpp). Idle: no lwIP call but a recv every
// kLivenessMs (a closed or failed socket, or bytes the server sent on its own), and a 1-tick
// sleep that only looks at the tx ring. Active: select() on the socket with a 1 ms timeout,
// so a reply goes into the ring as it lands. Active from a send until the reply's first byte
// (at most kAwaitMaxMs: past that the liveness recv picks a late reply up), and then until
// kQuietMs pass with no byte either way. A send or bytes in either ring also make it active
// (the caller checks the rings).
class DwPacer {
public:
    static constexpr uint32_t kQuietMs = 20, kAwaitMaxMs = 1000, kLivenessMs = 500;

    void start(uint32_t nowMs)
    {
        awaiting_ = false;
        lastAt_ = nowMs - kQuietMs;     // idle
        checkAt_ = nowMs;
    }
    void sent(uint32_t nowMs)
    {
        awaiting_ = true;
        sentAt_ = lastAt_ = nowMs;
    }
    void received(uint32_t nowMs)
    {
        awaiting_ = false;
        lastAt_ = checkAt_ = nowMs;
    }
    bool active(uint32_t nowMs) const
    {
        if (awaiting_ && nowMs - sentAt_ < kAwaitMaxMs) return true;
        return nowMs - lastAt_ < kQuietMs;
    }
    // ms since the last byte either way (a send or a receive).
    uint32_t quietFor(uint32_t nowMs) const { return nowMs - lastAt_; }
    bool awaiting(uint32_t nowMs) const { return awaiting_ && nowMs - sentAt_ < kAwaitMaxMs; }
    // While idle: true every kLivenessMs (the caller then does one recv).
    bool livenessDue(uint32_t nowMs)
    {
        if (nowMs - checkAt_ < kLivenessMs) return false;
        checkAt_ = nowMs;
        return true;
    }

private:
    bool awaiting_ = false;
    uint32_t sentAt_ = 0, lastAt_ = 0, checkAt_ = 0;
};

// After a CoCo reset the connection is kept and what the server still sends for the old
// request is thrown away: until kQuietMs pass with no byte, or kMaxMs in all.
class DwResync {
public:
    static constexpr uint32_t kQuietMs = 50, kMaxMs = 500;

    void start(uint32_t nowMs)
    {
        startAt_ = lastAt_ = nowMs;
        discarded_ = 0;
    }
    void got(uint32_t n, uint32_t nowMs)
    {
        discarded_ += n;
        lastAt_ = nowMs;
    }
    bool done(uint32_t nowMs) const { return nowMs - lastAt_ >= kQuietMs || nowMs - startAt_ >= kMaxMs; }
    uint32_t discarded() const { return discarded_; }

private:
    uint32_t startAt_ = 0, lastAt_ = 0, discarded_ = 0;
};

// The bytes sent since the server's last byte: the request it has not answered (Task 52 and
// its fix round). A server restart, or a server lost to the keepalive, takes a request that
// went out in full with the old connection, and the standard HDB-DOS waits for its reply
// forever. So on the next connection the caller asks start() what to send first, sends that,
// and calls replayed(). The copy stays until the server's first byte (received()), so a
// replay that went into a stale server's backlog is sent again on the connection after
// (kMaxTries connections at most). A CoCo reset clears it too (the old request is dropped).
//
// Only one whole HDB-DOS disk request is sent again, since anything else would reach a fresh
// server as a new command and leave the link out of step until a CoCo reset (a READEX's
// checksum alone, whose first byte reads as an opcode; two commands; a fragment; NitrOS-9's
// virtual-channel traffic). The whole requests, as pyDriveWire v0.6 reads them
// (dwconstants.py, DWServer.cmdReadEx and cmdWrite):
//   OP_READEX $D2, OP_REREADEX $F2   opcode, drive, LSN (3)                    5 bytes
//   OP_WRITE $57, OP_REWRITE $77     opcode, drive, LSN (3), 256 data, checksum (2)  263 bytes
// Those are all HDB-DOS asks of the server for a disk. The copy and what is queued behind it
// (queued: the bytes the caller sends next) must be exactly one of them: a whole copy with
// nothing queued, or its start with exactly its rest queued, as a drop mid-request leaves it.
// More queued means the CoCo has moved on (a client that does not wait after a request), so
// the copy would go out as a duplicate or a false start. start() drops any other copy and
// counts it as skipped(), and then keeps nothing until the server's next byte or a reset (what
// follows is not a request's start). The same for a copy kMaxAgeMs old (since it last went
// out: never replayed into a much later session), one tried kMaxTries times, and with the
// timeout ROM (allowed false: that HDB-DOS gave up after 2 s and has retried by the time the
// board reconnects, so the replay's reply would land unasked). When the skipped copy is a
// request's start with at least its rest queued, that rest is part of the same skip:
// skippedRest() says how many bytes at the queue's front the caller drops, so they never go
// out alone (a fragment the server would read as commands). Bounded by the caller's buffer:
// past it, nothing is kept until a reply or a reset, and overflows() counts it. A drop needs
// no call.
class DwReplay {
public:
    static constexpr uint32_t kMaxAgeMs = 120000;
    static constexpr uint32_t kMaxTries = 3;
    static constexpr uint8_t kOpReadEx = 0xD2, kOpReReadEx = 0xF2, kOpWrite = 0x57, kOpReWrite = 0x77;
    static constexpr size_t kReadExLen = 5, kWriteLen = 263;

    // The length of the whole request op starts, 0: not one that is sent again.
    static size_t requestLen(uint8_t op)
    {
        switch (op) {
        case kOpReadEx:
        case kOpReReadEx: return kReadExLen;
        case kOpWrite:
        case kOpReWrite: return kWriteLen;
        default: return 0;
        }
    }

    // The buffer, cap bytes; none (or 0) keeps nothing.
    void attach(uint8_t* buf, size_t cap)
    {
        buf_ = buf;
        cap_ = buf ? cap : 0;
        clear();
    }
    // n bytes the socket took. True when this send passed the bound (an overflow).
    bool sent(const uint8_t* p, size_t n, uint32_t nowMs)
    {
        if (hold_ || !buf_ || !n) return false;
        if (n > cap_ - len_) {
            len_ = 0;
            hold_ = true;
            overflows_++;
            return true;
        }
        memcpy(buf_ + len_, p, n);
        len_ += n;
        at_ = nowMs;
        return false;
    }
    void received() { clear(); }
    void reset() { clear(); }
    // On a new connection, before anything else: how many bytes of data() to send first (0:
    // none). allowed: false with the timeout ROM.
    size_t start(uint32_t nowMs, bool allowed, size_t queued)
    {
        skippedRest_ = 0;
        if (!len_) return 0;
        const size_t need = requestLen(buf_[0]);
        const bool whole = need && len_ + queued == need;
        if (allowed && whole && tries_ < kMaxTries && nowMs - at_ <= kMaxAgeMs) return len_;
        // Less than the rest queued: not a request cut short (the CoCo writes a request in
        // a few ms, the first retry comes 1 s after the drop), so what is queued is kept.
        if (need && len_ < need && queued >= need - len_) skippedRest_ = need - len_;
        len_ = 0;
        hold_ = true;
        skipped_++;
        return 0;
    }
    // start()'s bytes went out on the new connection. They stay in the copy.
    void replayed(uint32_t nowMs)
    {
        replays_++;
        tries_++;
        at_ = nowMs;
    }
    // After start(): the bytes at the queue's front that belong to the copy it skipped.
    size_t skippedRest() const { return skippedRest_; }
    size_t pending() const { return len_; }
    const uint8_t* data() const { return buf_; }
    uint32_t replays() const { return replays_; }
    uint32_t overflows() const { return overflows_; }
    uint32_t skipped() const { return skipped_; }

private:
    void clear()
    {
        len_ = 0;
        hold_ = false;
        tries_ = 0;
    }

    uint8_t* buf_ = nullptr;
    size_t cap_ = 0, len_ = 0, skippedRest_ = 0;
    bool hold_ = false;         // keep nothing until a reply or a reset
    uint32_t at_ = 0, tries_ = 0;
    uint32_t replays_ = 0, overflows_ = 0, skipped_ = 0;
};

// What dw_client.cpp took from the tx ring and has not yet all sent. It outlives a
// connection: after a drop its rest goes on the next one, after DwReplay's copy, which holds
// its sent part. pop(buf, max) takes up to max bytes from the ring and gives the count.
class DwChunk {
public:
    void attach(uint8_t* buf, size_t cap)
    {
        buf_ = buf;
        cap_ = buf ? cap : 0;
        len_ = off_ = 0;
    }
    bool done() const { return off_ == len_; }
    const uint8_t* rest() const { return buf_ + off_; }
    size_t restLen() const { return len_ - off_; }
    void sent(size_t n) { off_ += n; }
    void drop() { len_ = off_ = 0; }
    // A skipped copy's rest (DwReplay::skippedRest), off the front of the rest.
    void discard(size_t n) { off_ += n < restLen() ? n : restLen(); }
    // A done chunk takes what the ring has; then (either way) the rest's length.
    template <class Pop>
    size_t refill(Pop&& pop)
    {
        if (done()) {
            len_ = pop(buf_, cap_);
            off_ = 0;
        }
        return restLen();
    }
    // Before a replay: the rest moved to the front and the room after it filled from the ring,
    // so restLen() is what is queued behind the copy (up to cap).
    template <class Pop>
    void topUp(Pop&& pop)
    {
        const size_t n = restLen();
        if (off_) memmove(buf_, buf_ + off_, n);
        len_ = n;
        off_ = 0;
        len_ += pop(buf_ + len_, cap_ - len_);
    }

private:
    uint8_t* buf_ = nullptr;
    size_t cap_ = 0, len_ = 0, off_ = 0;
};

// The state's name, as /api/becker's "link" gives it.
inline const char* dwStateName(DwState s)
{
    switch (s) {
    case DwState::Off: return "Off";
    case DwState::NoHost: return "NoHost";
    case DwState::BadConfig: return "BadConfig";
    case DwState::WaitWifi: return "WaitWifi";
    case DwState::Connecting: return "Connecting";
    case DwState::Connected: return "Connected";
    case DwState::Failed: return "Failed";
    }
    return "?";
}
