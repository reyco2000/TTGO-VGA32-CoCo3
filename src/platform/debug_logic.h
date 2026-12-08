// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/debug_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The part of the debug HTTP API (Task 45) that knows nothing of the board: parsing, the JSON
//  writer, a request's arguments, the register read and write, the network.cfg dump, the request
//  slot between the cores, the pause holders and the HID key table. The server (ESP-IDF,
//  debug_server.cpp) is built on this; the native tests run it.
// ============================================================================
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "emu/cpu6809.h"
#include "emu/trace_ring.h"
#include "emu/video_state.h"
#include "platform/net_config.h"

// "123" or "0x7B" (any case of x), the whole string, no sign, no overflow.
inline bool dbgParseU32(const char* s, uint32_t* out)
{
    if (!s || !*s) return false;
    unsigned base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
        if (!*s) return false;
    }
    uint64_t v = 0;
    for (; *s; s++) {
        unsigned d;
        if (*s >= '0' && *s <= '9') d = unsigned(*s - '0');
        else if (base == 16 && *s >= 'a' && *s <= 'f') d = unsigned(*s - 'a') + 10;
        else if (base == 16 && *s >= 'A' && *s <= 'F') d = unsigned(*s - 'A') + 10;
        else return false;
        v = v * base + d;
        if (v > 0xFFFFFFFFull) return false;
    }
    *out = uint32_t(v);
    return true;
}

namespace dbg_detail {
inline int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
} // namespace dbg_detail

// Hex text to bytes: the count, or -1 for an odd length, a bad character, or more than cap bytes.
inline int dbgHexDecode(const char* s, uint8_t* out, size_t cap)
{
    if (!s) return -1;
    const size_t n = strlen(s);
    if (n & 1 || n / 2 > cap || n / 2 > 0x7FFFFFFF) return -1;
    for (size_t i = 0; i < n; i += 2) {
        const int h = dbg_detail::hexVal(s[i]), l = dbg_detail::hexVal(s[i + 1]);
        if (h < 0 || l < 0) return -1;
        out[i / 2] = uint8_t(h << 4 | l);
    }
    return int(n / 2);
}

// Lowercase hex and a NUL. Returns the characters written (no more than cap - 1, whole bytes).
inline size_t dbgHexEncode(const uint8_t* in, size_t n, char* out, size_t cap)
{
    if (cap == 0) return 0;
    static const char d[] = "0123456789abcdef";
    size_t w = 0;
    for (size_t i = 0; i < n && w + 2 < cap; i++) {
        out[w++] = d[in[i] >> 4];
        out[w++] = d[in[i] & 15];
    }
    out[w] = 0;
    return w;
}

// %XX and '+' (a space) decoded, NUL-terminated. Returns the length, or SIZE_MAX for a bad %
// or when out (cap with the NUL) is too small.
inline size_t dbgUrlDecode(const char* in, size_t n, char* out, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c == '%') {
            if (i + 2 >= n) return SIZE_MAX;
            const int h = dbg_detail::hexVal(in[i + 1]), l = dbg_detail::hexVal(in[i + 2]);
            if (h < 0 || l < 0 || (h | l) == 0) return SIZE_MAX;   // %00 would cut the string
            c = char(h << 4 | l);
            i += 2;
        } else if (c == '+') {
            c = ' ';
        }
        if (w + 1 >= cap) return SIZE_MAX;
        out[w++] = c;
    }
    if (w >= cap) return SIZE_MAX;
    out[w] = 0;
    return w;
}

// "a=1&b=2": the decoded value of key. False if the key is absent, or its value is bad or
// does not fit in out. A key with no = has an empty value.
inline bool dbgFormValue(const char* form, const char* key, char* out, size_t cap)
{
    if (!form || !key || !*key) return false;
    const size_t kl = strlen(key);
    while (*form) {
        const char* end = strchr(form, '&');
        const size_t len = end ? size_t(end - form) : strlen(form);
        if (len >= kl && memcmp(form, key, kl) == 0 && (len == kl || form[kl] == '=')) {
            const char* v = form + (len == kl ? len : kl + 1);
            return dbgUrlDecode(v, size_t(form + len - v), out, cap) != SIZE_MAX;
        }
        form += len + (end ? 1 : 0);
    }
    return false;
}

// key is in form, with a value or none ("hard" in "x=1&hard").
inline bool dbgFormHas(const char* form, const char* key)
{
    if (!form || !key || !*key) return false;
    const size_t kl = strlen(key);
    while (*form) {
        const char* end = strchr(form, '&');
        const size_t len = end ? size_t(end - form) : strlen(form);
        if (len >= kl && memcmp(form, key, kl) == 0 && (len == kl || form[kl] == '=')) return true;
        form += len + (end ? 1 : 0);
    }
    return false;
}

// A request's arguments: the form body first, then the query string, as TTGO's WebServer
// arg() sees them both. Either may be null.
enum class DbgArg : uint8_t { Absent, Ok, Bad };
struct DbgArgs {
    const char* body;
    const char* query;

    // Bad: there, but not URL-decodable into out (cap with the NUL).
    DbgArg get(const char* key, char* out, size_t cap) const
    {
        const char* f = dbgFormHas(body, key) ? body : dbgFormHas(query, key) ? query : nullptr;
        if (!f) return DbgArg::Absent;
        return dbgFormValue(f, key, out, cap) ? DbgArg::Ok : DbgArg::Bad;
    }
    bool has(const char* key) const { return dbgFormHas(body, key) || dbgFormHas(query, key); }
    // A number (dbgParseU32); *out is left alone when Absent or Bad.
    DbgArg u32(const char* key, uint32_t* out) const
    {
        char t[16];
        const DbgArg a = get(key, t, sizeof t);
        if (a != DbgArg::Ok) return a;
        return dbgParseU32(t, out) ? DbgArg::Ok : DbgArg::Bad;
    }
    // "1" or "true", as TTGO's resume= and hard=.
    bool flag(const char* key) const
    {
        char t[8];
        return get(key, t, sizeof t) == DbgArg::Ok && (strcmp(t, "1") == 0 || strcmp(t, "true") == 0);
    }
};

