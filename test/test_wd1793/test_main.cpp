// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  test/test_wd1793/test_main.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Host tests: the WD1793 floppy controller.
// ============================================================================
#include <unity.h>
#include <cstring>
#include <vector>
#include "emu/jvc.h"
#include "emu/wd1793.h"

using namespace emu;

struct MemBackend : DiskBackend {
    std::vector<uint8_t> d;
    bool ro = false, failRead = false, failWrite = false;
    uint32_t size() const override { return uint32_t(d.size()); }
    bool readAt(uint32_t off, uint8_t* b, uint32_t n) override {
        if (failRead || uint64_t(off) + n > d.size()) return false;
        memcpy(b, &d[off], n);
        return true;
    }
    bool writeAt(uint32_t off, const uint8_t* b, uint32_t n) override {
        if (failWrite || uint64_t(off) + n > d.size()) return false;
        memcpy(&d[off], b, n);
        return true;
    }
    bool readOnly() const override { return ro; }
};

// Finishes every request inside submit().
struct SyncPort : DiskPort {
    DiskImage* imgs[4] = {nullptr, nullptr, nullptr, nullptr};
    bool ok = true, done = false;
    int submits = 0;
    DiskRequest last{};
    bool submit(const DiskRequest& r) override {
        submits++;
        last = r;
        DiskImage* im = imgs[r.drive];
        ok = im && (r.write ? im->writeSector(r.track, r.side, r.sector, r.buf)
                            : im->readSector(r.track, r.side, r.sector, r.buf));
        done = true;
        return true;
    }
    bool poll(bool& o) override {
        if (!done) return false;
        done = false;
        o = ok;
        return true;
    }
};

// Stays pending for `latency` polls, as the FreeRTOS port does. The work happens
// on the poll that reports completion. `refuse`: submits to reject (queue full).
struct AsyncPort : DiskPort {
    DiskImage* imgs[4] = {nullptr, nullptr, nullptr, nullptr};
    int latency = 5, left = 0, refuse = 0, submits = 0, polls = 0;
    bool pending = false;
    DiskRequest cur{};
    bool submit(const DiskRequest& r) override {
        if (refuse > 0) { refuse--; return false; }
        TEST_ASSERT_FALSE_MESSAGE(pending, "submit while a request is in flight");
        submits++;
        cur = r;
        pending = true;
        left = latency;
        return true;
    }
    bool poll(bool& o) override {
        polls++;
        if (!pending) return false;
        if (--left > 0) return false;
        pending = false;
        DiskImage* im = imgs[cur.drive];
        o = im && (cur.write ? im->writeSector(cur.track, cur.side, cur.sector, cur.buf)
                             : im->readSector(cur.track, cur.side, cur.sector, cur.buf));
        return true;
    }
};

enum : uint8_t {
    R_STATUS = 0, R_TRACK = 1, R_SECTOR = 2, R_DATA = 3,
    S_BUSY = 0x01, S_DRQ = 0x02, S_IP = 0x02, S_TR00 = 0x04, S_LOST = 0x04, S_CRC = 0x08,
    S_RNF = 0x10, S_WF = 0x20, S_WP = 0x40, S_NRDY = 0x80,
    L_D0 = 0x01, L_D1 = 0x02, L_D2 = 0x04, L_MOTOR = 0x08, L_DDEN_NMI = 0x20, L_D3_SIDE = 0x40, L_HALT = 0x80,
    L_RUN = L_D0 | L_MOTOR | L_DDEN_NMI,
    C_RESTORE = 0x00, C_SEEK = 0x10, C_READ = 0x80, C_READ_M = 0x90, C_WRITE = 0xA0, C_WRITE_M = 0xB0,
    C_READ_ADDR = 0xC0, C_FI = 0xD0, C_READ_TRACK = 0xE0, C_WRITE_TRACK = 0xF0,
};

static constexpr int kLine = 57;
static constexpr int kOneRev = 178977;

static MemBackend mb, mb2;
static DiskImage img, img2;
static SyncPort port;
static Wd1793* fdc;

static uint8_t patByte(int t, int s, int sec, int i) { return uint8_t(t * 3 + s * 5 + sec * 7 + i); }

static void fillImage(MemBackend& b, int tracks, int sides)
{
    const uint32_t hdr = sides == 2 ? 2 : 0;
    b.d.assign(hdr + uint32_t(tracks) * sides * 18 * 256, 0);
    if (sides == 2) { b.d[0] = 18; b.d[1] = 2; }
    for (int t = 0; t < tracks; t++)
        for (int s = 0; s < sides; s++)
            for (int sec = 1; sec <= 18; sec++)
                for (int i = 0; i < 256; i++)
                    b.d[hdr + ((uint32_t(t) * sides + s) * 18 + (sec - 1)) * 256 + i] = patByte(t, s, sec, i);
}

static void ticks(Wd1793& f, int n) { for (int i = 0; i < n; i++) f.tick(kLine); }

// Runs emulated lines until BUSY falls. Fails if it takes more than maxLines.
static void waitIdle(Wd1793& f, int maxLines = 40000)
{
    for (int i = 0; i < maxLines; i++) {
        if (!f.busy()) return;
        f.tick(kLine);
    }
    TEST_FAIL_MESSAGE("command never finished");
}

static void waitDrq(Wd1793& f, int maxLines = 2000)
{
    for (int i = 0; i < maxLines; i++) {
        if (f.drq()) return;
        f.tick(kLine);
    }
    TEST_FAIL_MESSAGE("no DRQ");
}

void setUp()
{
    mb = MemBackend();
    mb2 = MemBackend();
    fillImage(mb, 35, 1);
    TEST_ASSERT_TRUE(img.mount(&mb));
    port = SyncPort();
    port.imgs[0] = &img;
    fdc = new Wd1793(port);
    fdc->setDrive(0, &img);
    waitIdle(*fdc);                     // the restore a WD1773 does out of reset
    fdc->read(R_STATUS);
    fdc->writeLatch(L_RUN);
}
void tearDown() { delete fdc; }

