// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/log.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The log lines: console, ring, muting (log.h).
// ============================================================================
#include <Arduino.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/semphr.h"
#include "platform/log.h"

namespace {

static_assert((kLogRingSize & (kLogRingSize - 1)) == 0, "power of two");

SemaphoreHandle_t s_lock;
std::atomic<bool> s_muted{false};
// Both in PSRAM: the internal heap is the scarce one. s_line is the format buffer (under the lock).
char* s_ring;
char* s_line;
uint32_t s_head;                    // bytes ever put in the ring, free-running

struct Lock {
    Lock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { if (s_lock) xSemaphoreGive(s_lock); }
};

// Under the lock.
void ringPut(const char* p, size_t n)
{
    if (!s_ring) return;
    for (size_t i = 0; i < n; i++) s_ring[(s_head + i) & (kLogRingSize - 1)] = p[i];
    s_head += uint32_t(n);
}

// Under the lock: to the console unless muted, and to the ring.
void out(const char* p, size_t n)
{
    if (!s_muted.load(std::memory_order_relaxed)) Serial.write(reinterpret_cast<const uint8_t*>(p), n);
    ringPut(p, n);
}

} // namespace

void logInit()
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_ring) s_ring = static_cast<char*>(heap_caps_malloc(kLogRingSize + kLogLineMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_ring) s_line = s_ring + kLogRingSize;
}

void logPrintf(const char* fmt, ...)
{
    Lock l;
    // No PSRAM (the boot halts on that, and says so through here): the heap for this line.
    char* const buf = s_line ? s_line : static_cast<char*>(malloc(kLogLineMax));
    if (!buf) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, kLogLineMax, fmt, ap);
    va_end(ap);
    if (n > 0) out(buf, size_t(n) < kLogLineMax ? size_t(n) : kLogLineMax - 1);
    if (buf != s_line) free(buf);
}

void logConsolePrintf(const char* fmt, ...)
{
    if (s_muted.load(std::memory_order_relaxed)) return;
    Lock l;
    char* const buf = s_line ? s_line : static_cast<char*>(malloc(kLogLineMax));
    if (!buf) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, kLogLineMax, fmt, ap);
    va_end(ap);
    if (n > 0 && !s_muted.load(std::memory_order_relaxed))
        Serial.write(reinterpret_cast<const uint8_t*>(buf), size_t(n) < kLogLineMax ? size_t(n) : kLogLineMax - 1);
    if (buf != s_line) free(buf);
}

void logPrint(const char* s)
{
    Lock l;
    out(s, strlen(s));
}

void logPrintln(const char* s)
{
    Lock l;
    out(s, strlen(s));
    out("\r\n", 2);
}

void logWrite(const uint8_t* p, size_t n)
{
    Lock l;
    out(reinterpret_cast<const char*>(p), n);
}

void logFlush()
{
    if (!s_muted.load(std::memory_order_relaxed)) Serial.flush();
}

void logSetMuted(bool on)
{
    Lock l;
    if (on == s_muted.load(std::memory_order_relaxed)) return;
    if (on) Serial.flush();     // what was said before goes out whole, ahead of the CoCo's bytes
    s_muted.store(on, std::memory_order_relaxed);
    esp_log_level_set("*", on ? ESP_LOG_NONE : esp_log_level_t(CONFIG_LOG_DEFAULT_LEVEL));
}

bool logMuted() { return s_muted.load(std::memory_order_relaxed); }

size_t logRingRead(char* outBuf, size_t max)
{
    Lock l;
    if (!s_ring || !max) return 0;
    const uint32_t have = s_head < kLogRingSize ? s_head : uint32_t(kLogRingSize);
    uint32_t from = s_head - have;
    uint32_t n = have;
    // Wrapped: the oldest line is cut, so start at the next whole one.
    if (s_head > kLogRingSize) {
        while (n && s_ring[from & (kLogRingSize - 1)] != '\n') from++, n--;
        if (n) from++, n--;
    }
    if (n > max) {
        from += n - uint32_t(max);
        n = uint32_t(max);
    }
    for (uint32_t i = 0; i < n; i++) outBuf[i] = s_ring[(from + i) & (kLogRingSize - 1)];
    return n;
}