// One memory transfer on the API: at most this many bytes.
constexpr uint32_t kDbgMaxXfer = 4096;

// 1 <= len <= kDbgMaxXfer and addr + len <= limit, computed so that it cannot wrap.
inline bool dbgMemRange(uint32_t addr, uint32_t len, uint32_t limit)
{
    return len >= 1 && len <= kDbgMaxXfer && uint64_t(addr) + len <= limit;
}

// JSON into a fixed buffer, never allocating. Once a write does not fit, ok() is false and
// nothing more is written; the text is always NUL-terminated.
class DbgJson {
public:
    DbgJson(char* buf, size_t cap) : buf_(buf), cap_(cap)
    {
        if (cap_) buf_[0] = 0;
        else ok_ = false;
    }

    DbgJson& key(const char* k)
    {
        comma();
        str(k);
        ch(':');
        need_ = false;
        return *this;
    }
    DbgJson& u(uint32_t v) { return num("%u", v); }
    DbgJson& i(int32_t v) { return num("%d", v); }
    DbgJson& u64(uint64_t v) { return num("%llu", (unsigned long long)v); }
    DbgJson& b(bool v) { return value(v ? "true" : "false"); }
    DbgJson& s(const char* v)
    {
        comma();
        str(v);
        need_ = true;
        return *this;
    }
    DbgJson& raw(const char* v) { return value(v); }
    DbgJson& open(char c)
    {
        comma();
        ch(c);
        need_ = false;
        return *this;
    }
    DbgJson& close(char c)
    {
        ch(c);
        need_ = true;
        return *this;
    }

    bool ok() const { return ok_; }
    const char* c_str() const { return buf_; }
    size_t size() const { return len_; }

private:
    void ch(char c)
    {
        if (!ok_) return;
        if (len_ + 1 >= cap_) {
            ok_ = false;
            return;
        }
        buf_[len_++] = c;
        buf_[len_] = 0;
    }
    void text(const char* t)
    {
        while (*t && ok_) ch(*t++);
    }
    void comma()
    {
        if (need_) ch(',');
    }
    DbgJson& value(const char* t)
    {
        comma();
        text(t);
        need_ = true;
        return *this;
    }
    template <class V> DbgJson& num(const char* fmt, V v)
    {
        char t[24];
        snprintf(t, sizeof t, fmt, v);
        return value(t);
    }
    void str(const char* v)
    {
        ch('"');
        for (; *v && ok_; v++) {
            const unsigned char c = (unsigned char)*v;
            if (c == '"' || c == '\\') {
                ch('\\');
                ch(char(c));
            } else if (c == '\n') {
                text("\\n");
            } else if (c == '\r') {
                text("\\r");
            } else if (c == '\t') {
                text("\\t");
            } else if (c < 0x20 || c >= 0x80) {
                // not known to be UTF-8 (a file name): Latin-1 as the code point
                char t[8];
                snprintf(t, sizeof t, "\\u%04x", c);
                text(t);
            } else {
                ch(char(c));
            }
        }
        ch('"');
    }

    char* buf_;
    size_t cap_;
    size_t len_ = 0;
    bool ok_ = true;
    bool need_ = false;     // a value or a closed container was written: a comma comes first
};

// One request at a time from core 0 (the HTTP task) to core 1 (the emulator), run between
// frames. Empty -> Pending (submit) -> Taken (service) -> Done -> Empty (release). cancel()
// on a timeout withdraws a Pending request; once Taken, fn runs and core 0 must wait for done().
class DbgSlot {
public:
    using Fn = void (*)(void* ctx);

    bool submit(Fn fn, void* ctx)
    {
        // Filling is private: the winner owns fn_ and ctx_ until it publishes Pending.
        uint8_t e = Empty;
        if (!st_.compare_exchange_strong(e, Filling, std::memory_order_acq_rel)) return false;
        fn_ = fn;
        ctx_ = ctx;
        st_.store(Pending, std::memory_order_release);
        return true;
    }
    bool service()
    {
        // A plain load first: emuTask calls this every frame, the server on or not (Task 54,
        // the F3 menu's Debug screen uses the slot too), and most frames there is nothing.
        if (st_.load(std::memory_order_relaxed) != Pending) return false;
        uint8_t e = Pending;
        if (!st_.compare_exchange_strong(e, Taken, std::memory_order_acq_rel)) return false;
        fn_(ctx_);
        st_.store(Done, std::memory_order_release);
        return true;
    }
    bool done() const { return st_.load(std::memory_order_acquire) == Done; }
    void release()
    {
        uint8_t e = Done;
        st_.compare_exchange_strong(e, Empty, std::memory_order_acq_rel);
    }
    bool cancel()
    {
        uint8_t e = Pending;
        return st_.compare_exchange_strong(e, Empty, std::memory_order_acq_rel);
    }

private:
    enum : uint8_t { Empty, Pending, Taken, Done, Filling };
    std::atomic<uint8_t> st_{Empty};
    Fn fn_ = nullptr;
    void* ctx_ = nullptr;
};

// Who wants the emulator paused: the F3 menu, the API, or both. Paused while any holds.
enum class PauseOwner : uint8_t { Menu = 1, Api = 2 };
struct PauseHolders {
    uint8_t mask = 0;
    void hold(PauseOwner o, bool on)
    {
        if (on) mask = uint8_t(mask | uint8_t(o));
        else mask = uint8_t(mask & ~uint8_t(o));
    }
    bool request() const { return mask != 0; }
    bool held(PauseOwner o) const { return (mask & uint8_t(o)) != 0; }
};

