// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_debug/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The pure part of the debug HTTP API (Task 45a): parsing, JSON, the request slot, the pause
//  holders, the HID table, the trace rings and the PNG writer.
// ============================================================================
#include <unity.h>
#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "platform/debug_logic.h"
#include "platform/png_indexed.h"

void setUp() {}
void tearDown() {}

void test_parse_u32()
{
    uint32_t v = 99;
    TEST_ASSERT_TRUE(dbgParseU32("0", &v));
    TEST_ASSERT_EQUAL_UINT32(0, v);
    TEST_ASSERT_TRUE(dbgParseU32("4096", &v));
    TEST_ASSERT_EQUAL_UINT32(4096, v);
    TEST_ASSERT_TRUE(dbgParseU32("0x3f00", &v));
    TEST_ASSERT_EQUAL_UINT32(0x3F00, v);
    TEST_ASSERT_TRUE(dbgParseU32("0XFF", &v));
    TEST_ASSERT_EQUAL_UINT32(255, v);
    TEST_ASSERT_TRUE(dbgParseU32("4294967295", &v));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, v);
    TEST_ASSERT_TRUE(dbgParseU32("0xFFFFFFFF", &v));
    for (const char* bad : {"", "12a", "0x", "4294967296", "-1", "0x100000000", " 1", "1 ", "0xg"})
        TEST_ASSERT_FALSE_MESSAGE(dbgParseU32(bad, &v), bad);
    TEST_ASSERT_FALSE(dbgParseU32(nullptr, &v));
}