static void seekTo(Wd1793& f, uint8_t t)
{
    f.write(R_DATA, t);
    f.write(R_STATUS, C_SEEK);
    waitIdle(f);
    f.read(R_STATUS);
}

// --- brief list ------------------------------------------------------------

void test_restore_track0()
{
    seekTo(*fdc, 5);
    TEST_ASSERT_EQUAL_UINT8(5, fdc->read(R_TRACK));
    TEST_ASSERT_BITS_LOW(S_TR00, fdc->read(R_STATUS));

    fdc->write(R_STATUS, C_RESTORE);
    TEST_ASSERT_BITS_HIGH(S_BUSY, fdc->read(R_STATUS));
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(0, fdc->read(R_TRACK));
    TEST_ASSERT_TRUE(fdc->intrq());
    uint8_t st = fdc->read(R_STATUS);
    TEST_ASSERT_BITS_HIGH(S_TR00, st);
    TEST_ASSERT_BITS_LOW(S_BUSY, st);
}

void test_seek_sets_track()
{
    seekTo(*fdc, 17);
    TEST_ASSERT_EQUAL_UINT8(17, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(17, fdc->headCylinder(0));
    seekTo(*fdc, 3);
    TEST_ASSERT_EQUAL_UINT8(3, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(3, fdc->headCylinder(0));
}

void test_read_sector_drq_256_bytes()
{
    seekTo(*fdc, 4);
    fdc->write(R_SECTOR, 9);
    fdc->write(R_STATUS, C_READ);
    TEST_ASSERT_BITS_HIGH(S_BUSY, fdc->read(R_STATUS));
    TEST_ASSERT_FALSE(fdc->drq());
    waitDrq(*fdc);
    for (int i = 0; i < 256; i++) {
        TEST_ASSERT_TRUE(fdc->drq());
        TEST_ASSERT_BITS_HIGH(S_DRQ | S_BUSY, fdc->read(R_STATUS));
        TEST_ASSERT_EQUAL_UINT8(patByte(4, 0, 9, i), fdc->read(R_DATA));
    }
    TEST_ASSERT_FALSE(fdc->drq());
    TEST_ASSERT_TRUE(fdc->busy());      // two CRC bytes to go
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS));
    TEST_ASSERT_EQUAL_UINT8(9, fdc->read(R_SECTOR));    // only `m` advances it
}

void test_multi_sector_read()
{
    seekTo(*fdc, 2);
    fdc->write(R_SECTOR, 16);
    fdc->write(R_STATUS, C_READ_M);
    for (int sec = 16; sec <= 18; sec++) {
        waitDrq(*fdc);
        TEST_ASSERT_EQUAL_UINT8(sec, fdc->read(R_SECTOR));
        for (int i = 0; i < 256; i++) {
            TEST_ASSERT_TRUE(fdc->drq());
            TEST_ASSERT_EQUAL_UINT8(patByte(2, 0, sec, i), fdc->read(R_DATA));
        }
        TEST_ASSERT_FALSE(fdc->intrq());    // no INTRQ between sectors
        TEST_ASSERT_TRUE(fdc->busy());
    }
    // MAME read_sector_continue: `m` runs until sector 19 is not found.
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(19, fdc->read(R_SECTOR));
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
}

void test_write_sector_roundtrip()
{
    seekTo(*fdc, 6);
    fdc->write(R_SECTOR, 3);
    fdc->write(R_STATUS, C_WRITE);
    waitDrq(*fdc);
    for (int i = 0; i < 256; i++) {
        TEST_ASSERT_TRUE(fdc->drq());
        fdc->write(R_DATA, uint8_t(0xA5 ^ i));
    }
    TEST_ASSERT_FALSE(fdc->drq());
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(port.last.write);
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS));

    fdc->write(R_STATUS, C_READ);
    waitDrq(*fdc);
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_UINT8(uint8_t(0xA5 ^ i), fdc->read(R_DATA));
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS));
}

void test_write_protect_status()
{
    mb.ro = true;
    const std::vector<uint8_t> before = mb.d;
    const int submits = port.submits;
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_WRITE);
    TEST_ASSERT_BITS_HIGH(S_BUSY, fdc->read(R_STATUS));
    TEST_ASSERT_FALSE(fdc->drq());
    waitIdle(*fdc);
    TEST_ASSERT_FALSE(fdc->drq());
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_BITS_HIGH(S_WP, fdc->read(R_STATUS));
    TEST_ASSERT_EQUAL(submits, port.submits);
    TEST_ASSERT_TRUE(before == mb.d);
    // The sensor shows in a Type I status too.
    fdc->write(R_STATUS, C_RESTORE);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_WP, fdc->read(R_STATUS));
}

void test_backend_write_failure_sets_fault()
{
    mb.failWrite = true;
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_WRITE);
    waitDrq(*fdc);
    for (int i = 0; i < 256; i++) fdc->write(R_DATA, 0x11);
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    uint8_t st = fdc->read(R_STATUS);
    TEST_ASSERT_BITS_HIGH(S_WF, st);
    TEST_ASSERT_BITS_LOW(S_BUSY, st);
}

void test_backend_read_failure_sets_rnf()
{
    mb.failRead = true;
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitIdle(*fdc);
    TEST_ASSERT_FALSE(fdc->drq());
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
}

void test_rnf_on_bad_sector()
{
    fdc->write(R_SECTOR, 19);
    fdc->write(R_STATUS, C_READ);
    const int submits = port.submits;
    // MAME: five index pulses go by before it gives up.
    ticks(*fdc, 3 * kOneRev / kLine);
    TEST_ASSERT_TRUE(fdc->busy());
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
    TEST_ASSERT_EQUAL(submits, port.submits);
}