// --- Registers (/api/registers) -----------------------------------------------------------
// TTGO's keys. A write is a mask of the keys given, applied on core 1 in this order: d, then
// a and b over it; w, then e and f over it.
enum : uint16_t {
    kDbgRegD = 1u << 0, kDbgRegA = 1u << 1, kDbgRegB = 1u << 2, kDbgRegX = 1u << 3, kDbgRegY = 1u << 4,
    kDbgRegU = 1u << 5, kDbgRegS = 1u << 6, kDbgRegPc = 1u << 7, kDbgRegDp = 1u << 8, kDbgRegCc = 1u << 9,
    kDbgRegW = 1u << 10, kDbgRegE = 1u << 11, kDbgRegF = 1u << 12, kDbgRegV = 1u << 13, kDbgRegMd = 1u << 14,
    kDbgReg6309 = kDbgRegW | kDbgRegE | kDbgRegF | kDbgRegV | kDbgRegMd,
};
constexpr int kDbgRegCount = 15;

struct DbgRegWrite {
    uint16_t mask = 0;
    uint16_t val[kDbgRegCount] = {};     // by bit number
    bool has6309() const { return (mask & kDbgReg6309) != 0; }
};

namespace dbg_detail {
struct RegKey { const char* key; uint16_t max; };
// By bit number, as the enum above.
constexpr RegKey kRegKeys[kDbgRegCount] = {
    {"d", 0xFFFF}, {"a", 0xFF}, {"b", 0xFF}, {"x", 0xFFFF}, {"y", 0xFFFF}, {"u", 0xFFFF}, {"s", 0xFFFF},
    {"pc", 0xFFFF}, {"dp", 0xFF}, {"cc", 0xFF}, {"w", 0xFFFF}, {"e", 0xFF}, {"f", 0xFF}, {"v", 0xFFFF},
    {"md", 0xFF},
};
} // namespace dbg_detail

// The keys present in args. False, with *badKey, for a value that is not a number or does not
// fit its register (8 or 16 bits): TTGO truncates, this refuses. No key at all is mask 0.
inline bool dbgRegParse(const DbgArgs& args, DbgRegWrite* out, const char** badKey)
{
    *out = DbgRegWrite{};
    for (int i = 0; i < kDbgRegCount; i++) {
        uint32_t v = 0;
        const DbgArg a = args.u32(dbg_detail::kRegKeys[i].key, &v);
        if (a == DbgArg::Absent) continue;
        if (a == DbgArg::Bad || v > dbg_detail::kRegKeys[i].max) {
            *badKey = dbg_detail::kRegKeys[i].key;
            return false;
        }
        out->mask = uint16_t(out->mask | (1u << i));
        out->val[i] = uint16_t(v);
    }
    return true;
}

// Core 1, between instructions. After an md write the caller re-syncs the CPU's mode.
inline void dbgRegApply(const DbgRegWrite& w, emu::Regs6809& r)
{
    auto has = [&](uint16_t bit) { return (w.mask & bit) != 0; };
    auto val = [&](uint16_t bit) {
        int i = 0;
        while (!(bit & (1u << i))) i++;
        return w.val[i];
    };
    if (has(kDbgRegD)) r.d = val(kDbgRegD);
    if (has(kDbgRegA)) r.a = uint8_t(val(kDbgRegA));
    if (has(kDbgRegB)) r.b = uint8_t(val(kDbgRegB));
    if (has(kDbgRegX)) r.x = val(kDbgRegX);
    if (has(kDbgRegY)) r.y = val(kDbgRegY);
    if (has(kDbgRegU)) r.u = val(kDbgRegU);
    if (has(kDbgRegS)) r.s = val(kDbgRegS);
    if (has(kDbgRegPc)) r.pc = val(kDbgRegPc);
    if (has(kDbgRegDp)) r.dp = uint8_t(val(kDbgRegDp));
    if (has(kDbgRegCc)) r.cc = uint8_t(val(kDbgRegCc));
    if (has(kDbgRegW)) r.w = val(kDbgRegW);
    if (has(kDbgRegE)) r.e = uint8_t(val(kDbgRegE));
    if (has(kDbgRegF)) r.f = uint8_t(val(kDbgRegF));
    if (has(kDbgRegV)) r.v = val(kDbgRegV);
    if (has(kDbgRegMd)) r.md = uint8_t(val(kDbgRegMd));
}

// TTGO's register object: numbers in decimal, CC's flags E..C as 0/1, then cpu, the 6309's
// e f w v md and native (md bit 0) only on the HD6309, then cycles.
inline void dbgRegsJson(const emu::Regs6809& r, bool hd6309, uint64_t cycles, DbgJson& j)
{
    j.open('{').key("a").u(r.a).key("b").u(r.b).key("d").u(r.d).key("x").u(r.x).key("y").u(r.y);
    j.key("u").u(r.u).key("s").u(r.s).key("pc").u(r.pc).key("dp").u(r.dp).key("cc").u(r.cc);
    static const char* const kFlags[8] = {"E", "F", "H", "I", "N", "Z", "V", "C"};
    j.key("flags").open('{');
    for (int i = 0; i < 8; i++) j.key(kFlags[i]).u((r.cc >> (7 - i)) & 1u);
    j.close('}');
    j.key("cpu").s(hd6309 ? "6309" : "6809");
    if (hd6309) {
        j.key("e").u(r.e).key("f").u(r.f).key("w").u(r.w).key("v").u(r.v).key("md").u(r.md);
        j.key("native").u(r.md & 1u);
    }
    j.key("cycles").u64(cycles).close('}');
}