void test_hex()
{
    uint8_t b[8];
    TEST_ASSERT_EQUAL_INT(5, dbgHexDecode("8641b7ff22", b, sizeof b));
    const uint8_t want[5] = {0x86, 0x41, 0xB7, 0xFF, 0x22};
    TEST_ASSERT_EQUAL_MEMORY(want, b, 5);
    TEST_ASSERT_EQUAL_INT(2, dbgHexDecode("AbCd", b, sizeof b));
    TEST_ASSERT_EQUAL_UINT8(0xAB, b[0]);
    TEST_ASSERT_EQUAL_INT(0, dbgHexDecode("", b, sizeof b));
    TEST_ASSERT_EQUAL_INT(-1, dbgHexDecode(nullptr, b, sizeof b));
    TEST_ASSERT_EQUAL_INT(-1, dbgHexDecode("123", b, sizeof b));
    TEST_ASSERT_EQUAL_INT(-1, dbgHexDecode("zz", b, sizeof b));
    TEST_ASSERT_EQUAL_INT(-1, dbgHexDecode("0102030405", b, 4));
    TEST_ASSERT_EQUAL_INT(4, dbgHexDecode("01020304", b, 4));

    const uint8_t in[2] = {0x00, 0xAB};
    char out[8];
    TEST_ASSERT_EQUAL_UINT(4, dbgHexEncode(in, 2, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("00ab", out);
    // cap 4 holds one byte and the NUL
    TEST_ASSERT_EQUAL_UINT(2, dbgHexEncode(in, 2, out, 4));
    TEST_ASSERT_EQUAL_STRING("00", out);
    TEST_ASSERT_EQUAL_UINT(0, dbgHexEncode(in, 2, out, 1));
    TEST_ASSERT_EQUAL_CHAR(0, out[0]);
}

void test_url_form()
{
    char v[64];
    const char* form = "op=mount&drive=0&path=%2FDISKS%2FA+B.DSK";
    TEST_ASSERT_TRUE(dbgFormValue(form, "path", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("/DISKS/A B.DSK", v);
    TEST_ASSERT_TRUE(dbgFormValue(form, "drive", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("0", v);
    TEST_ASSERT_TRUE(dbgFormValue(form, "op", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("mount", v);
    TEST_ASSERT_FALSE(dbgFormValue(form, "nope", v, sizeof v));
    TEST_ASSERT_FALSE(dbgFormValue(form, "dri", v, sizeof v));      // prefix of a key is not the key
    TEST_ASSERT_FALSE(dbgFormValue("a=%G1", "a", v, sizeof v));
    TEST_ASSERT_FALSE(dbgFormValue("a=%4", "a", v, sizeof v));      // truncated %
    TEST_ASSERT_FALSE(dbgFormValue("a=1234567890", "a", v, 10));    // 10 chars need cap 11
    TEST_ASSERT_TRUE(dbgFormValue("a=123456789", "a", v, 10));
    TEST_ASSERT_TRUE(dbgFormValue("flag&b=1", "flag", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("", v);
    TEST_ASSERT_FALSE(dbgFormValue("", "a", v, sizeof v));

    TEST_ASSERT_EQUAL_UINT(3, dbgUrlDecode("a%20b", 5, v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("a b", v);
    TEST_ASSERT_EQUAL_UINT(1, dbgUrlDecode("a%2", 1, v, sizeof v));    // n cuts the input: "a" only
    TEST_ASSERT_EQUAL_UINT(SIZE_MAX, dbgUrlDecode("a%2", 3, v, sizeof v));
    TEST_ASSERT_EQUAL_UINT(SIZE_MAX, dbgUrlDecode("a%00b", 5, v, sizeof v));
    TEST_ASSERT_FALSE(dbgFormValue("p=a%00b", "p", v, sizeof v));
    TEST_ASSERT_TRUE(dbgFormValue("p=a%01b", "p", v, sizeof v));
}

void test_mem_range()
{
    TEST_ASSERT_TRUE(dbgMemRange(0xFFFF, 1, 0x10000));
    TEST_ASSERT_FALSE(dbgMemRange(0xFFFF, 2, 0x10000));
    TEST_ASSERT_FALSE(dbgMemRange(0, 0, 0x10000));
    TEST_ASSERT_FALSE(dbgMemRange(0, 0, 0xFFFFFFFFu));
    TEST_ASSERT_TRUE(dbgMemRange(0, kDbgMaxXfer, 0x10000));
    TEST_ASSERT_FALSE(dbgMemRange(0, 4097, 0x10000));
    TEST_ASSERT_FALSE(dbgMemRange(0, 4097, 0xFFFFFFFFu));
    TEST_ASSERT_FALSE(dbgMemRange(0xFFFFFFFFu, 2, 0xFFFFFFFFu));
    TEST_ASSERT_FALSE(dbgMemRange(0xFFFFFFFFu, 1, 0xFFFFFFFFu));
}

void test_json()
{
    char buf[256];
    DbgJson j(buf, sizeof buf);
    j.open('{').key("n").u(7).key("neg").i(-3).key("ok").b(true);
    j.key("list").open('[').u(1).s("x").open('{').key("a").b(false).close('}').close(']');
    j.key("t").s("a\"b\n").key("bs").s("c\\d").key("r").raw("null").close('}');
    TEST_ASSERT_TRUE(j.ok());
    TEST_ASSERT_EQUAL_STRING("{\"n\":7,\"neg\":-3,\"ok\":true,\"list\":[1,\"x\",{\"a\":false}],"
                             "\"t\":\"a\\\"b\\n\",\"bs\":\"c\\\\d\",\"r\":null}",
                             j.c_str());
    TEST_ASSERT_EQUAL_UINT(strlen(buf), j.size());

    char c[16];
    DbgJson k(c, sizeof c);
    k.s("\x01");
    TEST_ASSERT_TRUE(k.ok());
    TEST_ASSERT_EQUAL_STRING("\"\\u0001\"", c);

    char hi[32];
    DbgJson h(hi, sizeof hi);
    h.s("a\xE9\xFF" "b");
    TEST_ASSERT_TRUE(h.ok());
    TEST_ASSERT_EQUAL_STRING("\"a\\u00e9\\u00ffb\"", hi);

    char small[10];
    DbgJson o(small, sizeof small);
    o.open('{').key("abcdefgh").u(123456).close('}');
    TEST_ASSERT_FALSE(o.ok());
    TEST_ASSERT_TRUE(strlen(small) < sizeof small);
    o.u(5);                                         // stays failed, no write
    TEST_ASSERT_FALSE(o.ok());
    TEST_ASSERT_EQUAL_UINT(strlen(small), o.size());

    DbgJson z(nullptr, 0);
    z.open('{');
    TEST_ASSERT_FALSE(z.ok());
}

static void bump(void* ctx) { ++*static_cast<int*>(ctx); }

void test_slot_basic()
{
    DbgSlot s;
    int n = 0;
    TEST_ASSERT_FALSE(s.service());             // nothing pending
    TEST_ASSERT_TRUE(s.submit(bump, &n));
    TEST_ASSERT_FALSE(s.submit(bump, &n));      // busy
    TEST_ASSERT_FALSE(s.done());
    TEST_ASSERT_TRUE(s.service());
    TEST_ASSERT_EQUAL_INT(1, n);
    TEST_ASSERT_TRUE(s.done());
    TEST_ASSERT_FALSE(s.submit(bump, &n));      // Done, not yet released
    TEST_ASSERT_FALSE(s.service());
    s.release();
    TEST_ASSERT_FALSE(s.done());
    TEST_ASSERT_TRUE(s.submit(bump, &n));
}

void test_slot_two_submitters()
{
    for (int round = 0; round < 2000; round++) {
        DbgSlot s;
        std::atomic<int> wins{0}, go{0};
        int n = 0;
        auto try_submit = [&] {
            while (!go.load()) {}
            if (s.submit(bump, &n)) wins++;
        };
        std::thread a(try_submit), b(try_submit);
        go = 1;
        a.join();
        b.join();
        TEST_ASSERT_EQUAL_INT(1, wins.load());
        TEST_ASSERT_TRUE(s.service());
        TEST_ASSERT_EQUAL_INT(1, n);
    }
}

void test_slot_cancel_race()
{
    DbgSlot s;
    int n = 0;
    TEST_ASSERT_TRUE(s.submit(bump, &n));
    TEST_ASSERT_TRUE(s.cancel());
    TEST_ASSERT_FALSE(s.service());
    TEST_ASSERT_EQUAL_INT(0, n);
    TEST_ASSERT_FALSE(s.cancel());

    // Core 1 spins on service(); core 0 submits and cancels at once.
    DbgSlot r;
    std::atomic<int> ran{0};         // fn runs, counted by the fn itself
    std::atomic<bool> stop{false};
    struct Ctx { std::atomic<int>* ran; } ctx{&ran};
    auto fn = [](void* c) { static_cast<Ctx*>(c)->ran->fetch_add(1); };
    std::thread core1([&] {
        while (!stop.load()) r.service();
    });
    int cancelled = 0, waited = 0;
    for (int i = 0; i < 10000; i++) {
        const int before = ran.load();
        TEST_ASSERT_TRUE(r.submit(fn, &ctx));
        if (r.cancel()) {
            cancelled++;
            // withdrawn: give core 1 time to wrongly run it, then check it did not
            for (volatile int k = 0; k < 200; k++) {}
            TEST_ASSERT_EQUAL_INT(before, ran.load());
        } else {
            waited++;
            while (!r.done()) std::this_thread::yield();
            TEST_ASSERT_EQUAL_INT(before + 1, ran.load());
            r.release();
        }
    }
    stop = true;
    core1.join();
    TEST_ASSERT_EQUAL_INT(10000, cancelled + waited);
    TEST_ASSERT_EQUAL_INT(waited, ran.load());
}

void test_pause_holders()
{
    PauseHolders p;
    TEST_ASSERT_FALSE(p.request());
    p.hold(PauseOwner::Api, true);
    p.hold(PauseOwner::Menu, true);
    TEST_ASSERT_TRUE(p.request());
    p.hold(PauseOwner::Menu, false);
    TEST_ASSERT_TRUE(p.request());
    TEST_ASSERT_TRUE(p.held(PauseOwner::Api));
    TEST_ASSERT_FALSE(p.held(PauseOwner::Menu));
    p.hold(PauseOwner::Api, false);
    TEST_ASSERT_FALSE(p.request());
    p.hold(PauseOwner::Menu, true);
    p.hold(PauseOwner::Api, false);
    TEST_ASSERT_TRUE(p.request());
    p.hold(PauseOwner::Menu, true);                 // twice is the same as once
    p.hold(PauseOwner::Menu, false);
    TEST_ASSERT_FALSE(p.request());
}

void test_hid_table()
{
    DbgKey k{};
    TEST_ASSERT_TRUE(dbgHidToKey(0x04, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkA, k.vk);
    TEST_ASSERT_FALSE(k.shift);
    TEST_ASSERT_TRUE(dbgHidToKey(0x1D, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkZ, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x1E, &k));
    TEST_ASSERT_EQUAL_UINT16(kVk1, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x26, &k));
    TEST_ASSERT_EQUAL_UINT16(kVk9, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x27, &k));
    TEST_ASSERT_EQUAL_UINT16(kVk0, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x28, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkReturn, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x2C, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkSpace, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x29, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkEscape, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x57, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkKP_PLUS, k.vk);
    TEST_ASSERT_FALSE(k.shift);
    TEST_ASSERT_TRUE(dbgHidToKey(0x3A, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkF1, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x45, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkF12, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x52, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkUp, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x59, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkKP_1, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x61, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkKP_9, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x62, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkKP_0, k.vk);
    TEST_ASSERT_TRUE(dbgHidToKey(0x58, &k));
    TEST_ASSERT_EQUAL_UINT16(kVkKP_ENTER, k.vk);
    TEST_ASSERT_FALSE(dbgHidToKey(0x00, &k));
    TEST_ASSERT_FALSE(dbgHidToKey(0xE8, &k));
    TEST_ASSERT_FALSE(dbgHidToKey(0x03, &k));
    TEST_ASSERT_FALSE(dbgHidToKey(0x64, &k));
    // Every usage in 0x04..0x63 but the few we leave out (0x32, 0x65..) is in the table, and
    // no two usages share a key.
    int in = 0;
    uint16_t seen[256] = {};
    for (unsigned h = 0x04; h <= 0x63; h++) {
        if (!dbgHidToKey(uint8_t(h), &k)) continue;
        in++;
        TEST_ASSERT_TRUE(k.vk > 0 && k.vk < 256);
        TEST_ASSERT_EQUAL_UINT16(0, seen[k.vk]);
        seen[k.vk] = 1;
    }
    TEST_ASSERT_EQUAL_INT(0x60 - 1, in);            // all but 0x32
}

void test_trace_ring()
{
    using emu::BeckerEvent;
    using emu::BeckerEv;
    emu::TraceRing<BeckerEvent> r;
    BeckerEvent out[8];
    uint32_t lost = 77;
    r.push({1, BeckerEv::Read, 1});                 // detached: nothing
    TEST_ASSERT_EQUAL_UINT(0, r.copy(out, 8, &lost));
    TEST_ASSERT_EQUAL_UINT32(0, lost);

    BeckerEvent buf[4];
    r.attach(buf, 4);
    for (uint32_t i = 1; i <= 6; i++) r.push({i, BeckerEv::Write, uint8_t(i)});
    TEST_ASSERT_EQUAL_UINT(4, r.copy(out, 8, &lost));
    TEST_ASSERT_EQUAL_UINT32(2, lost);
    for (uint32_t i = 0; i < 4; i++) TEST_ASSERT_EQUAL_UINT32(3 + i, out[i].stamp);
    TEST_ASSERT_EQUAL_UINT(2, r.copy(out, 2, &lost));       // max: the newest two
    TEST_ASSERT_EQUAL_UINT32(5, out[0].stamp);
    TEST_ASSERT_EQUAL_UINT32(6, out[1].stamp);
    TEST_ASSERT_EQUAL_UINT32(2, lost);

    r.clear();
    TEST_ASSERT_EQUAL_UINT(0, r.copy(out, 8, &lost));
    TEST_ASSERT_EQUAL_UINT32(0, lost);
    r.push({7, BeckerEv::Status, 0});
    TEST_ASSERT_EQUAL_UINT(1, r.copy(out, 8, &lost));
    TEST_ASSERT_EQUAL_UINT32(7, out[0].stamp);
    TEST_ASSERT_EQUAL_UINT32(0, lost);

    r.attach(nullptr, 0);                           // off again
    r.push({8, BeckerEv::Status, 0});
    TEST_ASSERT_EQUAL_UINT(0, r.copy(out, 8, &lost));
    r.attach(buf, 3);                               // not a power of two: stays off
    r.push({9, BeckerEv::Status, 0});
    TEST_ASSERT_EQUAL_UINT(0, r.copy(out, 8, &lost));

    emu::TraceRing<emu::DwNetEvent> d;
    emu::DwNetEvent db[2], dout[2];
    d.attach(db, 2);
    d.push({5, 3, emu::DwNetEv::Recv, {1, 2, 3}});
    TEST_ASSERT_EQUAL_UINT(1, d.copy(dout, 2, &lost));
    TEST_ASSERT_EQUAL_UINT16(3, dout[0].len);
    TEST_ASSERT_EQUAL_UINT8(3, dout[0].data[2]);
}

void test_crc_adler()
{
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, dbgCrc32(0, (const uint8_t*)"123456789", 9));
    // incremental equals one shot
    uint32_t c = dbgCrc32(0, (const uint8_t*)"1234", 4);
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, dbgCrc32(c, (const uint8_t*)"56789", 5));
    TEST_ASSERT_EQUAL_HEX32(0x11E60398u, dbgAdler32(1, (const uint8_t*)"Wikipedia", 9));
    uint32_t a = dbgAdler32(1, (const uint8_t*)"Wiki", 4);
    TEST_ASSERT_EQUAL_HEX32(0x11E60398u, dbgAdler32(a, (const uint8_t*)"pedia", 5));
}

static bool sinkVec(void* ctx, const uint8_t* p, size_t n)
{
    auto* v = static_cast<std::vector<uint8_t>*>(ctx);
    v->insert(v->end(), p, p + n);
    return true;
}

static uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

void test_png()
{
    const uint8_t pal[2][3] = {{0, 0, 0}, {255, 128, 1}};
    const uint8_t rows[2][3] = {{0, 1, 1}, {1, 0, 1}};
    std::vector<uint8_t> f;
    PngIndexed png;
    TEST_ASSERT_TRUE(png.begin(3, 2, pal, 2, sinkVec, &f));
    TEST_ASSERT_TRUE(png.row(rows[0]));
    TEST_ASSERT_TRUE(png.row(rows[1]));
    TEST_ASSERT_FALSE(png.row(rows[1]));            // a third row is refused
    TEST_ASSERT_TRUE(png.end());
    TEST_ASSERT_EQUAL_UINT(pngIndexedSize(3, 2, 2), f.size());

    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    TEST_ASSERT_EQUAL_MEMORY(sig, f.data(), 8);

    std::vector<uint8_t> z;                         // the IDAT payloads joined
    std::vector<std::string> types;
    size_t p = 8;
    while (p < f.size()) {
        TEST_ASSERT_TRUE(p + 12 <= f.size());
        const uint32_t len = be32(&f[p]);
        TEST_ASSERT_TRUE(p + 12 + len <= f.size());
        types.emplace_back((const char*)&f[p + 4], 4);
        TEST_ASSERT_EQUAL_HEX32(dbgCrc32(0, &f[p + 4], 4 + len), be32(&f[p + 8 + len]));
        const uint8_t* d = &f[p + 8];
        if (types.back() == "IHDR") {
            TEST_ASSERT_EQUAL_UINT32(13, len);
            TEST_ASSERT_EQUAL_UINT32(3, be32(d));
            TEST_ASSERT_EQUAL_UINT32(2, be32(d + 4));
            TEST_ASSERT_EQUAL_UINT8(8, d[8]);
            TEST_ASSERT_EQUAL_UINT8(3, d[9]);
            TEST_ASSERT_EQUAL_UINT8(0, d[10] | d[11] | d[12]);
        } else if (types.back() == "PLTE") {
            TEST_ASSERT_EQUAL_UINT32(6, len);
            TEST_ASSERT_EQUAL_MEMORY(pal, d, 6);
        } else if (types.back() == "IDAT") {
            z.insert(z.end(), d, d + len);
        }
        p += 12 + len;
    }
    TEST_ASSERT_EQUAL_UINT(f.size(), p);
    const std::vector<std::string> want = {"IHDR", "PLTE", "IDAT", "IDAT", "IDAT", "IEND"};
    TEST_ASSERT_TRUE(types == want);

    // inflate: zlib header, stored blocks, Adler32
    TEST_ASSERT_EQUAL_UINT8(0x78, z[0]);
    TEST_ASSERT_EQUAL_UINT(0, ((z[0] << 8) | z[1]) % 31);
    size_t q = 2;
    std::vector<uint8_t> raw;
    bool fin = false;
    while (!fin) {
        fin = z[q] & 1;
        TEST_ASSERT_EQUAL_UINT8(0, z[q] & 6);       // stored
        const unsigned len = z[q + 1] | z[q + 2] << 8, nlen = z[q + 3] | z[q + 4] << 8;
        TEST_ASSERT_EQUAL_UINT(len, (~nlen) & 0xFFFF);
        raw.insert(raw.end(), &z[q + 5], &z[q + 5] + len);
        q += 5 + len;
    }
    TEST_ASSERT_EQUAL_UINT(z.size() - 4, q);
    const std::vector<uint8_t> wantRaw = {0, 0, 1, 1, 0, 1, 0, 1};
    TEST_ASSERT_TRUE(raw == wantRaw);
    TEST_ASSERT_EQUAL_HEX32(dbgAdler32(1, raw.data(), raw.size()), be32(&z[q]));

    // 640x240 with 64 colours: 8+25+(12+192)+240*(12+5+1+640)+2+16+12
    TEST_ASSERT_EQUAL_UINT(8 + 25 + 204 + 240 * 658 + 2 + 16 + 12, pngIndexedSize(640, 240, 64));
    TEST_ASSERT_EQUAL_UINT(0, pngIndexedSize(0, 1, 2));
    TEST_ASSERT_EQUAL_UINT(0, pngIndexedSize(3, 0, 2));
    TEST_ASSERT_EQUAL_UINT(0, pngIndexedSize(3, 2, 257));
}

// The screenshot's shape: 64 colours make a 192 B PLTE (not 256 entries), the file is
// exactly pngIndexedSize, and every chunk's CRC holds.
void test_png_palette_is_only_the_colours_given()
{
    uint8_t pal[64][3];
    for (int i = 0; i < 64; i++) {
        pal[i][0] = uint8_t(((i >> 4) & 3) * 85);
        pal[i][1] = uint8_t(((i >> 2) & 3) * 85);
        pal[i][2] = uint8_t((i & 3) * 85);
    }
    constexpr uint16_t w = 640, h = 4;
    uint8_t row[w];
    for (int x = 0; x < w; x++) row[x] = uint8_t(x & 63);
    std::vector<uint8_t> f;
    PngIndexed png;
    TEST_ASSERT_TRUE(png.begin(w, h, pal, 64, sinkVec, &f));
    for (int y = 0; y < h; y++) TEST_ASSERT_TRUE(png.row(row));
    TEST_ASSERT_TRUE(png.end());
    TEST_ASSERT_EQUAL_UINT(pngIndexedSize(w, h, 64), f.size());
    // The PLTE follows the signature and IHDR (8 + 25).
    const size_t p = 8 + 25;
    TEST_ASSERT_EQUAL_UINT32(192, be32(&f[p]));
    TEST_ASSERT_EQUAL_MEMORY("PLTE", &f[p + 4], 4);
    TEST_ASSERT_EQUAL_MEMORY(pal, &f[p + 8], 192);
    TEST_ASSERT_EQUAL_HEX32(dbgCrc32(0, &f[p + 4], 4 + 192), be32(&f[p + 8 + 192]));
    TEST_ASSERT_EQUAL_MEMORY("IDAT", &f[p + 12 + 192 + 4], 4);   // next chunk straight after
    // One colour: a 3 B PLTE.
    std::vector<uint8_t> g;
    const uint8_t one[1][3] = {{9, 8, 7}};
    const uint8_t z = 0;
    TEST_ASSERT_TRUE(png.begin(1, 1, one, 1, sinkVec, &g));
    TEST_ASSERT_TRUE(png.row(&z) && png.end());
    TEST_ASSERT_EQUAL_UINT(pngIndexedSize(1, 1, 1), g.size());
    TEST_ASSERT_EQUAL_UINT32(3, be32(&g[p]));
    TEST_ASSERT_EQUAL_MEMORY(one, &g[p + 8], 3);
}

static bool sinkFail(void*, const uint8_t*, size_t) { return false; }

void test_png_sink_failure_is_reported()
{
    const uint8_t pal[1][3] = {{1, 2, 3}};
    PngIndexed png;
    TEST_ASSERT_FALSE(png.begin(1, 1, pal, 1, sinkFail, nullptr));
    const uint8_t r = 0;
    TEST_ASSERT_FALSE(png.row(&r));
    TEST_ASSERT_FALSE(png.end());
}

// --- Task 45b: arguments, registers, the network.cfg dump ----------------------------------

void test_form_has_and_args()
{
    TEST_ASSERT_TRUE(dbgFormHas("a=1&pc=2", "pc"));
    TEST_ASSERT_TRUE(dbgFormHas("hard", "hard"));
    TEST_ASSERT_TRUE(dbgFormHas("x=1&hard&y", "hard"));
    TEST_ASSERT_FALSE(dbgFormHas("pcx=1", "pc"));
    TEST_ASSERT_FALSE(dbgFormHas("xpc=1", "pc"));
    TEST_ASSERT_FALSE(dbgFormHas("", "pc"));
    TEST_ASSERT_FALSE(dbgFormHas(nullptr, "pc"));

    char v[8];
    DbgArgs a{"pc=0x10&data=%zz", "pc=5&space=phys&long=123456789"};
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Ok), int(a.get("pc", v, sizeof v)));
    TEST_ASSERT_EQUAL_STRING("0x10", v);                // the body wins
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Ok), int(a.get("space", v, sizeof v)));
    TEST_ASSERT_EQUAL_STRING("phys", v);                // then the query string
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Bad), int(a.get("data", v, sizeof v)));
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Bad), int(a.get("long", v, sizeof v)));   // too long is bad, not absent
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Absent), int(a.get("x", v, sizeof v)));
    TEST_ASSERT_TRUE(a.has("long"));
    TEST_ASSERT_FALSE(a.has("x"));

    uint32_t n = 0;
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Ok), int(a.u32("pc", &n)));
    TEST_ASSERT_EQUAL_UINT32(16, n);
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Bad), int(a.u32("space", &n)));
    n = 77;
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Absent), int(a.u32("x", &n)));
    TEST_ASSERT_EQUAL_UINT32(77, n);
    TEST_ASSERT_TRUE(a.flag("long") == false);
    DbgArgs f{"resume=1&r2=true&r3=0", nullptr};
    TEST_ASSERT_TRUE(f.flag("resume"));
    TEST_ASSERT_TRUE(f.flag("r2"));
    TEST_ASSERT_FALSE(f.flag("r3"));
    TEST_ASSERT_FALSE(f.flag("none"));
    DbgArgs none{nullptr, nullptr};
    TEST_ASSERT_EQUAL_INT(int(DbgArg::Absent), int(none.get("pc", v, sizeof v)));
}