// Builds the track DSKINI does: disk11.rom $D6xx. Writes it through DRQ.
static void writeDskiniTrack(Wd1793& f, uint8_t track, uint8_t fill)
{
    auto put = [&](uint8_t v, int n) {
        for (int i = 0; i < n; i++) {
            if (!f.busy()) return;
            waitDrq(f);
            f.write(R_DATA, v);
        }
    };
    put(0x4E, 54);
    static const uint8_t order[18] = {1, 12, 5, 16, 9, 2, 13, 6, 17, 10, 3, 14, 7, 18, 11, 4, 15, 8};
    for (int s = 0; s < 18; s++) {
        put(0x00, 9);
        put(0xF5, 3);
        put(0xFE, 1);
        put(track, 1);
        put(0x00, 1);
        put(order[s], 1);
        put(0x01, 1);
        put(0xF7, 1);
        put(0x4E, 22);
        put(0x00, 12);
        put(0xF5, 3);
        put(0xFB, 1);
        put(fill, 256);
        put(0xF7, 1);
        put(0x4E, 24);
    }
    // DSKINI keeps writing gap until INTRQ.
    for (int i = 0; i < 2000 && f.busy() && !f.intrq(); i++) {
        if (f.drq()) f.write(R_DATA, 0x4E);
        else f.tick(kLine);
    }
}

void test_write_track_parses_18_sectors()
{
    seekTo(*fdc, 12);
    const int submitsBefore = port.submits;
    fdc->write(R_STATUS, C_WRITE_TRACK);
    writeDskiniTrack(*fdc, 12, 0xFF);
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS) & (S_WP | S_LOST | S_WF | S_BUSY));
    TEST_ASSERT_EQUAL(18, port.submits - submitsBefore);
    for (int sec = 1; sec <= 18; sec++) {
        const uint32_t off = (12u * 18 + (sec - 1)) * 256;
        for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(0xFF, mb.d[off + i]);
    }
    // Neighbouring tracks are untouched.
    TEST_ASSERT_EQUAL_HEX8(patByte(11, 0, 18, 255), mb.d[(11u * 18 + 17) * 256 + 255]);
    TEST_ASSERT_EQUAL_HEX8(patByte(13, 0, 1, 0), mb.d[13u * 18 * 256]);
}

void test_write_track_write_protected()
{
    mb.ro = true;
    fdc->write(R_STATUS, C_WRITE_TRACK);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_WP, fdc->read(R_STATUS));
}

void test_force_interrupt()
{
    // Mid transfer: stops at once, DRQ falls, Type II status stays selected.
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitDrq(*fdc);
    for (int i = 0; i < 10; i++) fdc->read(R_DATA);
    fdc->write(R_STATUS, C_FI);
    TEST_ASSERT_FALSE(fdc->busy());
    TEST_ASSERT_FALSE(fdc->drq());
    TEST_ASSERT_FALSE(fdc->intrq());    // $D0: terminate without interrupt
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS));
    ticks(*fdc, 100);
    TEST_ASSERT_FALSE(fdc->intrq());

    // Idle: selects the Type I status bits.
    fdc->write(R_STATUS, C_FI);
    TEST_ASSERT_BITS_HIGH(S_TR00, fdc->read(R_STATUS));
}

void test_force_interrupt_immediate()
{
    fdc->write(R_STATUS, C_FI | 0x08);
    TEST_ASSERT_TRUE(fdc->intrq());
    fdc->read(R_STATUS);                // $D8: a status read does not clear it
    TEST_ASSERT_TRUE(fdc->intrq());
    fdc->write(R_STATUS, C_FI);         // a command write does
    TEST_ASSERT_FALSE(fdc->intrq());
}

void test_force_interrupt_on_index()
{
    fdc->write(R_STATUS, C_FI | 0x04);
    TEST_ASSERT_FALSE(fdc->intrq());
    ticks(*fdc, kOneRev / kLine + 2);
    TEST_ASSERT_TRUE(fdc->intrq());
}

void test_nmi_after_completion_when_latch_bit5()
{
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    TEST_ASSERT_FALSE(fdc->nmi());
    waitDrq(*fdc);
    for (int i = 0; i < 256; i++) fdc->read(R_DATA);
    TEST_ASSERT_FALSE(fdc->nmi());
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_TRUE(fdc->nmi());
    fdc->read(R_STATUS);                // clears INTRQ
    TEST_ASSERT_FALSE(fdc->nmi());
}

void test_no_nmi_with_latch_bit5_clear_until_set()
{
    fdc->writeLatch(L_D0 | L_MOTOR);    // single density; a Type I does not care
    fdc->write(R_STATUS, C_RESTORE);
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_FALSE(fdc->nmi());
    fdc->writeLatch(L_RUN);             // coco_fdc.cpp update_lines on every write
    TEST_ASSERT_TRUE(fdc->nmi());
}

void test_halt_while_waiting_for_drq()
{
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    TEST_ASSERT_FALSE(fdc->halt());     // bit 7 clear: DRQ low does not halt
    fdc->writeLatch(L_RUN | L_HALT);
    TEST_ASSERT_TRUE(fdc->halt());
    waitDrq(*fdc);
    TEST_ASSERT_FALSE(fdc->halt());
    for (int i = 0; i < 255; i++) {
        fdc->read(R_DATA);
        TEST_ASSERT_FALSE(fdc->halt());
    }
    fdc->read(R_DATA);                  // the last byte: DRQ falls, CPU held
    TEST_ASSERT_TRUE(fdc->halt());
    TEST_ASSERT_FALSE(fdc->nmi());
    waitIdle(*fdc);
    // coco_fdc.cpp update_lines: INTRQ clears the enable and releases the CPU.
    TEST_ASSERT_FALSE(fdc->halt());
    TEST_ASSERT_TRUE(fdc->nmi());
    TEST_ASSERT_BITS_LOW(L_HALT, fdc->latch());
}

// --- latch: coco_fdc.cpp dskreg_w -------------------------------------------

