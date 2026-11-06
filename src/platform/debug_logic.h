// license:BSD-3-Clause
// copyright-holders:reyco
// The part of the debug HTTP API (Task 45) that knows nothing of the board: parsing, the JSON
// writer, the request slot between the cores, the pause holders and the HID key table. The
// server (ESP-IDF) is built on this; the native tests run it.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "emu/trace_ring.h"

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
        char t[16];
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