void test_reg_write()
{
    DbgRegWrite w;
    const char* bad = nullptr;
    TEST_ASSERT_TRUE(dbgRegParse(DbgArgs{"pc=0x3f00&a=0x12&cc=0x50", nullptr}, &w, &bad));
    TEST_ASSERT_EQUAL_HEX16(kDbgRegPc | kDbgRegA | kDbgRegCc, w.mask);
    TEST_ASSERT_FALSE(w.has6309());

    emu::Regs6809 r{};
    r.d = 0xAABB;
    r.pc = 1;
    dbgRegApply(w, r);
    TEST_ASSERT_EQUAL_HEX16(0x3F00, r.pc);
    TEST_ASSERT_EQUAL_HEX16(0x12BB, r.d);
    TEST_ASSERT_EQUAL_HEX8(0x50, r.cc);

    // d first, then its halves: a and b given with d win over it, as TTGO
    TEST_ASSERT_TRUE(dbgRegParse(DbgArgs{"d=0x1234&b=0x99", nullptr}, &w, &bad));
    dbgRegApply(w, r);
    TEST_ASSERT_EQUAL_HEX16(0x1299, r.d);
    TEST_ASSERT_TRUE(dbgRegParse(DbgArgs{"w=0x1111&e=0x22&v=0x3333&md=1", nullptr}, &w, &bad));
    TEST_ASSERT_TRUE(w.has6309());
    dbgRegApply(w, r);
    TEST_ASSERT_EQUAL_HEX16(0x2211, r.w);
    TEST_ASSERT_EQUAL_HEX16(0x3333, r.v);
    TEST_ASSERT_EQUAL_HEX8(1, r.md);
    TEST_ASSERT_TRUE(dbgRegParse(DbgArgs{"x=1&y=2&u=3&s=4&dp=5&f=6", nullptr}, &w, &bad));
    dbgRegApply(w, r);
    TEST_ASSERT_EQUAL_UINT16(1, r.x);
    TEST_ASSERT_EQUAL_UINT16(2, r.y);
    TEST_ASSERT_EQUAL_UINT16(3, r.u);
    TEST_ASSERT_EQUAL_UINT16(4, r.s);
    TEST_ASSERT_EQUAL_UINT8(5, r.dp);
    TEST_ASSERT_EQUAL_HEX16(0x2206, r.w);

    TEST_ASSERT_FALSE(dbgRegParse(DbgArgs{"a=256", nullptr}, &w, &bad));
    TEST_ASSERT_EQUAL_STRING("a", bad);
    TEST_ASSERT_FALSE(dbgRegParse(DbgArgs{"pc=0x10000", nullptr}, &w, &bad));
    TEST_ASSERT_EQUAL_STRING("pc", bad);
    TEST_ASSERT_FALSE(dbgRegParse(DbgArgs{"x=abc", nullptr}, &w, &bad));
    TEST_ASSERT_EQUAL_STRING("x", bad);
    TEST_ASSERT_TRUE(dbgRegParse(DbgArgs{"other=1", nullptr}, &w, &bad));
    TEST_ASSERT_EQUAL_HEX16(0, w.mask);
}

