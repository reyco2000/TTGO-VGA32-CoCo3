// license:BSD-3-Clause
// copyright-holders:reyco
// The WiFi station's state, as wifi_sta.cpp drives it from the ESP-IDF events and the
// sysTask poll, and as the menu shows it. Nothing of the board here: the native tests run
// it, with the time given as a millisecond count (wraps are fine).
//
//   Off          Network Off this boot: no WiFi at all
//   NoConfig     Network On, but no SSID in network.cfg (or a bad one: invalid())
//   Connecting   esp_wifi_connect asked, no IP yet
//   Connected    an IP from DHCP
//   Failed       disconnected with a reason code, and a retry due at a time: 1 s after
//                the first failure, then 2, 4, 8, 16 and 30 s from then on. An IP sets
//                the delay back to 1 s. Reason 0 with no retry: WiFi could not start
//                ("Not started"); reason 0 with a retry: esp_wifi_connect itself failed
//                ("Failed (retry)").
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>

enum class WifiState : uint8_t { Off, NoConfig, Connecting, Connected, Failed };

class WifiLink {
public:
    static constexpr uint32_t kFirstRetryMs = 1000, kMaxRetryMs = 30000, kHeapReportMs = 10000;

    void off() { set(WifiState::Off); }
    void noConfig(bool invalid)
    {
        invalid_ = invalid;
        set(WifiState::NoConfig);
    }
    // The driver could not be brought up: Failed for good, no retries.
    void startFailed()
    {
        reason_ = 0;
        retry_ = false;
        set(WifiState::Failed);
    }
    // esp_wifi_connect was called (the first time, or a retry).
    void connecting() { set(WifiState::Connecting); }
    void gotIp(const uint8_t ip[4], uint32_t nowMs)
    {
        if (state_ == WifiState::Off || state_ == WifiState::NoConfig) return;
        for (int i = 0; i < 4; i++) ip_[i] = ip[i];
        delayMs_ = kFirstRetryMs;
        retry_ = false;
        if (!everConnected_) {
            everConnected_ = true;
            connectedAt_ = nowMs;
        }
        set(WifiState::Connected);
    }
    // WIFI_EVENT_STA_DISCONNECTED. A second one while a retry waits only updates the reason.
    void disconnected(uint8_t reason, uint32_t nowMs)
    {
        if (state_ != WifiState::Connecting && state_ != WifiState::Connected && !(state_ == WifiState::Failed && retry_))
            return;
        reason_ = reason;
        if (state_ == WifiState::Failed) {
            changes_++;
            return;
        }
        retry_ = true;
        retryAt_ = nowMs + delayMs_;
        lastDelayMs_ = delayMs_;
        delayMs_ = delayMs_ * 2 > kMaxRetryMs ? kMaxRetryMs : delayMs_ * 2;
        set(WifiState::Failed);
    }
    // From the poll: true once the retry is due. The caller then calls esp_wifi_connect
    // and connecting().
    bool retryDue(uint32_t nowMs)
    {
        if (state_ != WifiState::Failed || !retry_ || int32_t(nowMs - retryAt_) < 0) return false;
        retry_ = false;
        return true;
    }
    // Once a boot, kHeapReportMs after the first IP.
    bool heapReportDue(uint32_t nowMs)
    {
        if (!everConnected_ || reported_ || int32_t(nowMs - connectedAt_) < int32_t(kHeapReportMs)) return false;
        reported_ = true;
        return true;
    }

    WifiState state() const { return state_; }
    uint8_t reason() const { return reason_; }
    bool invalid() const { return invalid_; }
    bool retrying() const { return retry_; }
    uint32_t lastRetryDelayMs() const { return lastDelayMs_; }
    // Goes up on every change, for whoever logs them.
    uint32_t changes() const { return changes_; }

    // "a.b.c.d" while Connected; false and "" otherwise.
    bool ip(char* out, size_t n) const
    {
        if (n) out[0] = 0;
        if (state_ != WifiState::Connected) return false;
        snprintf(out, n, "%u.%u.%u.%u", ip_[0], ip_[1], ip_[2], ip_[3]);
        return true;
    }
    // The menu's line: Off, No SSID, Bad network.cfg, Connecting, the IP, Failed (201),
    // Failed (retry), Not started.
    void text(char* out, size_t n) const
    {
        switch (state_) {
        case WifiState::Off:        snprintf(out, n, "Off"); break;
        case WifiState::NoConfig:   snprintf(out, n, invalid_ ? "Bad network.cfg" : "No SSID"); break;
        case WifiState::Connecting: snprintf(out, n, "Connecting"); break;
        case WifiState::Connected:  ip(out, n); break;
        default:
            if (reason_) snprintf(out, n, "Failed (%u)", reason_);
            else snprintf(out, n, retry_ ? "Failed (retry)" : "Not started");
            break;
        }
    }

private:
    void set(WifiState s)
    {
        state_ = s;
        changes_++;
    }

    WifiState state_ = WifiState::Off;
    bool invalid_ = false, retry_ = false, everConnected_ = false, reported_ = false;
    uint8_t reason_ = 0;
    uint8_t ip_[4] = {};
    uint32_t retryAt_ = 0, delayMs_ = kFirstRetryMs, lastDelayMs_ = 0, connectedAt_ = 0, changes_ = 0;
};
