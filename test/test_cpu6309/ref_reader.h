// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_cpu6309/ref_reader.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Reader for the MAME HD6309 reference traces in test/test_cpu6309/ref/.
//  Format and how they were made: tools/mame6309/README.md.
// ============================================================================
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace ref6309 {

struct State {
    uint16_t pc;
    uint8_t  a, b, e, f;
    uint16_t x, y, u, s;
    uint8_t  dp, cc;
    uint16_t v;
    uint8_t  md;
    uint32_t cycles;        // since the program started
};

enum Line { IRQ = 0, FIRQ = 1, NMI = 2 };

// One record: 's' = CPU state at an instruction boundary (before the
// instruction at st.pc); 'i' = the CPU entered an interrupt on `line` here,
// `at` is the PC it interrupted (the PC pushed).
struct Step {
    char        kind;
    State       st;
    int         line;
    uint16_t    at;
    std::string dasm;       // MAME's disassembly of the instruction at st.pc
};

struct Block {
    uint16_t             addr;
    std::vector<uint8_t> bytes;
};

struct Trace {
    std::string                                   name;
    uint16_t                                      org = 0, end = 0;
    std::vector<Block>                            mem;      // initial memory; the rest is zero
    std::vector<std::pair<uint16_t, uint16_t>>    checks;   // (addr, len) regions compared at the end
    std::vector<Block>                            final;    // non-zero bytes of the check regions at the end
    std::vector<Step>                             steps;
};

// Directory holding INDEX and the *.txt references (next to this header).
inline std::string refDir()
{
    std::string f = __FILE__;
    const size_t slash = f.find_last_of('/');
    return (slash == std::string::npos ? std::string(".") : f.substr(0, slash)) + "/ref";
}

inline bool parseHexBytes(const char* p, std::vector<uint8_t>& out)
{
    while (*p == ' ') ++p;
    while (p[0] && p[0] != '\n' && p[0] != '\r') {
        char h[3] = {p[0], p[1], 0};
        if (!p[1]) return false;
        char* endp = nullptr;
        const unsigned long v = strtoul(h, &endp, 16);
        if (endp != h + 2) return false;
        out.push_back(uint8_t(v));
        p += 2;
    }
    return true;
}

inline std::vector<std::string> readIndex()
{
    std::vector<std::string> names;
    FILE* fp = fopen((refDir() + "/INDEX").c_str(), "r");
    if (!fp) return names;
    char line[256];
    while (fgets(line, sizeof line, fp)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
        if (!s.empty()) names.push_back(s);
    }
    fclose(fp);
    return names;
}

// Loads one reference file. On failure returns false with a message in err.
inline bool load(const std::string& path, Trace& t, std::string& err)
{
    FILE* fp = fopen(path.c_str(), "r");
    if (!fp) { err = "cannot open " + path; return false; }
    char line[1024];
    int n = 0;
    bool done = false;
    auto fail = [&](const char* why) {
        char buf[64];
        snprintf(buf, sizeof buf, ":%d: ", n);
        err = path + buf + why;
        fclose(fp);
        return false;
    };
    while (fgets(line, sizeof line, fp)) {
        ++n;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (done) return fail("text after 'done'");
        char tag[16] = {0};
        if (sscanf(line, "%15s", tag) != 1) continue;
        const char* rest = line + strlen(tag);
        if (!strcmp(tag, "name")) {
            char nm[128];
            if (sscanf(rest, "%127s", nm) != 1) return fail("bad name");
            t.name = nm;
        } else if (!strcmp(tag, "org") || !strcmp(tag, "end")) {
            unsigned v;
            if (sscanf(rest, "%x", &v) != 1 || v > 0xFFFF) return fail("bad org/end");
            (tag[0] == 'o' ? t.org : t.end) = uint16_t(v);
        } else if (!strcmp(tag, "mem") || !strcmp(tag, "final")) {
            unsigned a;
            int used = 0;
            Block b;
            if (sscanf(rest, "%x%n", &a, &used) != 1 || a > 0xFFFF) return fail("bad block address");
            b.addr = uint16_t(a);
            if (!parseHexBytes(rest + used, b.bytes) || b.bytes.empty()) return fail("bad block bytes");
            if (a + b.bytes.size() > 0x10000) return fail("block past $FFFF");
            (tag[0] == 'm' ? t.mem : t.final).push_back(b);
        } else if (!strcmp(tag, "check")) {
            unsigned a, len;
            if (sscanf(rest, "%x %x", &a, &len) != 2 || a + len > 0x10000) return fail("bad check");
            t.checks.push_back({uint16_t(a), uint16_t(len)});
        } else if (!strcmp(tag, "s")) {
            unsigned f[13];
            unsigned long cyc;
            int used = 0;
            if (sscanf(rest, "%x %x %x %x %x %x %x %x %x %x %x %x %x %lu%n",
                       &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7], &f[8], &f[9],
                       &f[10], &f[11], &f[12], &cyc, &used) != 14)
                return fail("bad state line");
            const unsigned lim[13] = {0xFFFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
                                      0xFF, 0xFF, 0xFFFF, 0xFF};
            for (int i = 0; i < 13; ++i)
                if (f[i] > lim[i]) return fail("register value out of range");
            Step s{};
            s.kind = 's';
            s.st = State{uint16_t(f[0]), uint8_t(f[1]), uint8_t(f[2]), uint8_t(f[3]), uint8_t(f[4]),
                         uint16_t(f[5]), uint16_t(f[6]), uint16_t(f[7]), uint16_t(f[8]),
                         uint8_t(f[9]), uint8_t(f[10]), uint16_t(f[11]), uint8_t(f[12]), uint32_t(cyc)};
            const char* semi = strchr(rest + used, ';');
            if (semi) {
                std::string d(semi + 1);
                while (!d.empty() && (d.back() == '\n' || d.back() == '\r')) d.pop_back();
                if (!d.empty() && d[0] == ' ') d.erase(0, 1);
                s.dasm = d;
            }
            t.steps.push_back(s);
        } else if (!strcmp(tag, "i")) {
            char ln[8];
            unsigned at;
            if (sscanf(rest, "%7s %x", ln, &at) != 2 || at > 0xFFFF) return fail("bad interrupt line");
            Step s{};
            s.kind = 'i';
            if (!strcmp(ln, "IRQ")) s.line = IRQ;
            else if (!strcmp(ln, "FIRQ")) s.line = FIRQ;
            else if (!strcmp(ln, "NMI")) s.line = NMI;
            else return fail("unknown interrupt line");
            s.at = uint16_t(at);
            t.steps.push_back(s);
        } else if (!strcmp(tag, "done")) {
            done = true;
        } else {
            return fail("unknown record");
        }
    }
    fclose(fp);
    if (!done) { err = path + ": missing 'done' (truncated?)"; return false; }
    return true;
}

// Initial 64K image for a flat test bus: zero, then the mem blocks.
inline void fillMemory(const Trace& t, uint8_t* mem64k)
{
    memset(mem64k, 0, 0x10000);
    for (const Block& b : t.mem)
        for (size_t i = 0; i < b.bytes.size(); ++i) mem64k[b.addr + i] = b.bytes[i];
}

// Expected contents of every check region at the end (zero except `final`).
inline void expectedFinal(const Trace& t, uint8_t* mem64k)
{
    for (const auto& c : t.checks) memset(mem64k + c.first, 0, c.second);
    for (const Block& b : t.final)
        for (size_t i = 0; i < b.bytes.size(); ++i) mem64k[b.addr + i] = b.bytes[i];
}

}  // namespace ref6309