void test_regs_json()
{
    emu::Regs6809 r{};
    r.a = 0x12;
    r.b = 0x34;
    r.x = 0x100;
    r.pc = 0xC000;
    r.cc = 0xD5;    // E F I N Z . . C -> 1101 0101
    r.w = 0x5678;
    r.v = 9;
    r.md = 3;
    char buf[512];
    DbgJson j(buf, sizeof buf);
    dbgRegsJson(r, false, 5000000000ull, j);
    TEST_ASSERT_TRUE(j.ok());
    TEST_ASSERT_EQUAL_STRING("{\"a\":18,\"b\":52,\"d\":4660,\"x\":256,\"y\":0,\"u\":0,\"s\":0,\"pc\":49152,\"dp\":0,"
                             "\"cc\":213,\"flags\":{\"E\":1,\"F\":1,\"H\":0,\"I\":1,\"N\":0,\"Z\":1,\"V\":0,\"C\":1},"
                             "\"cpu\":\"6809\",\"cycles\":5000000000}",
                             buf);
    DbgJson k(buf, sizeof buf);
    dbgRegsJson(r, true, 7, k);
    TEST_ASSERT_TRUE(k.ok());
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"cpu\":\"6309\",\"e\":86,\"f\":120,\"w\":22136,\"v\":9,\"md\":3,\"native\":1,"
                                     "\"cycles\":7}"));
}