// --- network.cfg (/api/nvram) --------------------------------------------------------------
// Every "key=value" line of the file as a JSON string pair, the key in lower case, the last
// line of a key only (as the file is read), blanks around both trimmed. password is never
// sent: "set" or "". Lines with no =, an empty key or one starting with # are skipped.
inline void dbgCfgJson(const char* text, DbgJson& j)
{
    j.open('{');
    auto blank = [](char c) { return c == ' ' || c == '\t'; };
    // The key of the line at t (length len): its start and length, or false.
    auto keyOf = [&](const char* t, size_t len, const char** k, size_t* kl, const char** v, size_t* vl) {
        const char* eq = static_cast<const char*>(memchr(t, '=', len));
        if (!eq) return false;
        const char* ks = t;
        const char* ke = eq;
        while (ks < ke && blank(*ks)) ks++;
        while (ke > ks && blank(ke[-1])) ke--;
        if (ks == ke || *ks == '#') return false;
        const char* vs = eq + 1;
        const char* ve = t + len;
        while (vs < ve && blank(*vs)) vs++;
        while (ve > vs && blank(ve[-1])) ve--;
        *k = ks;
        *kl = size_t(ke - ks);
        *v = vs;
        *vl = size_t(ve - vs);
        return true;
    };
    auto sameKey = [](const char* a, const char* b, size_t n) {
        for (size_t i = 0; i < n; i++) {
            const char x = a[i] >= 'A' && a[i] <= 'Z' ? char(a[i] + 32) : a[i];
            const char y = b[i] >= 'A' && b[i] <= 'Z' ? char(b[i] + 32) : b[i];
            if (x != y) return false;
        }
        return true;
    };
    for (const char* t = text; t && *t;) {
        const char* next;
        const size_t len = netcfg_detail::lineAt(t, &next);
        const char *k, *v;
        size_t kl, vl;
        if (keyOf(t, len, &k, &kl, &v, &vl)) {
            bool later = false;
            for (const char* u = next; *u && !later;) {
                const char* n2;
                const size_t l2 = netcfg_detail::lineAt(u, &n2);
                const char *k2, *v2;
                size_t kl2, vl2;
                later = keyOf(u, l2, &k2, &kl2, &v2, &vl2) && kl2 == kl && sameKey(k, k2, kl);
                u = n2;
            }
            if (!later) {
                char key[24], val[72];
                if (kl < sizeof key) {
                    for (size_t i = 0; i < kl; i++) key[i] = k[i] >= 'A' && k[i] <= 'Z' ? char(k[i] + 32) : k[i];
                    key[kl] = 0;
                    if (strcmp(key, "password") == 0) {
                        j.key(key).s(vl ? "set" : "");
                    } else {
                        // a value past val is cut: network.cfg's are at most 63 bytes
                        const size_t n = vl < sizeof val ? vl : sizeof val - 1;
                        memcpy(val, v, n);
                        val[n] = 0;
                        j.key(key).s(val);
                    }
                }
            }
        }
        t = next;
    }
    j.close('}');
}

// --- The screenshot's send -------------------------------------------------------------
// One stream's bounds: each send's result (onSend) and, between pieces, the stream as a
// whole (live: the time it may take, and the server still up). A timeout is retried at most
// maxTimeouts times in a row, progress starting the count again; any other error, or 0 (the
// peer gone), fails it. Once failed it stays failed, so a stalled client or a WiFi drop can
// hold the server's one task, and the pause, only so long.
class DbgSendGuard {
public:
    enum class Act : uint8_t { Sent, Retry, Fail };

    DbgSendGuard(uint32_t startMs, uint32_t limitMs, int maxTimeouts)
        : start_(startMs), limit_(limitMs), maxTimeouts_(maxTimeouts)
    {
    }

    // r: what the send returned, bytes when > 0; timeout: it was the socket's send timeout.
    Act onSend(int r, bool timeout)
    {
        if (failed_) return Act::Fail;
        if (r > 0) {
            timeouts_ = 0;
            return Act::Sent;
        }
        if (timeout && timeouts_ < maxTimeouts_) {
            timeouts_++;
            return Act::Retry;
        }
        failed_ = true;
        return Act::Fail;
    }

    // Wrap-safe in millis().
    bool live(uint32_t nowMs, bool serverUp)
    {
        if (!serverUp || nowMs - start_ >= limit_) failed_ = true;
        return !failed_;
    }

    bool failed() const { return failed_; }

private:
    uint32_t start_, limit_;
    int maxTimeouts_;
    int timeouts_ = 0;
    bool failed_ = false;
};

// --- /api/becker (Task 45e) -------------------------------------------------------------
// One port event as [stamp,"s"|"r"|"e"|"w",byte] (Status, Read, ReadEmpty, Write; the byte
// in decimal) and one socket event as [us,"recv"|"send"|"conn"|"close",len,"hex"] (the hex
// of the first min(len, 8) bytes, "" for conn and close). The length, or -1 if cap is short.
constexpr size_t kDbgBeckerEventMax = 24;      // [4294967295,"e",255] and its NUL, with room
constexpr size_t kDbgNetEventMax = 56;         // [4294967295,"close",65535,"<16 hex>"] and its NUL

inline int dbgBeckerEventJson(char* out, size_t cap, const emu::BeckerEvent& e)
{
    char k = '?';
    switch (e.kind) {
    case emu::BeckerEv::Status: k = 's'; break;
    case emu::BeckerEv::Read: k = 'r'; break;
    case emu::BeckerEv::ReadEmpty: k = 'e'; break;
    case emu::BeckerEv::Write: k = 'w'; break;
    }
    const int n = snprintf(out, cap, "[%u,\"%c\",%u]", unsigned(e.stamp), k, unsigned(e.byte));
    return n < 0 || size_t(n) >= cap ? -1 : n;
}

inline const char* dbgNetKind(emu::DwNetEv k)
{
    switch (k) {
    case emu::DwNetEv::Recv: return "recv";
    case emu::DwNetEv::Send: return "send";
    case emu::DwNetEv::Connect: return "conn";
    case emu::DwNetEv::Close: return "close";
    case emu::DwNetEv::Replay: return "replay";
    }
    return "?";
}

inline int dbgNetEventJson(char* out, size_t cap, const emu::DwNetEvent& e)
{
    char hex[2 * sizeof e.data + 1];
    size_t m = 0;
    if (e.kind == emu::DwNetEv::Recv || e.kind == emu::DwNetEv::Send || e.kind == emu::DwNetEv::Replay) m = e.len < sizeof e.data ? e.len : sizeof e.data;
    static const char kHex[] = "0123456789abcdef";
    for (size_t i = 0; i < m; i++) {
        hex[2 * i] = kHex[e.data[i] >> 4];
        hex[2 * i + 1] = kHex[e.data[i] & 15];
    }
    hex[2 * m] = 0;
    const int n = snprintf(out, cap, "[%u,\"%s\",%u,\"%s\"]", unsigned(e.us), dbgNetKind(e.kind), unsigned(e.len), hex);
    return n < 0 || size_t(n) >= cap ? -1 : n;
}