void test_halt_enable_refused_while_intrq_up()
{
    fdc->write(R_STATUS, C_RESTORE);
    waitIdle(*fdc);
    fdc->writeLatch(L_RUN | L_HALT);
    TEST_ASSERT_BITS_LOW(L_HALT, fdc->latch());
    TEST_ASSERT_FALSE(fdc->halt());
}

void test_data_read_keeps_halt_enable()
{
    // The header comment of coco_fdc.cpp says a read clears it. The code does not.
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitDrq(*fdc);
    fdc->writeLatch(L_RUN | L_HALT);
    fdc->read(R_DATA);
    TEST_ASSERT_BITS_HIGH(L_HALT, fdc->latch());
}

void test_drive_select_priority()
{
    fdc->writeLatch(L_D0 | L_D1 | L_D2 | L_MOTOR);
    TEST_ASSERT_EQUAL(2, fdc->selectedDrive());
    fdc->writeLatch(L_D0 | L_D1 | L_MOTOR);
    TEST_ASSERT_EQUAL(1, fdc->selectedDrive());
    fdc->writeLatch(L_D0 | L_MOTOR);
    TEST_ASSERT_EQUAL(0, fdc->selectedDrive());
    fdc->writeLatch(L_D3_SIDE | L_MOTOR);
    TEST_ASSERT_EQUAL(3, fdc->selectedDrive());
    TEST_ASSERT_EQUAL(0, fdc->selectedSide());  // DS3 alone is drive 3
    fdc->writeLatch(L_D3_SIDE | L_D1 | L_MOTOR);
    TEST_ASSERT_EQUAL(1, fdc->selectedDrive());
    TEST_ASSERT_EQUAL(1, fdc->selectedSide());  // with another select it is side 1
    fdc->writeLatch(L_MOTOR);
    TEST_ASSERT_EQUAL(0, fdc->selectedDrive());
}

void test_side_select_reads_second_side()
{
    fillImage(mb2, 40, 2);
    TEST_ASSERT_TRUE(img2.mount(&mb2));
    port.imgs[1] = &img2;
    fdc->setDrive(1, &img2);
    fdc->writeLatch(L_D1 | L_MOTOR | L_DDEN_NMI);
    fdc->write(R_STATUS, C_RESTORE);
    waitIdle(*fdc);
    seekTo(*fdc, 7);

    fdc->writeLatch(L_D1 | L_D3_SIDE | L_MOTOR | L_DDEN_NMI);
    fdc->write(R_SECTOR, 2);
    fdc->write(R_STATUS, C_READ);
    waitDrq(*fdc);
    TEST_ASSERT_EQUAL_UINT8(1, port.last.drive);
    TEST_ASSERT_EQUAL_UINT8(1, port.last.side);
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_UINT8(patByte(7, 1, 2, i), fdc->read(R_DATA));
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS));

    fdc->writeLatch(L_D1 | L_MOTOR | L_DDEN_NMI);
    fdc->write(R_STATUS, C_READ);
    waitDrq(*fdc);
    TEST_ASSERT_EQUAL_UINT8(patByte(7, 0, 2, 0), fdc->read(R_DATA));
    fdc->write(R_STATUS, C_FI);
}

void test_side_one_of_single_sided_image_is_rnf()
{
    fdc->writeLatch(L_D0 | L_D3_SIDE | L_MOTOR | L_DDEN_NMI);
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
}

void test_side_compare_flag()
{
    fillImage(mb2, 40, 2);
    TEST_ASSERT_TRUE(img2.mount(&mb2));
    port.imgs[0] = &img2;
    fdc->setDrive(0, &img2);
    fdc->writeLatch(L_D0 | L_D3_SIDE | L_MOTOR | L_DDEN_NMI);
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ | 0x02);    // compare, expects side 0: head is on 1
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
    fdc->write(R_STATUS, C_READ | 0x02 | 0x08);
    waitDrq(*fdc);
    TEST_ASSERT_EQUAL_UINT8(patByte(0, 1, 1, 0), fdc->read(R_DATA));
    fdc->write(R_STATUS, C_FI);
}

void test_single_density_finds_nothing()
{
    fdc->writeLatch(L_D0 | L_MOTOR);    // bit 5 clear: FM, the image is MFM
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
}

void test_motor_off_no_rotation_no_rnf()
{
    fdc->writeLatch(L_D0 | L_DDEN_NMI);
    fdc->write(R_SECTOR, 19);
    fdc->write(R_STATUS, C_READ);
    ticks(*fdc, 10 * kOneRev / kLine);
    TEST_ASSERT_TRUE(fdc->busy());      // no index pulses, never gives up
    fdc->writeLatch(L_RUN);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
}

void test_no_disk_stays_busy_until_force_interrupt()
{
    fdc->setDrive(0, nullptr);
    port.imgs[0] = nullptr;
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    ticks(*fdc, 10 * kOneRev / kLine);
    uint8_t st = fdc->read(R_STATUS);
    TEST_ASSERT_BITS_HIGH(S_BUSY, st);
    TEST_ASSERT_BITS_LOW(S_NRDY, st);   // coco_fdc.cpp set_force_ready(true)
    TEST_ASSERT_EQUAL(0, port.submits);
    fdc->write(R_STATUS, C_FI);
    TEST_ASSERT_FALSE(fdc->busy());
}

// --- status bits -----------------------------------------------------------

void test_status_type1_index_pulse_only_with_motor_and_disk()
{
    fdc->write(R_STATUS, C_FI);
    bool saw = false, sawLow = false;
    for (int i = 0; i < 2 * kOneRev / kLine; i++) {
        fdc->tick(kLine);
        if (fdc->read(R_STATUS) & S_IP) saw = true; else sawLow = true;
    }
    TEST_ASSERT_TRUE(saw);
    TEST_ASSERT_TRUE(sawLow);

    fdc->writeLatch(L_D0 | L_DDEN_NMI);
    for (int i = 0; i < 2 * kOneRev / kLine; i++) {
        fdc->tick(kLine);
        TEST_ASSERT_BITS_LOW(S_IP, fdc->read(R_STATUS));
    }
}