void test_cfg_json()
{
    char buf[256];
    DbgJson j(buf, sizeof buf);
    dbgCfgJson("network=on\r\n Password = secret \nSSID=home\n# note\n\nnoequals\nssid=work\ndebug=on", j);
    TEST_ASSERT_TRUE(j.ok());
    // keys in lower case, the last line of a key counts, the password only as set
    TEST_ASSERT_EQUAL_STRING("{\"network\":\"on\",\"password\":\"set\",\"ssid\":\"work\",\"debug\":\"on\"}", buf);

    DbgJson k(buf, sizeof buf);
    dbgCfgJson("password=\nk=a\"b", k);
    TEST_ASSERT_EQUAL_STRING("{\"password\":\"\",\"k\":\"a\\\"b\"}", buf);

    DbgJson e(buf, sizeof buf);
    dbgCfgJson(nullptr, e);
    TEST_ASSERT_EQUAL_STRING("{}", buf);
}

// --- the screenshot's send guard ---

void test_send_guard_progress_and_timeouts()
{
    DbgSendGuard g(1000, 30000, 2);
    TEST_ASSERT_TRUE(g.onSend(100, false) == DbgSendGuard::Act::Sent);
    TEST_ASSERT_TRUE(g.onSend(-1, true) == DbgSendGuard::Act::Retry);
    TEST_ASSERT_TRUE(g.onSend(-1, true) == DbgSendGuard::Act::Retry);
    TEST_ASSERT_TRUE(g.onSend(-1, true) == DbgSendGuard::Act::Fail);      // the third in a row
    TEST_ASSERT_FALSE(g.live(1001, true));                                // and it stays failed
    TEST_ASSERT_TRUE(g.onSend(100, false) == DbgSendGuard::Act::Fail);
}

void test_send_guard_progress_resets_timeouts()
{
    DbgSendGuard g(0, 30000, 2);
    TEST_ASSERT_TRUE(g.onSend(-1, true) == DbgSendGuard::Act::Retry);
    TEST_ASSERT_TRUE(g.onSend(-1, true) == DbgSendGuard::Act::Retry);
    TEST_ASSERT_TRUE(g.onSend(10, false) == DbgSendGuard::Act::Sent);
    TEST_ASSERT_TRUE(g.onSend(-1, true) == DbgSendGuard::Act::Retry);
    TEST_ASSERT_TRUE(g.live(5, true));
}

void test_send_guard_error_zero_and_limits()
{
    DbgSendGuard a(0, 30000, 2);
    TEST_ASSERT_TRUE(a.onSend(-2, false) == DbgSendGuard::Act::Fail);     // a socket error
    DbgSendGuard b(0, 30000, 2);
    TEST_ASSERT_TRUE(b.onSend(0, false) == DbgSendGuard::Act::Fail);      // closed
    DbgSendGuard c(0, 30000, 0);
    TEST_ASSERT_TRUE(c.onSend(-1, true) == DbgSendGuard::Act::Fail);      // no retries at all
    // The whole stream's time, across the millis() wrap; and the server going away.
    DbgSendGuard d(0xFFFFF000u, 30000, 2);
    TEST_ASSERT_TRUE(d.live(0xFFFFF000u + 29999u, true));
    TEST_ASSERT_FALSE(d.live(0xFFFFF000u + 30000u, true));
    TEST_ASSERT_TRUE(d.onSend(5, false) == DbgSendGuard::Act::Fail);      // expired is failed
    DbgSendGuard e(0, 30000, 2);
    TEST_ASSERT_FALSE(e.live(10, false));
    TEST_ASSERT_TRUE(e.failed());
}