// HTTP/1.1 chunked framing in place: buf holds kDbgChunkHead free bytes, then len bytes of
// data, then 2 free bytes. Writes "<len hex>\r\n" just before the data and "\r\n" after it;
// returns where the chunk starts, its whole size in *out. len > 0 (0 is the last chunk).
constexpr size_t kDbgChunkHead = 10;           // 8 hex digits and CRLF, at most

inline const char* dbgChunkFrame(char* buf, size_t len, size_t* out)
{
    char h[kDbgChunkHead + 1];
    const int hl = snprintf(h, sizeof h, "%x\r\n", unsigned(len));
    char* const start = buf + kDbgChunkHead - hl;
    memcpy(start, h, size_t(hl));
    memcpy(buf + kDbgChunkHead + len, "\r\n", 2);
    *out = size_t(hl) + len + 2;
    return start;
}

// --- Keys -------------------------------------------------------------------------------
// FabGL 1.0.9's VirtualKey numbers (enum VirtualKey in fabutils.h; VK_NONE is 0). Task 45d
// static_asserts each against fabgl::VK_* in input_ps2.cpp, so a FabGL update cannot move
// them silently. Letters are the lower case VK_a..VK_z: a HID usage has no shift.
constexpr uint16_t kVkSpace = 1;   // VK_SPACE
constexpr uint16_t kVk0 = 2;   // VK_0
constexpr uint16_t kVk1 = 3;   // VK_1
constexpr uint16_t kVk2 = 4;   // VK_2
constexpr uint16_t kVk3 = 5;   // VK_3
constexpr uint16_t kVk4 = 6;   // VK_4
constexpr uint16_t kVk5 = 7;   // VK_5
constexpr uint16_t kVk6 = 8;   // VK_6
constexpr uint16_t kVk7 = 9;   // VK_7
constexpr uint16_t kVk8 = 10;   // VK_8
constexpr uint16_t kVk9 = 11;   // VK_9
constexpr uint16_t kVkKP_0 = 12;   // VK_KP_0
constexpr uint16_t kVkKP_1 = 13;   // VK_KP_1
constexpr uint16_t kVkKP_2 = 14;   // VK_KP_2
constexpr uint16_t kVkKP_3 = 15;   // VK_KP_3
constexpr uint16_t kVkKP_4 = 16;   // VK_KP_4
constexpr uint16_t kVkKP_5 = 17;   // VK_KP_5
constexpr uint16_t kVkKP_6 = 18;   // VK_KP_6
constexpr uint16_t kVkKP_7 = 19;   // VK_KP_7
constexpr uint16_t kVkKP_8 = 20;   // VK_KP_8
constexpr uint16_t kVkKP_9 = 21;   // VK_KP_9
constexpr uint16_t kVkA = 22;   // VK_a
constexpr uint16_t kVkB = 23;   // VK_b
constexpr uint16_t kVkC = 24;   // VK_c
constexpr uint16_t kVkD = 25;   // VK_d
constexpr uint16_t kVkE = 26;   // VK_e
constexpr uint16_t kVkF = 27;   // VK_f
constexpr uint16_t kVkG = 28;   // VK_g
constexpr uint16_t kVkH = 29;   // VK_h
constexpr uint16_t kVkI = 30;   // VK_i
constexpr uint16_t kVkJ = 31;   // VK_j
constexpr uint16_t kVkK = 32;   // VK_k
constexpr uint16_t kVkL = 33;   // VK_l
constexpr uint16_t kVkM = 34;   // VK_m
constexpr uint16_t kVkN = 35;   // VK_n
constexpr uint16_t kVkO = 36;   // VK_o
constexpr uint16_t kVkP = 37;   // VK_p
constexpr uint16_t kVkQ = 38;   // VK_q
constexpr uint16_t kVkR = 39;   // VK_r
constexpr uint16_t kVkS = 40;   // VK_s
constexpr uint16_t kVkT = 41;   // VK_t
constexpr uint16_t kVkU = 42;   // VK_u
constexpr uint16_t kVkV = 43;   // VK_v
constexpr uint16_t kVkW = 44;   // VK_w
constexpr uint16_t kVkX = 45;   // VK_x
constexpr uint16_t kVkY = 46;   // VK_y
constexpr uint16_t kVkZ = 47;   // VK_z
constexpr uint16_t kVkGraveAccent = 74;   // VK_GRAVEACCENT
constexpr uint16_t kVkQuote = 76;   // VK_QUOTE
constexpr uint16_t kVkEquals = 78;   // VK_EQUALS
constexpr uint16_t kVkMinus = 79;   // VK_MINUS
constexpr uint16_t kVkKP_MINUS = 80;   // VK_KP_MINUS
constexpr uint16_t kVkKP_PLUS = 82;   // VK_KP_PLUS
constexpr uint16_t kVkKP_MULTIPLY = 83;   // VK_KP_MULTIPLY
constexpr uint16_t kVkBackslash = 85;   // VK_BACKSLASH
constexpr uint16_t kVkKP_DIVIDE = 86;   // VK_KP_DIVIDE
constexpr uint16_t kVkSlash = 87;   // VK_SLASH
constexpr uint16_t kVkKP_PERIOD = 88;   // VK_KP_PERIOD
constexpr uint16_t kVkPeriod = 89;   // VK_PERIOD
constexpr uint16_t kVkComma = 91;   // VK_COMMA
constexpr uint16_t kVkSemicolon = 92;   // VK_SEMICOLON
constexpr uint16_t kVkLeftBracket = 106;   // VK_LEFTBRACKET
constexpr uint16_t kVkRightBracket = 107;   // VK_RIGHTBRACKET
constexpr uint16_t kVkEscape = 125;   // VK_ESCAPE
constexpr uint16_t kVkPrintScreen = 126;   // VK_PRINTSCREEN
constexpr uint16_t kVkInsert = 128;   // VK_INSERT
constexpr uint16_t kVkDelete = 130;   // VK_DELETE
constexpr uint16_t kVkBackspace = 132;   // VK_BACKSPACE
constexpr uint16_t kVkHome = 133;   // VK_HOME
constexpr uint16_t kVkEnd = 135;   // VK_END
constexpr uint16_t kVkPause = 137;   // VK_PAUSE
constexpr uint16_t kVkScrollLock = 139;   // VK_SCROLLLOCK
constexpr uint16_t kVkNumLock = 140;   // VK_NUMLOCK
constexpr uint16_t kVkCapsLock = 141;   // VK_CAPSLOCK
constexpr uint16_t kVkTab = 142;   // VK_TAB
constexpr uint16_t kVkReturn = 143;   // VK_RETURN
constexpr uint16_t kVkKP_ENTER = 144;   // VK_KP_ENTER
constexpr uint16_t kVkPageUp = 146;   // VK_PAGEUP
constexpr uint16_t kVkPageDown = 148;   // VK_PAGEDOWN
constexpr uint16_t kVkUp = 150;   // VK_UP
constexpr uint16_t kVkDown = 152;   // VK_DOWN
constexpr uint16_t kVkLeft = 154;   // VK_LEFT
constexpr uint16_t kVkRight = 156;   // VK_RIGHT
constexpr uint16_t kVkF1 = 159;   // VK_F1
constexpr uint16_t kVkF2 = 160;   // VK_F2
constexpr uint16_t kVkF3 = 161;   // VK_F3
constexpr uint16_t kVkF4 = 162;   // VK_F4
constexpr uint16_t kVkF5 = 163;   // VK_F5
constexpr uint16_t kVkF6 = 164;   // VK_F6
constexpr uint16_t kVkF7 = 165;   // VK_F7
constexpr uint16_t kVkF8 = 166;   // VK_F8
constexpr uint16_t kVkF9 = 167;   // VK_F9
constexpr uint16_t kVkF10 = 168;   // VK_F10
constexpr uint16_t kVkF11 = 169;   // VK_F11
constexpr uint16_t kVkF12 = 170;   // VK_F12