void test_status_never_not_ready()
{
    TEST_ASSERT_BITS_LOW(S_NRDY, fdc->read(R_STATUS));
    fdc->writeLatch(L_D2 | L_MOTOR);    // empty drive
    TEST_ASSERT_BITS_LOW(S_NRDY, fdc->read(R_STATUS));
    fdc->writeLatch(0);
    TEST_ASSERT_BITS_LOW(S_NRDY, fdc->read(R_STATUS));
}

void test_status_read_clears_intrq()
{
    fdc->write(R_STATUS, C_RESTORE);
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    fdc->read(R_STATUS);
    TEST_ASSERT_FALSE(fdc->intrq());
}

void test_type2_status_keeps_lost_bit_not_tr00()
{
    // Unread DRQ: Lost Data, and bit 2 means Lost Data, not track 0.
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_FALSE(fdc->drq());
    TEST_ASSERT_BITS_HIGH(S_LOST, fdc->read(R_STATUS));
    // and a Type I after it clears it, reporting TR00 in the same bit.
    seekTo(*fdc, 1);
    TEST_ASSERT_BITS_LOW(S_TR00, fdc->read(R_STATUS));
}

// --- Type I ----------------------------------------------------------------

void test_step_in_out_update_flag()
{
    fdc->write(R_STATUS, 0x50);         // step in, update
    waitIdle(*fdc);
    fdc->write(R_STATUS, 0x50);
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(2, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(2, fdc->headCylinder(0));

    fdc->write(R_STATUS, 0x40);         // step in, no update: head only
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(2, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(3, fdc->headCylinder(0));

    fdc->write(R_STATUS, 0x20);         // step: same direction as last
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(4, fdc->headCylinder(0));

    fdc->write(R_STATUS, 0x70);         // step out, update
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(1, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(3, fdc->headCylinder(0));
}

void test_step_stops_at_cylinder_zero()
{
    fdc->write(R_STATUS, 0x60);
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(0, fdc->headCylinder(0));
}

void test_track_register_must_match_head()
{
    seekTo(*fdc, 10);
    fdc->write(R_TRACK, 11);            // register says 11, head is on 10
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
}

void test_each_drive_keeps_its_head()
{
    fillImage(mb2, 35, 1);
    TEST_ASSERT_TRUE(img2.mount(&mb2));
    port.imgs[1] = &img2;
    fdc->setDrive(1, &img2);
    seekTo(*fdc, 9);
    fdc->writeLatch(L_D1 | L_MOTOR | L_DDEN_NMI);
    TEST_ASSERT_EQUAL_UINT8(0, fdc->headCylinder(1));
    fdc->write(R_TRACK, 0);             // what Disk BASIC does on a drive change
    seekTo(*fdc, 4);
    TEST_ASSERT_EQUAL_UINT8(9, fdc->headCylinder(0));
    TEST_ASSERT_EQUAL_UINT8(4, fdc->headCylinder(1));
}

void test_empty_slot_has_no_track0_sensor()
{
    fdc->writeLatch(L_D2 | L_MOTOR | L_DDEN_NMI);
    fdc->write(R_STATUS, C_RESTORE);
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(0, fdc->read(R_TRACK));
    TEST_ASSERT_BITS_LOW(S_TR00, fdc->read(R_STATUS));
    fdc->writeLatch(L_D1 | L_MOTOR | L_DDEN_NMI);       // drive 1: fitted, no disk
    TEST_ASSERT_BITS_HIGH(S_TR00, fdc->read(R_STATUS));
}

void test_seek_verify()
{
    fdc->write(R_DATA, 5);
    fdc->write(R_STATUS, C_SEEK | 0x04);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_LOW(S_RNF, fdc->read(R_STATUS));

    // Past the end of the image: nothing there to verify.
    fdc->write(R_DATA, 37);
    fdc->write(R_STATUS, C_SEEK | 0x04);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
    TEST_ASSERT_EQUAL_UINT8(37, fdc->read(R_TRACK));
}

void test_seek_clamps_head_at_drive_limit()
{
    fdc->write(R_DATA, 60);
    fdc->write(R_STATUS, C_SEEK);
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(60, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(41, fdc->headCylinder(0));  // FLOPPY_525_DD: 42 tracks
}

void test_reset_restores_and_clears_latch()
{
    seekTo(*fdc, 9);
    fdc->writeLatch(L_RUN | L_HALT);
    fdc->reset();
    TEST_ASSERT_EQUAL_HEX8(0, fdc->latch());
    TEST_ASSERT_FALSE(fdc->halt());
    TEST_ASSERT_FALSE(fdc->nmi());
    TEST_ASSERT_EQUAL_UINT8(1, fdc->read(R_SECTOR));
    TEST_ASSERT_TRUE(fdc->busy());      // WD1773: restore out of reset
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(0, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_UINT8(0, fdc->headCylinder(0));
}

// --- Type II / III ---------------------------------------------------------

void test_multi_sector_write()
{
    seekTo(*fdc, 8);
    fdc->write(R_SECTOR, 17);
    fdc->write(R_STATUS, C_WRITE_M);
    for (int sec = 17; sec <= 18; sec++) {
        waitDrq(*fdc);
        for (int i = 0; i < 256; i++) fdc->write(R_DATA, uint8_t(sec + i));
    }
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_RNF, fdc->read(R_STATUS));
    TEST_ASSERT_EQUAL_UINT8(19, fdc->read(R_SECTOR));
    TEST_ASSERT_EQUAL_HEX8(17, mb.d[(8u * 18 + 16) * 256]);
    TEST_ASSERT_EQUAL_HEX8(uint8_t(18 + 255), mb.d[(8u * 18 + 17) * 256 + 255]);
}

void test_write_unserviced_first_byte_is_lost_nothing_written()
{
    const std::vector<uint8_t> before = mb.d;
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_WRITE);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_LOST, fdc->read(R_STATUS));
    TEST_ASSERT_TRUE(before == mb.d);
}

void test_write_stalled_midway_pads_with_zero()
{
    fdc->write(R_SECTOR, 2);
    fdc->write(R_STATUS, C_WRITE);
    waitDrq(*fdc);
    for (int i = 0; i < 100; i++) fdc->write(R_DATA, 0x77);
    waitIdle(*fdc);
    TEST_ASSERT_BITS_HIGH(S_LOST, fdc->read(R_STATUS));
    TEST_ASSERT_EQUAL_HEX8(0x77, mb.d[256 + 99]);
    TEST_ASSERT_EQUAL_HEX8(0x00, mb.d[256 + 100]);
}

void test_data_register_without_drq_does_not_transfer()
{
    fdc->write(R_DATA, 0x5A);
    TEST_ASSERT_EQUAL_HEX8(0x5A, fdc->read(R_DATA));
    TEST_ASSERT_EQUAL_HEX8(0x5A, fdc->read(R_DATA));
    TEST_ASSERT_FALSE(fdc->drq());
}

void test_read_address_returns_id_bytes()
{
    seekTo(*fdc, 21);
    fdc->write(R_STATUS, C_READ_ADDR);
    uint8_t id[6];
    for (int i = 0; i < 6; i++) {
        waitDrq(*fdc);
        id[i] = fdc->read(R_DATA);
    }
    TEST_ASSERT_EQUAL_UINT8(21, id[0]);
    TEST_ASSERT_EQUAL_UINT8(0, id[1]);
    TEST_ASSERT_TRUE(id[2] >= 1 && id[2] <= 18);
    TEST_ASSERT_EQUAL_UINT8(1, id[3]);
    // CRC-CCITT over A1 A1 A1 FE + the four ID bytes, with its $FFFF preset.
    uint16_t crc = 0xFFFF;
    const uint8_t all[8] = {0xA1, 0xA1, 0xA1, 0xFE, id[0], id[1], id[2], id[3]};
    for (uint8_t b : all) {
        crc ^= uint16_t(b) << 8;
        for (int k = 0; k < 8; k++) crc = uint16_t(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    TEST_ASSERT_EQUAL_HEX16(crc, uint16_t((id[4] << 8) | id[5]));
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_EQUAL_UINT8(21, fdc->read(R_SECTOR));   // wd_fdc.cpp: first byte lands in SR
    TEST_ASSERT_EQUAL_UINT8(21, fdc->read(R_TRACK));
    TEST_ASSERT_EQUAL_HEX8(0x00, fdc->read(R_STATUS));
}

void test_read_address_ids_advance()
{
    uint8_t a = 0, b = 0;
    fdc->write(R_STATUS, C_READ_ADDR);
    for (int i = 0; i < 6; i++) { waitDrq(*fdc); uint8_t v = fdc->read(R_DATA); if (i == 2) a = v; }
    waitIdle(*fdc);
    fdc->read(R_STATUS);
    fdc->write(R_STATUS, C_READ_ADDR);
    for (int i = 0; i < 6; i++) { waitDrq(*fdc); uint8_t v = fdc->read(R_DATA); if (i == 2) b = v; }
    waitIdle(*fdc);
    TEST_ASSERT_NOT_EQUAL(a, b);
}

void test_read_address_unread_finishes_lost()
{
    // Disk BASIC's DSKINI probes with $C0 and never reads the data register.
    fdc->write(R_STATUS, C_READ_ADDR);
    waitIdle(*fdc, 100);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_BITS_LOW(S_RNF, fdc->read(R_STATUS));
}

void test_read_track_ends_after_a_revolution_without_data()
{
    fdc->write(R_STATUS, C_READ_TRACK);
    TEST_ASSERT_TRUE(fdc->busy());
    waitIdle(*fdc);
    TEST_ASSERT_TRUE(fdc->intrq());
    TEST_ASSERT_FALSE(fdc->drq());
}

void test_command_during_transfer_is_deferred()
{
    // wd_fdc.cpp do_cmd_w: runs when the live command is done.
    fdc->write(R_SECTOR, 1);
    fdc->write(R_STATUS, C_READ);
    waitDrq(*fdc);
    fdc->read(R_DATA);
    fdc->write(R_DATA, 3);
    fdc->write(R_STATUS, C_SEEK);
    TEST_ASSERT_FALSE(fdc->drq());
    TEST_ASSERT_TRUE(fdc->busy());
    waitIdle(*fdc);
    TEST_ASSERT_EQUAL_UINT8(3, fdc->read(R_TRACK));
}

// --- the asynchronous path -------------------------------------------------

struct AsyncRig {
    AsyncPort ap;
    Wd1793 f;
    AsyncRig() : f(ap) {
        ap.imgs[0] = &img;
        f.setDrive(0, &img);
        waitIdle(f);
        f.read(R_STATUS);
        f.writeLatch(L_RUN);
    }
};

void test_async_read_pending_is_busy_no_drq_cpu_held()
{
    AsyncRig r;
    r.ap.latency = 40;
    r.f.write(R_SECTOR, 3);
    r.f.write(R_STATUS, C_READ);
    r.f.writeLatch(L_RUN | L_HALT);
    while (!r.ap.pending) r.f.tick(kLine);

    for (int i = 0; i < 30; i++) {
        r.f.tick(kLine);
        const uint8_t st = r.f.read(R_STATUS);
        TEST_ASSERT_BITS_HIGH(S_BUSY, st);
        TEST_ASSERT_BITS_LOW(S_DRQ, st);
        TEST_ASSERT_TRUE(r.f.halt());
        TEST_ASSERT_FALSE(r.f.intrq());
        TEST_ASSERT_FALSE(r.f.nmi());
    }
    waitDrq(r.f);
    TEST_ASSERT_FALSE(r.f.halt());
    TEST_ASSERT_EQUAL(1, r.ap.submits);
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_UINT8(patByte(0, 0, 3, i), r.f.read(R_DATA));
    TEST_ASSERT_TRUE(r.f.halt());
    waitIdle(r.f);
    TEST_ASSERT_FALSE(r.f.halt());
    TEST_ASSERT_TRUE(r.f.nmi());
}

void test_async_write_pending_is_busy_no_drq()
{
    AsyncRig r;
    r.ap.latency = 10;
    r.f.write(R_SECTOR, 1);
    r.f.write(R_STATUS, C_WRITE);
    waitDrq(r.f);
    r.f.writeLatch(L_RUN | L_HALT);
    for (int i = 0; i < 256; i++) r.f.write(R_DATA, 0x3C);
    TEST_ASSERT_TRUE(r.f.halt());
    TEST_ASSERT_TRUE(r.ap.pending);
    r.f.tick(kLine);
    TEST_ASSERT_BITS_HIGH(S_BUSY, r.f.read(R_STATUS));
    TEST_ASSERT_FALSE(r.f.intrq());
    waitIdle(r.f);
    TEST_ASSERT_FALSE(r.f.halt());
    TEST_ASSERT_EQUAL_HEX8(0x3C, mb.d[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, r.f.read(R_STATUS));
}

void test_async_write_failure_sets_fault()
{
    AsyncRig r;
    mb.failWrite = true;
    r.f.write(R_SECTOR, 1);
    r.f.write(R_STATUS, C_WRITE);
    waitDrq(r.f);
    for (int i = 0; i < 256; i++) r.f.write(R_DATA, 0x3C);
    waitIdle(r.f);
    TEST_ASSERT_BITS_HIGH(S_WF, r.f.read(R_STATUS));
}

void test_async_submit_refused_is_retried()
{
    AsyncRig r;
    r.ap.refuse = 5;
    r.f.write(R_SECTOR, 1);
    r.f.write(R_STATUS, C_READ);
    for (int i = 0; i < 4; i++) r.f.tick(kLine);
    TEST_ASSERT_TRUE(r.f.busy());
    waitDrq(r.f);
    TEST_ASSERT_EQUAL(1, r.ap.submits);
    TEST_ASSERT_EQUAL_UINT8(patByte(0, 0, 1, 0), r.f.read(R_DATA));
    r.f.write(R_STATUS, C_FI);
}

void test_async_force_interrupt_while_pending()
{
    AsyncRig r;
    r.ap.latency = 1000;
    r.f.write(R_SECTOR, 5);
    r.f.write(R_STATUS, C_READ);
    while (!r.ap.pending) r.f.tick(kLine);

    r.f.write(R_STATUS, C_FI | 0x08);
    TEST_ASSERT_FALSE(r.f.busy());
    TEST_ASSERT_TRUE(r.f.intrq());

    // The buffer still belongs to the port. The next command waits its turn,
    // staying BUSY; AsyncPort's assertion catches a second submit.
    r.f.write(R_SECTOR, 7);
    r.f.write(R_STATUS, C_READ);
    for (int i = 0; i < 50; i++) r.f.tick(kLine);
    TEST_ASSERT_TRUE(r.f.busy());
    TEST_ASSERT_FALSE(r.f.drq());
    TEST_ASSERT_EQUAL(1, r.ap.submits);

    r.ap.left = 1;                      // the old request lands
    waitDrq(r.f);
    TEST_ASSERT_EQUAL(2, r.ap.submits);
    TEST_ASSERT_EQUAL_UINT8(7, r.ap.cur.sector);
    TEST_ASSERT_EQUAL_UINT8(patByte(0, 0, 7, 0), r.f.read(R_DATA));
    r.f.write(R_STATUS, C_FI);
}

// A reset with a request in flight: the old answer must not land in the fresh state, and
// the buffer stays the port's until it has answered, even for a command after the reset.
void test_async_reset_while_pending_drops_the_answer()
{
    AsyncPort ap;
    ap.imgs[0] = &img;
    ap.latency = 1000;
    Wd1793 f(ap);
    f.setDrive(0, &img);
    waitIdle(f);
    f.read(R_STATUS);
    f.writeLatch(L_RUN);
    f.write(R_SECTOR, 1);
    f.write(R_STATUS, C_READ);
    for (int i = 0; i < 200 && !ap.pending; i++) f.tick(kLine);
    TEST_ASSERT_TRUE(ap.pending);
    uint8_t* const portBuf = ap.cur.buf;
    const int submits = ap.submits;

    f.reset();
    waitIdle(f);                        // the restore needs no buffer
    f.read(R_STATUS);
    TEST_ASSERT_FALSE(f.drq());
    TEST_ASSERT_FALSE(f.intrq());
    TEST_ASSERT_TRUE(ap.pending);

    f.writeLatch(L_RUN);
    f.write(R_SECTOR, 2);
    f.write(R_STATUS, C_READ);
    ticks(f, 200);
    TEST_ASSERT_EQUAL(submits, ap.submits);
    TEST_ASSERT_FALSE(f.drq());

    // The old request ends, its data seen by no one, and only then does the new one start.
    ap.latency = 1;
    waitDrq(f, 2000);
    TEST_ASSERT_EQUAL(submits + 1, ap.submits);
    TEST_ASSERT_EQUAL_PTR(portBuf, ap.cur.buf);
    TEST_ASSERT_EQUAL(2, ap.cur.sector);
    for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_HEX8(patByte(0, 0, 2, i), f.read(R_DATA));
    waitIdle(f);
    TEST_ASSERT_EQUAL_HEX8(0, f.read(R_STATUS) & (S_LOST | S_RNF));
}

void test_async_late_completion_after_abort_changes_nothing()
{
    AsyncRig r;
    r.ap.latency = 20;
    r.f.write(R_SECTOR, 5);
    r.f.write(R_STATUS, C_READ);
    while (!r.ap.pending) r.f.tick(kLine);
    r.f.write(R_STATUS, C_FI);
    TEST_ASSERT_FALSE(r.f.intrq());
    r.ap.left = 1;
    ticks(r.f, 40);
    TEST_ASSERT_FALSE(r.f.busy());
    TEST_ASSERT_FALSE(r.f.drq());
    TEST_ASSERT_FALSE(r.f.intrq());
    TEST_ASSERT_EQUAL_HEX8(0x00, r.f.read(R_STATUS) & (S_RNF | S_WF | S_BUSY));
}

void test_async_multi_sector_each_pending()
{
    AsyncRig r;
    r.ap.latency = 6;
    r.f.write(R_SECTOR, 1);
    r.f.write(R_STATUS, C_READ_M);
    r.f.writeLatch(L_RUN | L_HALT);
    for (int sec = 1; sec <= 2; sec++) {
        waitDrq(r.f);
        for (int i = 0; i < 256; i++) TEST_ASSERT_EQUAL_UINT8(patByte(0, 0, sec, i), r.f.read(R_DATA));
        TEST_ASSERT_TRUE(r.f.halt());   // held between sectors, no NMI
        TEST_ASSERT_FALSE(r.f.nmi());
    }
    TEST_ASSERT_EQUAL_UINT8(2, r.ap.submits);
    waitDrq(r.f);
    r.f.write(R_STATUS, C_FI);
    TEST_ASSERT_FALSE(r.f.busy());
}

void test_async_write_track_holds_during_each_sector()
{
    AsyncRig r;
    r.ap.latency = 4;
    seekTo(r.f, 3);
    r.f.write(R_STATUS, C_WRITE_TRACK);
    writeDskiniTrack(r.f, 3, 0xE5);
    waitIdle(r.f);
    TEST_ASSERT_EQUAL(18, r.ap.submits);
    for (int sec = 1; sec <= 18; sec++)
        TEST_ASSERT_EQUAL_HEX8(0xE5, mb.d[(3u * 18 + (sec - 1)) * 256 + 77]);
    TEST_ASSERT_EQUAL_HEX8(0x00, r.f.read(R_STATUS) & (S_WF | S_WP | S_LOST));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_restore_track0);
    RUN_TEST(test_seek_sets_track);
    RUN_TEST(test_read_sector_drq_256_bytes);
    RUN_TEST(test_multi_sector_read);
    RUN_TEST(test_write_sector_roundtrip);
    RUN_TEST(test_write_protect_status);
    RUN_TEST(test_backend_write_failure_sets_fault);
    RUN_TEST(test_backend_read_failure_sets_rnf);
    RUN_TEST(test_rnf_on_bad_sector);
    RUN_TEST(test_write_track_parses_18_sectors);
    RUN_TEST(test_write_track_write_protected);
    RUN_TEST(test_force_interrupt);
    RUN_TEST(test_force_interrupt_immediate);
    RUN_TEST(test_force_interrupt_on_index);
    RUN_TEST(test_nmi_after_completion_when_latch_bit5);
    RUN_TEST(test_no_nmi_with_latch_bit5_clear_until_set);
    RUN_TEST(test_halt_while_waiting_for_drq);
    RUN_TEST(test_halt_enable_refused_while_intrq_up);
    RUN_TEST(test_data_read_keeps_halt_enable);
    RUN_TEST(test_drive_select_priority);
    RUN_TEST(test_side_select_reads_second_side);
    RUN_TEST(test_side_one_of_single_sided_image_is_rnf);
    RUN_TEST(test_side_compare_flag);
    RUN_TEST(test_single_density_finds_nothing);
    RUN_TEST(test_motor_off_no_rotation_no_rnf);
    RUN_TEST(test_no_disk_stays_busy_until_force_interrupt);
    RUN_TEST(test_status_type1_index_pulse_only_with_motor_and_disk);
    RUN_TEST(test_status_never_not_ready);
    RUN_TEST(test_status_read_clears_intrq);
    RUN_TEST(test_type2_status_keeps_lost_bit_not_tr00);
    RUN_TEST(test_step_in_out_update_flag);
    RUN_TEST(test_step_stops_at_cylinder_zero);
    RUN_TEST(test_track_register_must_match_head);
    RUN_TEST(test_each_drive_keeps_its_head);
    RUN_TEST(test_empty_slot_has_no_track0_sensor);
    RUN_TEST(test_seek_verify);
    RUN_TEST(test_seek_clamps_head_at_drive_limit);
    RUN_TEST(test_reset_restores_and_clears_latch);
    RUN_TEST(test_multi_sector_write);
    RUN_TEST(test_write_unserviced_first_byte_is_lost_nothing_written);
    RUN_TEST(test_write_stalled_midway_pads_with_zero);
    RUN_TEST(test_data_register_without_drq_does_not_transfer);
    RUN_TEST(test_read_address_returns_id_bytes);
    RUN_TEST(test_read_address_ids_advance);
    RUN_TEST(test_read_address_unread_finishes_lost);
    RUN_TEST(test_read_track_ends_after_a_revolution_without_data);
    RUN_TEST(test_command_during_transfer_is_deferred);
    RUN_TEST(test_async_read_pending_is_busy_no_drq_cpu_held);
    RUN_TEST(test_async_write_pending_is_busy_no_drq);
    RUN_TEST(test_async_write_failure_sets_fault);
    RUN_TEST(test_async_submit_refused_is_retried);
    RUN_TEST(test_async_force_interrupt_while_pending);
    RUN_TEST(test_async_late_completion_after_abort_changes_nothing);
    RUN_TEST(test_async_reset_while_pending_drops_the_answer);
    RUN_TEST(test_async_multi_sector_each_pending);
    RUN_TEST(test_async_write_track_holds_during_each_sector);
    return UNITY_END();
}