// Task 51: /api/key during an API pause. A key for the CoCo waits (its scan does not run);
// the firmware's own keys and anything while the menu is open go at once.
void test_inject_waits_while_api_paused()
{
    TEST_ASSERT_FALSE(dbgInjectWaits(kVkA, false, false));          // running
    TEST_ASSERT_TRUE(dbgInjectWaits(kVkA, true, false));            // API pause, menu shut
    TEST_ASSERT_TRUE(dbgInjectWaits(kVkReturn, true, false));
    TEST_ASSERT_FALSE(dbgInjectWaits(kVkA, true, true));            // the menu takes it
    TEST_ASSERT_FALSE(dbgInjectWaits(kVkA, false, true));
    for (uint16_t vk : {kVkF3, kVkF11, kVkF12}) TEST_ASSERT_FALSE(dbgInjectWaits(vk, true, false));
    TEST_ASSERT_TRUE(dbgInjectWaits(kVkF1, true, false));           // the CoCo's F1
    // The queue's depth bounds the wait: a key sent to the full queue is refused (503).
    TEST_ASSERT_EQUAL_INT(8, kDbgInjectDepth);
}

// Task 45e: /api/becker's event entries and the chunk framing around them.
void test_becker_event_json()
{
    char b[64];
    using emu::BeckerEv;
    using emu::BeckerEvent;
    TEST_ASSERT_EQUAL_INT(16, dbgBeckerEventJson(b, sizeof b, BeckerEvent{0x00050007, BeckerEv::Write, 0xD2}));
    TEST_ASSERT_EQUAL_STRING("[327687,\"w\",210]", b);
    dbgBeckerEventJson(b, sizeof b, BeckerEvent{0, BeckerEv::Status, 2});
    TEST_ASSERT_EQUAL_STRING("[0,\"s\",2]", b);
    dbgBeckerEventJson(b, sizeof b, BeckerEvent{4294967295u, BeckerEv::ReadEmpty, 0});
    TEST_ASSERT_EQUAL_STRING("[4294967295,\"e\",0]", b);
    dbgBeckerEventJson(b, sizeof b, BeckerEvent{1, BeckerEv::Read, 255});
    TEST_ASSERT_EQUAL_STRING("[1,\"r\",255]", b);
    TEST_ASSERT_TRUE(kDbgBeckerEventMax >= sizeof "[4294967295,\"e\",255]");
    char tiny[4];
    TEST_ASSERT_EQUAL_INT(-1, dbgBeckerEventJson(tiny, sizeof tiny, BeckerEvent{1, BeckerEv::Read, 255}));
}

void test_net_event_json()
{
    char b[96];
    using emu::DwNetEv;
    emu::DwNetEvent e{123456, 257, DwNetEv::Recv, {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0xAB}};
    dbgNetEventJson(b, sizeof b, e);
    TEST_ASSERT_EQUAL_STRING("[123456,\"recv\",257,\"00112233445566ab\"]", b);
    e = emu::DwNetEvent{7, 3, DwNetEv::Send, {0xD2, 0x00, 0x01}};
    dbgNetEventJson(b, sizeof b, e);
    TEST_ASSERT_EQUAL_STRING("[7,\"send\",3,\"d20001\"]", b);
    e = emu::DwNetEvent{8, 0, DwNetEv::Connect, {}};
    dbgNetEventJson(b, sizeof b, e);
    TEST_ASSERT_EQUAL_STRING("[8,\"conn\",0,\"\"]", b);
    e = emu::DwNetEvent{9, 104, DwNetEv::Close, {}};
    dbgNetEventJson(b, sizeof b, e);
    TEST_ASSERT_EQUAL_STRING("[9,\"close\",104,\"\"]", b);
    // Task 52: the unanswered request sent again on a new connection, with its bytes.
    e = emu::DwNetEvent{10, 5, DwNetEv::Replay, {0xD2, 0x00, 0x00, 0x00, 0x00}};
    dbgNetEventJson(b, sizeof b, e);
    TEST_ASSERT_EQUAL_STRING("[10,\"replay\",5,\"d200000000\"]", b);
    e = emu::DwNetEvent{4294967295u, 65535, DwNetEv::Close, {}};
    TEST_ASSERT_TRUE(dbgNetEventJson(b, sizeof b, e) > 0);
    TEST_ASSERT_TRUE(strlen("[4294967295,\"close\",65535,\"0011223344556677\"]") < kDbgNetEventMax);
}

// A chunk: its size in hex and CRLF before the data, CRLF after, in place.
void test_chunk_frame()
{
    char b[kDbgChunkHead + 16 + 2];
    memcpy(b + kDbgChunkHead, "hello, chunked!!", 16);
    size_t len = 0;
    const char* p = dbgChunkFrame(b, 16, &len);
    TEST_ASSERT_EQUAL_UINT(2 + 2 + 16 + 2, len);
    TEST_ASSERT_EQUAL_MEMORY("10\r\nhello, chunked!!\r\n", p, len);
    char c[kDbgChunkHead + 4096 + 2];
    memset(c + kDbgChunkHead, 'x', 4096);
    p = dbgChunkFrame(c, 4096, &len);
    TEST_ASSERT_EQUAL_UINT(4 + 2 + 4096 + 2, len);
    TEST_ASSERT_EQUAL_MEMORY("1000\r\nxx", p, 8);
    TEST_ASSERT_EQUAL_MEMORY("x\r\n", p + len - 3, 3);
}