struct DbgKey { uint16_t vk; bool shift; };

// /api/key's queue to inputTask (input_ps2.cpp): this many keys at most. A key sent to a full
// queue is refused with 503, never dropped.
constexpr int kDbgInjectDepth = 8;
// While the API holds the pause and the menu is shut, the CoCo's keyboard scan does not run,
// so a key pressed and let go then would be lost: such a key, the next out of the queue,
// waits (and one already down stays down) until the machine runs again. The firmware's own keys,
// F3 (the menu), F11 (perf overlay) and F12 (reset), go at once, and so does every key while
// the menu is open (the menu reads it).
inline bool dbgInjectWaits(uint16_t vk, bool apiPaused, bool menuOpen)
{
    if (!apiPaused || menuOpen) return false;
    return vk != kVkF3 && vk != kVkF11 && vk != kVkF12;
}

// USB HID keyboard usage (0x04..0x63) to the FabGL key. False for a usage not in the table.
// The US layout without shift: shifted symbols are sent as shift plus the key by the caller.
inline bool dbgHidToKey(uint8_t hid, DbgKey* out)
{
    uint16_t vk = 0;
    if (hid >= 0x04 && hid <= 0x1D) {
        vk = uint16_t(kVkA + (hid - 0x04));
    } else if (hid >= 0x1E && hid <= 0x26) {
        vk = uint16_t(kVk1 + (hid - 0x1E));
    } else if (hid >= 0x3A && hid <= 0x45) {
        vk = uint16_t(kVkF1 + (hid - 0x3A));
    } else if (hid >= 0x59 && hid <= 0x61) {
        vk = uint16_t(kVkKP_1 + (hid - 0x59));
    } else {
        switch (hid) {
        case 0x27: vk = kVk0; break;
        case 0x28: vk = kVkReturn; break;
        case 0x29: vk = kVkEscape; break;
        case 0x2A: vk = kVkBackspace; break;
        case 0x2B: vk = kVkTab; break;
        case 0x2C: vk = kVkSpace; break;
        case 0x2D: vk = kVkMinus; break;
        case 0x2E: vk = kVkEquals; break;
        case 0x2F: vk = kVkLeftBracket; break;
        case 0x30: vk = kVkRightBracket; break;
        case 0x31: vk = kVkBackslash; break;
        case 0x33: vk = kVkSemicolon; break;
        case 0x34: vk = kVkQuote; break;
        case 0x35: vk = kVkGraveAccent; break;
        case 0x36: vk = kVkComma; break;
        case 0x37: vk = kVkPeriod; break;
        case 0x38: vk = kVkSlash; break;
        case 0x39: vk = kVkCapsLock; break;
        case 0x46: vk = kVkPrintScreen; break;
        case 0x47: vk = kVkScrollLock; break;
        case 0x48: vk = kVkPause; break;
        case 0x49: vk = kVkInsert; break;
        case 0x4A: vk = kVkHome; break;
        case 0x4B: vk = kVkPageUp; break;
        case 0x4C: vk = kVkDelete; break;
        case 0x4D: vk = kVkEnd; break;
        case 0x4E: vk = kVkPageDown; break;
        case 0x4F: vk = kVkRight; break;
        case 0x50: vk = kVkLeft; break;
        case 0x51: vk = kVkDown; break;
        case 0x52: vk = kVkUp; break;
        case 0x53: vk = kVkNumLock; break;
        case 0x54: vk = kVkKP_DIVIDE; break;
        case 0x55: vk = kVkKP_MULTIPLY; break;
        case 0x56: vk = kVkKP_MINUS; break;
        case 0x57: vk = kVkKP_PLUS; break;
        case 0x58: vk = kVkKP_ENTER; break;
        case 0x62: vk = kVkKP_0; break;
        case 0x63: vk = kVkKP_PERIOD; break;
        default: return false;
        }
    }
    out->vk = vk;
    out->shift = false;
    return true;
}

