// license:BSD-3-Clause
// copyright-holders:reyco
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
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "platform/net_config.h"

enum class DwState : uint8_t { Off, NoHost, BadConfig, WaitWifi, Connecting, Connected, Failed };

class DwLink {
public:
    static constexpr uint32_t kFirstRetryMs = 1000, kMaxRetryMs = 30000;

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
    // A CoCo reset dropped the connection on purpose: straight back to Connecting, no backoff.
    void resetDrop() { set(DwState::Connecting); }
    // A failure (err 0: no address for the name): the next try in delayMs.
    void failed(int err, uint32_t nowMs)
    {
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
    uint32_t changes() const { return changes_; }   // up on every change, for the log

    // The WiFi panel's DriveWire line: Off, No host, Bad network.cfg, Waiting for WiFi,
    // Connecting host:port, Connected host:port, Failed (errno), Failed (DNS).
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
            if (err_) snprintf(out, n, "Failed (%d)", err_);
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
    uint32_t retryAt_ = 0, delayMs_ = kFirstRetryMs, lastDelayMs_ = 0, connects_ = 0, changes_ = 0;
};