// /api/video (Task 56a): the GIME shadow, the palette, the settings, the LUT and the 7 lines.
void test_video_json()
{
    static emu::LineState frame[emu::kVisibleLines];
    memset(frame, 0, sizeof frame);
    frame[23].addr = 0x6C000;
    frame[23].ff98 = 0x80;
    frame[23].ff99 = 0x1E;
    frame[23].ff9a = 0x47;      // bits 7-6 not part of the border pixel's index
    frame[23].ff9f = 3;
    frame[23].vdgMode = 0xF2;
    frame[23].bank = 1;
    frame[23].border = true;
    frame[239].cocoCompat = true;
    DbgVideoState v;
    for (int i = 0; i < 16; i++) v.gime[i] = uint8_t(0x90 + i);
    for (int i = 0; i < 16; i++) v.palette[i] = uint8_t(i * 4);
    for (int i = 0; i < 64; i++) v.lut[i] = uint8_t(0xC0 | i);
    v.legacy = true;
    v.composite = true;
    v.artifact = 2;
    static char buf[2048];
    DbgJson j(buf, sizeof buf);
    j.open('{');
    dbgVideoJson(v, frame, j);
    j.close('}');
    TEST_ASSERT_TRUE(j.ok());
    TEST_ASSERT_NOT_NULL(strstr(buf, "{\"gime\":\"909192939495969798999a9b9c9d9e9f\",\"palette\":[0,4,8,12,16,20,24,28,32,"
                                     "36,40,44,48,52,56,60],\"legacy\":true,\"monitor\":\"Composite\",\"artifact\":2,"
                                     "\"lut\":\"c0c1c2"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "fdfeff\",\"lines\":[{\"line\":0,"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "{\"line\":23,\"addr\":442368,\"ff98\":128,\"ff99\":30,\"ff9a\":71,\"ff9f\":3,"
                                     "\"border\":true,\"cocoCompat\":false,\"vdgMode\":242,\"bank\":1,\"borderPixel\":199}"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "{\"line\":239,\"addr\":0,\"ff98\":0,\"ff99\":0,\"ff9a\":0,\"ff9f\":0,"
                                     "\"border\":false,\"cocoCompat\":true,\"vdgMode\":0,\"bank\":0,\"borderPixel\":192}]}"));
    int lines = 0;
    for (const char* p = buf; (p = strstr(p, "\"line\":")); p++) lines++;
    TEST_ASSERT_EQUAL(7, lines);
    v.composite = false;
    DbgJson k(buf, sizeof buf);
    k.open('{');
    dbgVideoJson(v, frame, k);
    k.close('}');
    TEST_ASSERT_TRUE(k.ok());
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"monitor\":\"RGB\""));
}

void test_vga_worst_lines()
{
    uint32_t done[emu::kVisibleLines] = {};
    int lines[kDbgVgaWorstLines];
    TEST_ASSERT_EQUAL(0, dbgVgaWorstLines(done, emu::kVisibleLines, kDbgVgaWorstLines, lines));
    done[5] = 100;
    done[9] = 300;
    done[2] = 300;
    TEST_ASSERT_EQUAL(3, dbgVgaWorstLines(done, emu::kVisibleLines, kDbgVgaWorstLines, lines));
    TEST_ASSERT_EQUAL(2, lines[0]);     // the tie: the lower line first
    TEST_ASSERT_EQUAL(9, lines[1]);
    TEST_ASSERT_EQUAL(5, lines[2]);
    for (int i = 0; i < emu::kVisibleLines; i++) done[i] = uint32_t(1000 + (i * 37) % 240);
    TEST_ASSERT_EQUAL(10, dbgVgaWorstLines(done, emu::kVisibleLines, kDbgVgaWorstLines, lines));
    // (i * 37) % 240 takes each value once (37 and 240 coprime): 239 down to 230.
    for (int r = 0; r < 10; r++) TEST_ASSERT_EQUAL_UINT32(1000 + 239 - r, done[lines[r]]);
}

void test_vga_stats_json()
{
    static DbgVgaStats s;
    memset(&s, 0, sizeof s);
    s.seq = 7;
    s.ms = 5000;
    s.core = 0;
    s.calls = 14540;
    s.avgCycles = 9000;
    s.maxCallback = 27000;
    s.late = 2;
    s.overrun = 1;
    s.cacheOff = 4;
    s.core0Pct = 54;
    s.entryHist[0] = 14000;
    s.entryHist[15] = 3;
    s.done[100] = 20000;
    s.done[101] = 26000;
    s.firstDone = 20000;
    s.firstLine = 100;
    s.secondDone = 26000;
    s.secondLine = 101;
    s.lateLine = 101;
    s.lateEntryDescs = 3;
    s.lateDescs = 12;
    s.lateCycles = 26500;
    s.exp = 2;
    s.costLines = 2;
    s.costLine[0] = 101;
    s.costFetch[0] = 900;
    s.costPixel[0] = 14000;
    s.costLine[1] = 100;
    s.costFetch[1] = 800;
    s.costPixel[1] = 4000;
    for (uint8_t& b : s.busyBand) b = 0;
    s.busyBand[0] = kDbgVgaBandNone;
    s.busyBand[11] = 100;
    s.busyPct = 4;
    s.intEnable = 0x0000A0C1;
    s.intAboveL1 = 0x00008000;
    s.intEntryAnd = 0x00000001;
    s.intEntryOr = 0x00000041;
    s.intExitOr = 0x000000C1;
    s.intNewPending = 12;
    static char buf[2048];
    DbgJson j(buf, sizeof buf);
    dbgVgaStatsJson(s, 5250, j);
    TEST_ASSERT_TRUE(j.ok());
    TEST_ASSERT_EQUAL_STRING("{\"seq\":7,\"ms\":5000,\"ageMs\":250,\"core\":0,\"calls\":14540,\"avgCycles\":9000,"
                             "\"maxCallback\":27000,\"late\":2,\"overrun\":1,\"cacheOff\":4,\"core0Pct\":54,"
                             "\"entryHist\":[14000,0,0,0,0,0,0,0,0,0,0,0,0,0,0,3],"
                             "\"worstLines\":[[101,26000],[100,20000]],\"firstDone\":20000,\"firstDoneLine\":100,"
                             "\"secondDone\":26000,\"secondDoneLine\":101,\"lateLine\":101,\"lateEntryDescs\":3,"
                             "\"lateDescs\":12,\"lateCycles\":26500,\"exp\":2,"
                             "\"lineCost\":[[101,900,14000],[100,800,4000]],\"core1BusyPct\":4,"
                             "\"core1BusyLines\":[-1,0,0,0,0,0,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
                             "\"ints\":{\"enable\":\"0x0000A0C1\",\"aboveL1\":\"0x00008000\",\"entryAnd\":\"0x00000001\","
                             "\"entryOr\":\"0x00000041\",\"exitOr\":\"0x000000C1\",\"newPending\":12}}",
                             buf);
}