// --- /api/video (Task 56a) ----------------------------------------------------------------

// What /api/video says of the GIME and the colours: the register shadow and the palette (read
// on core 1), the legacy latch, the monitor and artifact settings, and the 64 device pixels
// renderLine draws with (vga_out.cpp's s_lut64).
struct DbgVideoState {
    uint8_t gime[16] = {};      // $FF90-$FF9F, as written (the GIME's registers are write-only)
    uint8_t palette[16] = {};   // $FFB0-$FFBF, 6 bits each
    bool legacy = false;        // FF90 bit 7 as latched for the frame (Gime::legacyLatched)
    bool composite = false;     // the monitor: RGB or Composite
    uint8_t artifact = 0;       // 0 off, 1 phase A, 2 phase B (setArtifactMode)
    uint8_t lut[64] = {};       // each 6-bit GIME colour's device pixel
};

// The front-buffer lines /api/video shows: the top, the first and last text rows of a
// 24-row screen and around them, the middle, the bottom.
constexpr int kDbgVideoLines[] = {0, 22, 23, 120, 222, 223, 239};

// One LineState: its fields, and borderPixel, the device pixel its border is drawn with.
inline void dbgLineJson(const emu::LineState& ls, int line, const uint8_t* lut, DbgJson& j)
{
    j.open('{').key("line").i(line).key("addr").u(ls.addr).key("ff98").u(ls.ff98).key("ff99").u(ls.ff99);
    j.key("ff9a").u(ls.ff9a).key("ff9f").u(ls.ff9f).key("border").b(ls.border).key("cocoCompat").b(ls.cocoCompat);
    j.key("vdgMode").u(ls.vdgMode).key("bank").u(ls.bank).key("borderPixel").u(lut[ls.ff9a & 0x3F]);
    j.close('}');
}

// The keys gime, palette, legacy, monitor, artifact, lut and lines into an open object.
// frame is a front buffer of kVisibleLines lines.
inline void dbgVideoJson(const DbgVideoState& v, const emu::LineState* frame, DbgJson& j)
{
    char hex[2 * sizeof v.lut + 1];
    dbgHexEncode(v.gime, sizeof v.gime, hex, sizeof hex);
    j.key("gime").s(hex).key("palette").open('[');
    for (uint8_t c : v.palette) j.u(c);
    j.close(']').key("legacy").b(v.legacy).key("monitor").s(v.composite ? "Composite" : "RGB");
    j.key("artifact").u(v.artifact);
    dbgHexEncode(v.lut, sizeof v.lut, hex, sizeof hex);
    j.key("lut").s(hex).key("lines").open('[');
    for (int line : kDbgVideoLines) dbgLineJson(frame[line], line, v.lut, j);
    j.close(']');
}

// VGA_STATS builds: one completed second of vga_out.cpp's counters, the serial lines'
// figures, taken by vgaPrintStats as it clears them. seq counts the seconds (0: none yet), ms
// is millis() then.
constexpr int kDbgVgaEntryBins = 16;
constexpr int kDbgVgaWorstLines = 10;
constexpr int kDbgVgaBandLines = 8;
constexpr int kDbgVgaBands = emu::kVisibleLines / kDbgVgaBandLines;
constexpr uint8_t kDbgVgaBandNone = 0xFF;
struct DbgVgaStats {
    uint32_t seq, ms;
    int32_t core;
    uint32_t calls, avgCycles, maxCallback, late, overrun, cacheOff, core0Pct;
    uint32_t entryHist[kDbgVgaEntryBins];
    uint32_t done[emu::kVisibleLines];      // worst cycles from callback entry to each line's end
    uint32_t firstDone, secondDone;         // the worst of the even (first) and odd (second) lines
    int32_t firstLine, secondLine;
    int32_t lateLine;                       // the last late one, of this second; -1 if none
    uint32_t lateEntryDescs, lateDescs, lateCycles;
    // Task 56c. The experiment switch (POST /api/video?exp=N) at the end of the second.
    uint32_t exp;
    // The worst lines by their own render cost, fetch (the first touch of the line's bytes, or
    // their copy with exp=1) plus pixel work (renderLine, or the solid fill with exp=3), both
    // from the same sample: costLines of them, worst first.
    int32_t costLines;
    int32_t costLine[kDbgVgaWorstLines];
    uint32_t costFetch[kDbgVgaWorstLines], costPixel[kDbgVgaWorstLines];
    // Core 1 inside runFrame at callback entry: per 8-line band, the percent of the band's
    // drawn lines (kDbgVgaBandNone: none drawn), and over all lines.
    uint8_t busyBand[kDbgVgaBands];
    uint32_t busyPct;
    // Core 0's interrupts as Xtensa INTENABLE and INTERRUPT bit masks: enabled (read by sysTask)
    // and those of them above level 1, which alone can preempt the level-1 callback; pending at
    // entry in every callback (AND: the callback's own) and in any (OR), pending at exit (OR),
    // and the callbacks that ended with one pending that was not pending at their entry.
    uint32_t intEnable, intAboveL1, intEntryAnd, intEntryOr, intExitOr, intNewPending;
};

// The k (<= kDbgVgaWorstLines) of n lines with the largest key(i), largest first, the lower
// line first on a tie; lines whose key is 0 (not drawn) left out. Returns how many.
template <class Key>
inline int dbgWorstBy(int n, int k, int* lines, Key key)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const uint32_t v = key(i);
        if (!v) continue;
        int at = m < k ? m++ : k;
        if (at == k) {
            if (v <= key(lines[k - 1])) continue;
            at = k - 1;
        }
        while (at > 0 && key(lines[at - 1]) < v) {
            lines[at] = lines[at - 1];
            at--;
        }
        lines[at] = i;
    }
    return m;
}

// The k lines with the largest done[].
inline int dbgVgaWorstLines(const uint32_t* done, int n, int k, int* lines)
{
    return dbgWorstBy(n, k, lines, [done](int i) { return done[i]; });
}