void test_vga_cost_pack_and_worst()
{
    TEST_ASSERT_EQUAL_HEX32(0x03E80BB8u, dbgVgaPackCost(1000, 3000));
    TEST_ASSERT_EQUAL_HEX32(0xFFFF0001u, dbgVgaPackCost(70000, 1));      // saturated, not wrapped
    TEST_ASSERT_EQUAL_HEX32(0x0002FFFFu, dbgVgaPackCost(2, 0x12345));
    TEST_ASSERT_EQUAL_UINT32(4000, dbgVgaCostSum(dbgVgaPackCost(1000, 3000)));
    uint32_t packed[emu::kVisibleLines] = {};
    static DbgVgaStats s;
    memset(&s, 0, sizeof s);
    dbgVgaWorstCosts(packed, emu::kVisibleLines, s);
    TEST_ASSERT_EQUAL(0, s.costLines);
    packed[87] = dbgVgaPackCost(500, 14500);    // sum 15000
    packed[88] = dbgVgaPackCost(14000, 2000);   // 16000: ranked by the sum, not by either half
    packed[3] = dbgVgaPackCost(100, 200);
    dbgVgaWorstCosts(packed, emu::kVisibleLines, s);
    TEST_ASSERT_EQUAL(3, s.costLines);
    TEST_ASSERT_EQUAL(88, s.costLine[0]);
    TEST_ASSERT_EQUAL_UINT32(14000, s.costFetch[0]);
    TEST_ASSERT_EQUAL_UINT32(2000, s.costPixel[0]);
    TEST_ASSERT_EQUAL(87, s.costLine[1]);
    TEST_ASSERT_EQUAL_UINT32(500, s.costFetch[1]);
    TEST_ASSERT_EQUAL_UINT32(14500, s.costPixel[1]);
    TEST_ASSERT_EQUAL(3, s.costLine[2]);
    for (int i = 0; i < emu::kVisibleLines; i++) packed[i] = dbgVgaPackCost(uint32_t(i), 1000);
    dbgVgaWorstCosts(packed, emu::kVisibleLines, s);
    TEST_ASSERT_EQUAL(kDbgVgaWorstLines, s.costLines);
    for (int r = 0; r < kDbgVgaWorstLines; r++) TEST_ASSERT_EQUAL(239 - r, s.costLine[r]);
}

void test_vga_busy_bands()
{
    uint8_t busy[emu::kVisibleLines] = {}, seen[emu::kVisibleLines] = {};
    uint8_t band[kDbgVgaBands];
    TEST_ASSERT_EQUAL_UINT32(0, dbgVgaBusyBands(busy, seen, emu::kVisibleLines, band));
    for (uint8_t b : band) TEST_ASSERT_EQUAL_UINT8(kDbgVgaBandNone, b);
    for (int i = 0; i < emu::kVisibleLines; i++) seen[i] = 60;
    for (int i = 88; i < 96; i++) busy[i] = 60;     // band 11 always busy
    for (int i = 96; i < 104; i++) busy[i] = 15;    // band 12 a quarter of the time
    seen[239] = 0;                                  // band 29 drawn less: 7 lines
    busy[238] = 42;
    const uint32_t all = dbgVgaBusyBands(busy, seen, emu::kVisibleLines, band);
    TEST_ASSERT_EQUAL_UINT8(0, band[0]);
    TEST_ASSERT_EQUAL_UINT8(100, band[11]);
    TEST_ASSERT_EQUAL_UINT8(25, band[12]);
    TEST_ASSERT_EQUAL_UINT8(10, band[29]);          // 42 * 100 / 420
    // (480 + 120 + 42) * 100 / (239 * 60)
    TEST_ASSERT_EQUAL_UINT32((480u + 120u + 42u) * 100u / (239u * 60u), all);
}

void test_line_fetch_bytes()
{
    emu::LineState ls{};
    ls.border = true;
    TEST_ASSERT_EQUAL_UINT32(0, dbgLineFetchBytes(ls));
    ls.border = false;
    // gshell: 320x200x4, FF98 80, FF99 35 (wide, res 2, 4 colours): 80 bytes.
    ls.ff98 = 0x80;
    ls.ff99 = 0x35;
    TEST_ASSERT_EQUAL_UINT32(80, dbgLineFetchBytes(ls));
    ls.ff99 = 0x1E;     // 320x16 colours, 160 bytes
    TEST_ASSERT_EQUAL_UINT32(160, dbgLineFetchBytes(ls));
    ls.ff99 = 0x00;     // narrow, res 0: 16 bytes
    TEST_ASSERT_EQUAL_UINT32(16, dbgLineFetchBytes(ls));
    ls.ff9f = 0x81;     // a horizontal offset: the 256-byte window and one more
    TEST_ASSERT_EQUAL_UINT32(257, dbgLineFetchBytes(ls));
    ls.ff9f = 0x80;     // bit 7 alone is not an offset
    TEST_ASSERT_EQUAL_UINT32(16, dbgLineFetchBytes(ls));
    ls.ff9f = 0;
    ls.ff98 = 0x03;     // GIME text
    ls.ff99 = 0x15;     // 80 columns with attributes
    TEST_ASSERT_EQUAL_UINT32(160, dbgLineFetchBytes(ls));
    ls.ff99 = 0x04;     // 40 columns, no attributes
    TEST_ASSERT_EQUAL_UINT32(40, dbgLineFetchBytes(ls));
    ls.ff99 = 0x00;     // 32 columns
    TEST_ASSERT_EQUAL_UINT32(32, dbgLineFetchBytes(ls));
    ls.cocoCompat = true;
    ls.ff9f = 0x40;     // ignored in VDG modes, as render.cpp ignores it
    ls.vdgMode = 0x00;  // VDG text
    TEST_ASSERT_EQUAL_UINT32(32, dbgLineFetchBytes(ls));
    ls.vdgMode = 0xF0;  // PMODE 4 (GM 7)
    TEST_ASSERT_EQUAL_UINT32(32, dbgLineFetchBytes(ls));
    ls.vdgMode = 0x91;  // GM 1, sized, SAM V0 set: 16 bytes
    TEST_ASSERT_EQUAL_UINT32(16, dbgLineFetchBytes(ls));
    ls.vdgMode = 0x90;  // V0 clear: 32
    TEST_ASSERT_EQUAL_UINT32(32, dbgLineFetchBytes(ls));
    ls.vdgMode = 0xA1;  // GM 2, not sized
    TEST_ASSERT_EQUAL_UINT32(32, dbgLineFetchBytes(ls));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_u32);
    RUN_TEST(test_hex);
    RUN_TEST(test_url_form);
    RUN_TEST(test_mem_range);
    RUN_TEST(test_json);
    RUN_TEST(test_slot_basic);
    RUN_TEST(test_slot_two_submitters);
    RUN_TEST(test_slot_cancel_race);
    RUN_TEST(test_pause_holders);
    RUN_TEST(test_hid_table);
    RUN_TEST(test_trace_ring);
    RUN_TEST(test_inject_waits_while_api_paused);
    RUN_TEST(test_becker_event_json);
    RUN_TEST(test_net_event_json);
    RUN_TEST(test_chunk_frame);
    RUN_TEST(test_crc_adler);
    RUN_TEST(test_png);
    RUN_TEST(test_png_sink_failure_is_reported);
    RUN_TEST(test_png_palette_is_only_the_colours_given);
    RUN_TEST(test_form_has_and_args);
    RUN_TEST(test_reg_write);
    RUN_TEST(test_regs_json);
    RUN_TEST(test_cfg_json);
    RUN_TEST(test_send_guard_progress_and_timeouts);
    RUN_TEST(test_send_guard_progress_resets_timeouts);
    RUN_TEST(test_send_guard_error_zero_and_limits);
    RUN_TEST(test_video_json);
    RUN_TEST(test_vga_worst_lines);
    RUN_TEST(test_vga_stats_json);
    RUN_TEST(test_vga_cost_pack_and_worst);
    RUN_TEST(test_vga_busy_bands);
    RUN_TEST(test_line_fetch_bytes);
    return UNITY_END();
}