// A line's cost as the callback keeps it: fetch cycles in the high half, pixel cycles in the
// low half, each saturated at 0xFFFF. In the interrupt: always inlined.
__attribute__((always_inline)) inline uint32_t dbgVgaPackCost(uint32_t fetch, uint32_t pixel)
{
    return (fetch > 0xFFFF ? 0xFFFFu : fetch) << 16 | (pixel > 0xFFFF ? 0xFFFFu : pixel);
}
__attribute__((always_inline)) inline uint32_t dbgVgaCostSum(uint32_t packed) { return (packed >> 16) + (packed & 0xFFFF); }

// The worst lines of n packed costs (by fetch + pixel) into s's cost fields.
inline void dbgVgaWorstCosts(const uint32_t* packed, int n, DbgVgaStats& s)
{
    int lines[kDbgVgaWorstLines];
    s.costLines = dbgWorstBy(n, kDbgVgaWorstLines, lines, [packed](int i) { return dbgVgaCostSum(packed[i]); });
    for (int r = 0; r < s.costLines; r++) {
        s.costLine[r] = lines[r];
        s.costFetch[r] = packed[lines[r]] >> 16;
        s.costPixel[r] = packed[lines[r]] & 0xFFFF;
    }
}

// Per kDbgVgaBandLines-line band, busy*100/seen over the band's lines (kDbgVgaBandNone when
// none was drawn), into band[n / kDbgVgaBandLines]; returns the percent over all n lines.
inline uint32_t dbgVgaBusyBands(const uint8_t* busy, const uint8_t* seen, int n, uint8_t* band)
{
    uint32_t allBusy = 0, allSeen = 0;
    for (int b = 0; b < n / kDbgVgaBandLines; b++) {
        uint32_t bb = 0, ss = 0;
        for (int i = b * kDbgVgaBandLines; i < (b + 1) * kDbgVgaBandLines; i++) {
            bb += busy[i];
            ss += seen[i];
        }
        band[b] = ss ? uint8_t(bb * 100 / ss) : kDbgVgaBandNone;
        allBusy += bb;
        allSeen += ss;
    }
    return allSeen ? allBusy * 100 / allSeen : 0;
}

// The bytes renderLine reads from video RAM for a line, from ls.addr with the bank ORed in:
// what the callback touches (exp 0 and 3) or copies (exp 1) first. As render.cpp's lineBytes
// callers: 0 for a border line, the 257-byte window with a horizontal offset (GIME modes),
// else what the mode shows. In the interrupt: always inlined.
__attribute__((always_inline)) inline uint32_t dbgLineFetchBytes(const emu::LineState& ls)
{
    if (ls.border) return 0;
    if (ls.cocoCompat) {
        if (!(ls.vdgMode & 0x80)) return 32;        // VDG text
        const uint8_t gm = (ls.vdgMode >> 4) & 7;
        const bool sized = gm == 0 || ((gm & 1) && gm != 7);
        return (sized && (ls.vdgMode & 1)) ? 16 : 32;
    }
    if (ls.ff9f & 0x7F) return 257;                 // RenderScratch::kLineWindow
    const bool wide = ls.ff99 & 0x04;
    if (ls.ff98 & 0x80) return uint32_t(wide ? 20 : 16) << ((ls.ff99 >> 3) & 3);
    const bool hires = ls.ff99 & 0x10;
    const uint32_t cols = hires ? (wide ? 80 : 64) : (wide ? 40 : 32);
    return (ls.ff99 & 0x01) ? cols * 2 : cols;
}

// The stats object; ageMs is nowMs - s.ms.
inline void dbgVgaStatsJson(const DbgVgaStats& s, uint32_t nowMs, DbgJson& j)
{
    j.open('{').key("seq").u(s.seq).key("ms").u(s.ms).key("ageMs").u(nowMs - s.ms).key("core").i(s.core);
    j.key("calls").u(s.calls).key("avgCycles").u(s.avgCycles).key("maxCallback").u(s.maxCallback);
    j.key("late").u(s.late).key("overrun").u(s.overrun).key("cacheOff").u(s.cacheOff).key("core0Pct").u(s.core0Pct);
    j.key("entryHist").open('[');
    for (uint32_t n : s.entryHist) j.u(n);
    j.close(']').key("worstLines").open('[');
    int lines[kDbgVgaWorstLines];
    const int m = dbgVgaWorstLines(s.done, emu::kVisibleLines, kDbgVgaWorstLines, lines);
    for (int i = 0; i < m; i++) j.open('[').i(lines[i]).u(s.done[lines[i]]).close(']');
    j.close(']');
    j.key("firstDone").u(s.firstDone).key("firstDoneLine").i(s.firstLine);
    j.key("secondDone").u(s.secondDone).key("secondDoneLine").i(s.secondLine);
    j.key("lateLine").i(s.lateLine).key("lateEntryDescs").u(s.lateEntryDescs).key("lateDescs").u(s.lateDescs);
    j.key("lateCycles").u(s.lateCycles);
    j.key("exp").u(s.exp).key("lineCost").open('[');
    for (int r = 0; r < s.costLines; r++) j.open('[').i(s.costLine[r]).u(s.costFetch[r]).u(s.costPixel[r]).close(']');
    j.close(']').key("core1BusyPct").u(s.busyPct).key("core1BusyLines").open('[');
    for (uint8_t b : s.busyBand) j.i(b == kDbgVgaBandNone ? -1 : int32_t(b));
    j.close(']').key("ints").open('{');
    const struct {
        const char* k;
        uint32_t v;
    } masks[] = {{"enable", s.intEnable}, {"aboveL1", s.intAboveL1}, {"entryAnd", s.intEntryAnd},
                 {"entryOr", s.intEntryOr}, {"exitOr", s.intExitOr}};
    for (const auto& m : masks) {
        char hex[11];
        snprintf(hex, sizeof hex, "0x%08X", unsigned(m.v));
        j.key(m.k).s(hex);
    }
    j.key("newPending").u(s.intNewPending).close('}').close('}');
}
