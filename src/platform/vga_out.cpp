// license:BSD-3-Clause
// copyright-holders:reyco
// 640x480 VGA through FabGL's VGADirectController: one callback every four VGA
// lines, each pair being one CoCo line.
//
// The callback is an ESP_INTR_FLAG_IRAM level 1 interrupt on core 0, the core
// being set by CONFIG_ESP32_WIFI_TASK_PINNED_TO_CORE_1 in platformio.ini. It reads
// video RAM, most of it in PSRAM, which is reached through the flash cache. While a
// flash write or erase has the cache off (WiFi's first-use PHY calibration and NVS
// init, on a board's first connect: the Task 43b boot loop), only IRAM interrupts run,
// and a PSRAM or flash access from one panics ("Cache disabled but cached memory region
// accessed"). So the callback first asks spi_flash_cache_enabled() (IRAM): with the
// cache off it fills its two line buffers with black from internal RAM and returns,
// touching nothing in PSRAM or flash. A flash write costs blank lines, never a crash.
// SD writes go through another SPI bus and leave the cache on.
#include <Arduino.h>
#include <atomic>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_spi_flash.h"
#include "fabgl.h"
#include "emu/font_gime.h"
#include "emu/palette.h"
#include "emu/render.h"
#include "platform/menu_canvas.h"
#include "platform/platform.h"
#ifdef VGA_STATS
#include <new>
#include "soc/i2s_struct.h"
#include "xtensa/config/core-isa.h"
#endif

using namespace emu;

namespace {

constexpr int kWidth = 640, kHeight = 480;
constexpr int kScanlinesPerCallback = 4;
constexpr uint8_t kOverlayFg = 0x3F, kOverlayBg = 0x01;     // RRGGBB: white on dark blue

fabgl::VGADirectController* s_vga;
// FabGL's interrupt reads this object (its callback, line buffers) with the cache maybe
// off: new puts anything this small in internal RAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL).
static_assert(sizeof(fabgl::VGADirectController) < CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL,
              "the VGA controller must come from internal RAM");

// All of these are in internal RAM, zero-initialised .bss.
uint8_t s_raw[64];          // device pixel of each RRGGBB colour
uint8_t s_lut64[64];        // from the last buildLut
alignas(4) uint8_t s_out640[kWidth];     // renderLine writes it a word at a time
RenderScratch s_scratch;                // the interrupt's; a screenshot has its own (s_shot)
uint8_t s_font[sizeof font_gime];   // the flash copy isn't for the interrupt
uint32_t s_overlayFg, s_overlayBg;      // the pixel in all 4 bytes of a word
uint32_t s_blackWord;                   // black in all 4 bytes: the lines drawn with the cache off
uint32_t s_overlayMask[4];              // from 2 font bits, leftmost highest: their 2 pixels each

std::atomic<const uint8_t*> s_overlay{nullptr};
// The pixel overlay (the F3 menu): kWidth * kVisibleRows pixels of 4 bits, menu palette
// indices, in PSRAM, laid out as menu_canvas.h says. When set it is the whole picture.
// Half the bytes of one device pixel each: PSRAM reads (cache misses, the buffer being
// bigger than the cache) were most of the copy's cost.
constexpr int kVisibleRows = kHeight / 2;
constexpr int kPixelRowBytes = menuRowBytes(kWidth);
static_assert(kVgaPixelWidth == kWidth && kVgaPixelHeight == kVisibleRows, "pixel overlay size");
static_assert(kVgaPixelRowBytes == kPixelRowBytes && kWidth % 8 == 0, "pixel overlay layout");
std::atomic<const uint8_t*> s_pixelOverlay{nullptr};
uint8_t* s_pixelBuffer;
// Each byte of the overlay (two pixels) to its two device pixels in output order, from
// vgaBegin. Internal RAM, as s_lut64: the interrupt reads it.
uint16_t s_menuPairLut[256];

// The screenshot's (vgaRenderFrame, vgaRenderLine): a task on core 0, which the interrupt
// preempts, so nothing renderLine writes is shared with it. Taken at the first shot, PSRAM
// first: only a task reads it, and tasks stop while the flash cache is off. Kept when in
// PSRAM; internal RAM, the fallback, is given back after each shot (vgaShotDone).
struct Shot {
    alignas(4) uint8_t line[kWidth];
    RenderScratch scratch;
};
Shot* s_shot;
bool s_shotInternal;
// From vgaBegin: each device pixel's colour bits (vgaRawToIndex) to its RRGGBB, and whether
// those 64 indexes are distinct (then a picture can be told apart: s_layoutOk).
uint8_t s_indexRgb[64];
bool s_layoutOk;

#ifdef VIDEO_PER_FRAME_STATE
LineState s_line0;          // the frame's mode and palette
#endif

#ifdef VGA_STATS
struct VgaStats {
    uint32_t calls, sumCycles, maxCycles, late, overrun, cacheOff;
    int core;
    // The last late one: which line, descriptors gone when the callback was entered and
    // when found late, and cycles since entry.
    int lateLine;
    uint32_t lateEntryDescs, lateDescs, lateCycles;
};
volatile VgaStats s_stats;
// Descriptors already gone on entering the callback, the entry delay in units of half
// a VGA row (about 2000 cycles a unit). The last bin takes all from there on.
constexpr int kEntryBins = 16;
volatile uint32_t s_entryHist[kEntryBins];
// Worst cycles from callback entry to the end of each CoCo line. An even line is the
// first of its callback, an odd line the second, so these two sets have two deadlines.
volatile uint32_t s_lineDone[kVisibleLines];
// Calls per second were clean at 28000 and had started to fall at 29000, so this is
// the last clean point, not a known limit.
constexpr uint32_t kCallbackLimit = 28000;
static_assert(kEntryBins == kDbgVgaEntryBins, "/api/video's entryHist");
// The last completed second (vgaPrintStats), for /api/video. Both are core 0 tasks: sysTask
// writes it, the HTTP task reads it, so a seqlock, which keeps the interrupt out of it:
// odd while being written. DRAM, never read by the interrupt.
DbgVgaStats s_snap;
std::atomic<uint32_t> s_snapSeq{0};

// Task 56c, all internal RAM. Each line's worst render cost of the second, fetch << 16 | pixel
// (renderTimed); how often it was drawn and how often core 1 was inside runFrame at the entry
// of its callback (g_core1Busy). Drawn about 60 times a second, so a byte each.
volatile uint32_t s_lineCost[kVisibleLines];
volatile uint8_t s_lineSeen[kVisibleLines], s_lineBusy[kVisibleLines];
volatile uint32_t s_touchSink;          // keeps the touch's loads
// Core 0's pending interrupts (Xtensa INTERRUPT) at callback entry, ANDed and ORed, at exit
// ORed, and the callbacks that left with one pending it did not find on entry.
volatile uint32_t s_intEntryAnd = ~0u, s_intEntryOr, s_intExitOr, s_intNewPending;
// The experiment switch (vgaSetExperiment); 0 is normal. exp=1's internal copy of the line and
// a Memory whose block 0 is that copy, taken from the internal heap at the first exp=1 and
// kept: the interrupt may be reading it at any time once set.
volatile uint8_t s_exp;
struct ExpRam {
    Memory mem;
    alignas(4) uint8_t line[RenderScratch::kLineWindow + 3];
};
ExpRam* volatile s_expRam;
#endif

std::atomic<uint8_t> s_monitor{uint8_t(MonitorType::RGB)};    // the last vgaSetMonitor, for /api/video

const uint8_t* rawColor(uint8_t rgb) { return &s_raw[rgb & 0x3F]; }

// Text cells, drawn the way 40 columns are, a word at a time.
IRAM_ATTR void drawOverlay(const uint8_t* cells, int line, uint8_t* out)
{
    const unsigned row = unsigned(line) / kVgaOverlayCellLines;
    if (row >= kVgaOverlayRows) return;
    const unsigned inCell = unsigned(line) % kVgaOverlayCellLines;
    cells += row * kVgaOverlayCols;
    uint32_t* p = reinterpret_cast<uint32_t*>(out);
    const uint32_t bg = s_overlayBg, diff = s_overlayFg ^ s_overlayBg;
    for (int col = 0; col < kVgaOverlayCols; col++, p += 4) {
        const uint8_t c = cells[col];
        if (!c) continue;
        uint8_t bits = inCell < 11 ? s_font[(c & 0x7F) * 12u + inCell + 1] : 0;
        if (c & 0x80) bits = uint8_t(~bits);
        p[0] = bg ^ (diff & s_overlayMask[bits >> 6]);
        p[1] = bg ^ (diff & s_overlayMask[(bits >> 4) & 3]);
        p[2] = bg ^ (diff & s_overlayMask[(bits >> 2) & 3]);
        p[3] = bg ^ (diff & s_overlayMask[bits & 3]);
    }
}

#ifdef VGA_STATS
// late is the picture limit: the DMA engine was already fetching the line just
// drawn, so its left part shows the previous contents. Measured: a VGA row is 2
// descriptors, 12 bytes each, counted from the one that raised the interrupt. Line
// 0's lines come after vblank and are not counted.
// Measured: it can also fire with little render time, when another interrupt or a
// critical section on core 0 delays entry to the callback. See docs/perf.md.
constexpr uint32_t kDescsToFirstLine = 4 * 2, kDescsToSecondLine = 6 * 2;
IRAM_ATTR void countLate(int scanLine, uint32_t eofDesc, uint32_t limit, uint32_t entryDesc, uint32_t t0)
{
    const uint32_t descs = (I2S1.out_link_dscr - eofDesc) / 12;
    if (scanLine != 0 && descs >= limit) {
        s_stats.late = s_stats.late + 1;
        s_stats.lateLine = scanLine >> 1;
        s_stats.lateEntryDescs = (entryDesc - eofDesc) / 12;
        s_stats.lateDescs = descs;
        s_stats.lateCycles = ESP.getCycleCount() - t0;
    }
}
#endif

#ifdef VGA_STATS
IRAM_ATTR void noteLine(int line, uint32_t cycles)
{
    if (line < kVisibleLines && cycles > s_lineDone[line]) s_lineDone[line] = cycles;
}

// Task 56c: the n (> 0) bytes renderLine will read from ls.addr, as lineBytes finds them: one
// block, or the end of one and the start of the next. touch reads a byte in each 32-byte cache
// line and the last one, so renderLine then finds them all in the cache; copy takes them all.
IRAM_ATTR uint32_t lineFetch(const LineState& ls, uint32_t n, uint8_t* copy)
{
    const Memory& mem = g_machine.mem;
    const uint32_t bank = uint32_t(ls.bank) << 6;
    const uint32_t inBlock = ls.addr & 0x1FFF;
    const uint32_t head = inBlock + n <= 0x2000 ? n : 0x2000 - inBlock;
    const uint8_t* a = mem.blockPtr((ls.addr >> 13) | bank) + inBlock;
    const uint8_t* b = mem.blockPtr(((ls.addr >> 13) + 1) | bank);
    if (copy) {
        memcpy(copy, a, head);
        if (n > head) memcpy(copy + head, b, n - head);
        return 0;
    }
    uint32_t sum = a[head - 1];
    for (uint32_t i = 0; i < head; i += 32) sum += a[i];
    if (n > head) {
        sum += b[n - head - 1];
        for (uint32_t i = 0; i < n - head; i += 32) sum += b[i];
    }
    return sum;
}

// renderLine split in two timed parts, the line fetch and the pixel work, by the experiment
// switch: 0 the touch, then renderLine from the cache; 1 the copy into internal RAM, then
// renderLine from there (s_expRam); 3 the touch, then a solid line in the border colour.
// The worst sample of each line by fetch + pixel goes into s_lineCost.
IRAM_ATTR void renderTimed(const LineState& ls, int line)
{
    const uint32_t exp = s_exp;
    ExpRam* const x = s_expRam;
    const uint32_t n = dbgLineFetchBytes(ls);
    const uint32_t t0 = ESP.getCycleCount();
    if (exp == 1 && x) {
        if (n) lineFetch(ls, n, x->line);
    } else if (n) {
        s_touchSink = lineFetch(ls, n, nullptr);
    }
    const uint32_t t1 = ESP.getCycleCount();
    if (exp == 1 && x) {
        LineState own = ls;
        own.addr = 0;               // x->mem's block 0 is x->line
        own.bank = 0;
        renderLine(own, x->mem, s_out640, s_lut64, s_scratch);
    } else if (exp == 3) {
        const uint32_t w = s_lut64[ls.ff9a & 0x3F] * 0x01010101u;
        uint32_t* p = reinterpret_cast<uint32_t*>(s_out640);
        for (int i = 0; i < kWidth / 4; i++) p[i] = w;
    } else {
        renderLine(ls, g_machine.mem, s_out640, s_lut64, s_scratch);
    }
    const uint32_t t2 = ESP.getCycleCount();
    if (line < kVisibleLines) {
        const uint32_t c = dbgVgaPackCost(t1 - t0, t2 - t1);
        if (dbgVgaCostSum(c) > dbgVgaCostSum(s_lineCost[line])) s_lineCost[line] = c;
    }
}

// Xtensa INTERRUPT: the pending interrupts of this core.
IRAM_ATTR inline uint32_t pendingInts()
{
    uint32_t v;
    __asm__ volatile("rsr.interrupt %0" : "=a"(v));
    return v;
}
#endif

// One CoCo line to the buffer its two VGA lines share.
IRAM_ATTR void drawLine(const LineState* frame, int line, uint8_t* dest)
{
    // One load per line. The pixel overlay is already in output order: each word of 8
    // pixels goes through the pair LUT into two output words, with no render, no cells
    // and no reads of video RAM.
    const uint8_t* fb = s_pixelOverlay.load(std::memory_order_acquire);
    if (fb) {
        if (unsigned(line) >= unsigned(kVisibleRows)) return;
        menuExpandLine(reinterpret_cast<const uint32_t*>(fb + line * kPixelRowBytes), reinterpret_cast<uint32_t*>(dest),
                       s_menuPairLut, kWidth / 8);
        return;
    }

    const uint8_t* cells = s_overlay.load(std::memory_order_acquire);
#ifdef VIDEO_PER_FRAME_STATE
    LineState ls = s_line0;
    const LineState& own = frame[line];
    ls.addr = own.addr;
    ls.rowInChar = own.rowInChar;
    ls.border = own.border;
    ls.blink = own.blink;
#ifdef VGA_STATS
    renderTimed(ls, line);
#else
    renderLine(ls, g_machine.mem, s_out640, s_lut64, s_scratch);
#endif
#else
#ifdef VGA_STATS
    renderTimed(frame[line], line);
#else
    renderLine(frame[line], g_machine.mem, s_out640, s_lut64, s_scratch);
#endif
#endif

    if (cells) drawOverlay(cells, line, s_out640);

    // The I2S FIFO takes each 32-bit word's halves in the other order (FabGL's
    // VGA_PIXELINROW).
    const uint32_t* src = reinterpret_cast<const uint32_t*>(s_out640);
    uint32_t* dst = reinterpret_cast<uint32_t*>(dest);
    for (int i = 0; i < kWidth / 4; i++) {
        const uint32_t w = src[i];
        dst[i] = (w << 16) | (w >> 16);
    }
}

// FabGL calls this with scanLine N+4 and that line's buffer, which the next 3 follow
// in memory; N, a multiple of 4, is the line whose DMA descriptor raised the
// interrupt. Polling the DMA register from here reads as the DMA engine reaching line
// N+4 about 16500 cycles after this is entered and line N+6 about 31700 after. That is
// what the register reads, not an established picture limit: it has not been seen at
// the pins, and the descriptor model suggests the first line's true limit could be as
// late as about 24400. Stretching this callback: interrupts all arrive at 28000 cycles,
// and start to be lost at 29000.
IRAM_ATTR void drawScanline(void*, uint8_t* dest, int scanLine)
{
    // Flash cache off (a flash write on either core): no PSRAM, no flash. Black lines from
    // internal RAM only, the same 640 bytes each as drawLine writes.
    if (!spi_flash_cache_enabled()) {
        uint32_t* a = reinterpret_cast<uint32_t*>(dest);
        uint32_t* b = reinterpret_cast<uint32_t*>(dest + 2 * kWidth);
        const uint32_t black = s_blackWord;
        for (int i = 0; i < kWidth / 4; i++) a[i] = b[i] = black;
#ifdef VGA_STATS
        s_stats.cacheOff = s_stats.cacheOff + 2;
#endif
        return;
    }
#ifdef VGA_STATS
    const uint32_t t0 = ESP.getCycleCount();
    const uint32_t eofDesc = I2S1.out_eof_des_addr;
    const uint32_t entryDesc = I2S1.out_link_dscr;
    if (scanLine != 0) {        // line 0's descriptor comes out of vblank, not comparable
        const uint32_t bin = (entryDesc - eofDesc) / 12;
        const int i = bin < kEntryBins ? int(bin) : kEntryBins - 1;
        s_entryHist[i] = s_entryHist[i] + 1;
    }
    const uint32_t entryPending = pendingInts();
    s_intEntryAnd = s_intEntryAnd & entryPending;
    s_intEntryOr = s_intEntryOr | entryPending;
    const uint32_t busy = g_core1Busy;
    // exp=2: levels 2-3 masked too (the callback runs at level 1), up to the second line's end.
    const bool masked = s_exp == 2;
    const uint32_t savedLevel = masked ? portSET_INTERRUPT_MASK_FROM_ISR() : 0;
#endif

    // Per callback: core 1 rewrites the back buffer right after publishing, so a
    // pointer held for a frame soon has lines being rewritten under it. A publish
    // now only moves the picture to the next frame at a line boundary.
    const LineState* frame = g_machine.video.frontLines();
#ifdef VIDEO_PER_FRAME_STATE
    if (scanLine == 0) s_line0 = frame[0];
#endif
    const int line = scanLine >> 1;
    drawLine(frame, line, dest);
#ifdef VGA_STATS
    countLate(scanLine, eofDesc, kDescsToFirstLine, entryDesc, t0);
    noteLine(line, ESP.getCycleCount() - t0);
#endif
    drawLine(frame, line + 1, dest + 2 * kWidth);
#ifdef VGA_STATS
    countLate(scanLine, eofDesc, kDescsToSecondLine, entryDesc, t0);
    noteLine(line + 1, ESP.getCycleCount() - t0);
    if (masked) portCLEAR_INTERRUPT_MASK_FROM_ISR(savedLevel);
    for (int l = line; l < line + 2 && l < kVisibleLines; l++) {
        s_lineSeen[l] = uint8_t(s_lineSeen[l] + 1);
        if (busy) s_lineBusy[l] = uint8_t(s_lineBusy[l] + 1);
    }
    const uint32_t exitPending = pendingInts();
    s_intExitOr = s_intExitOr | exitPending;
    if (exitPending & ~entryPending) s_intNewPending = s_intNewPending + 1;
#endif
#ifdef VGA_STATS
    const uint32_t dt = ESP.getCycleCount() - t0;
    s_stats.calls = s_stats.calls + 2;
    s_stats.sumCycles = s_stats.sumCycles + dt;
    if (dt > s_stats.maxCycles) s_stats.maxCycles = dt;     // of the two lines
    // overrun: past the last point where stretching the callback lost no interrupts.
    // Calls per second, about 14540 when healthy, had fallen by 29000 and halved by 30000.
    if (dt > kCallbackLimit) s_stats.overrun = s_stats.overrun + 1;
    s_stats.core = xPortGetCoreID();
#endif
}

} // namespace

void vgaSetMonitor(MonitorType monitor)
{
    buildLut(monitor, s_lut64, rawColor);
    s_monitor.store(uint8_t(monitor), std::memory_order_relaxed);
}

MonitorType vgaMonitor() { return MonitorType(s_monitor.load(std::memory_order_relaxed)); }

// A copy taken while a monitor change may rewrite it: then a mix of the two, for one reply.
void vgaLut(uint8_t out[64]) { memcpy(out, s_lut64, sizeof s_lut64); }

void vgaBegin()
{
    memcpy(s_font, font_gime, sizeof s_font);
    renderInit();

    s_vga = new fabgl::VGADirectController(false);
    s_vga->begin();
    s_vga->setScanlinesPerCallBack(kScanlinesPerCallback);
    s_vga->setDrawScanlineCallback(drawScanline);
    s_vga->setResolution(VGA_640x480_60Hz);

    // After setResolution: a raw pixel carries the sync levels of the mode.
    for (int rgb = 0; rgb < 64; rgb++)
        s_raw[rgb] = s_vga->createRawPixel(RGB222((rgb >> 4) & 3, (rgb >> 2) & 3, rgb & 3));
    s_blackWord = s_raw[0] * 0x01010101u;
    s_overlayFg = s_raw[kOverlayFg] * 0x01010101u;
    s_overlayBg = s_raw[kOverlayBg] * 0x01010101u;
    menuBuildPairLut(s_menuPairLut, s_raw);
    // FabGL 1.0.9 preparePixel: R in bits 0-1, G 2-3, B 4-5, the syncs in 6-7. Taken from
    // the pixels themselves, so another order still maps; a clash means it is not known.
    uint64_t seen = 0;
    for (int rgb = 0; rgb < 64; rgb++) {
        const uint8_t i = vgaRawToIndex(s_raw[rgb]);
        seen |= uint64_t(1) << i;
        s_indexRgb[i] = uint8_t(rgb);
    }
    s_layoutOk = seen == ~uint64_t(0);
    for (unsigned v = 0; v < 4; v++) s_overlayMask[v] = ((v & 2) ? 0x0000FFFFu : 0) | ((v & 1) ? 0xFFFF0000u : 0);
    vgaSetMonitor(MonitorType::RGB);    // after renderInit, which puts the renderer's own back
    setArtifactMode(0);                 // no artifact colours on an RGB monitor: the menu's default

    // Odd lines share the even line's buffer: the doubled line needs no copy. Black
    // until the callback has been round once.
    for (int y = 0; y < kHeight; y++) {
        uint8_t volatile* buf = s_vga->getDefaultScanlineBuffer(y & ~1);
        s_vga->setScanlineBuffer(y, buf);
    }
    for (int y = 0; y < 2 * kScanlinesPerCallback; y++) {
        uint8_t volatile* buf = s_vga->getDefaultScanlineBuffer(y);
        for (int x = 0; x < kWidth; x++) buf[x] = s_raw[0];
    }

    // Allocated once and never freed: the interrupt may read it at any time once set.
    // Zero is the menu palette's black.
    s_pixelBuffer = static_cast<uint8_t*>(ps_malloc(size_t(kPixelRowBytes) * kVisibleRows));
    if (s_pixelBuffer) memset(s_pixelBuffer, 0, size_t(kPixelRowBytes) * kVisibleRows);

    s_vga->run();

    // run() names core 0 the busy one. FabGL's quietCore() picks where its other
    // tasks and interrupts go, and core 1 is the one they must stay off.
    fabgl::CoreUsage::setBusiestCore(1);
}

void vgaSetOverlay(const uint8_t* rows, bool on)
{
    s_overlay.store(on ? rows : nullptr, std::memory_order_release);
}

void vgaSetPixelOverlay(const uint8_t* fb, bool on)
{
    s_pixelOverlay.store(on ? fb : nullptr, std::memory_order_release);
}

uint8_t* vgaPixelBuffer()
{
    return s_pixelBuffer;
}

uint8_t vgaRawToIndex(uint8_t raw)
{
    return raw & 0x3F;
}

void vgaPngPalette(uint8_t rgb[64][3])
{
    for (int i = 0; i < 64; i++) {
        const uint8_t c = s_indexRgb[i];
        rgb[i][0] = uint8_t(((c >> 4) & 3) * 85);
        rgb[i][1] = uint8_t(((c >> 2) & 3) * 85);
        rgb[i][2] = uint8_t((c & 3) * 85);
    }
}

bool vgaRenderLine(int line, uint8_t* out640)
{
    if (!s_layoutOk || line < 0 || line >= kVisibleRows) return false;
    if (!s_shot) {
        void* p = heap_caps_calloc(1, sizeof(Shot), MALLOC_CAP_SPIRAM);
        s_shotInternal = !p;
        if (!p) p = heap_caps_calloc(1, sizeof(Shot), MALLOC_CAP_8BIT);
        if (!p) return false;
        s_shot = static_cast<Shot*>(p);
    }
    const LineState* frame = g_machine.video.frontLines();
#ifdef VIDEO_PER_FRAME_STATE
    LineState ls = frame[0];        // the frame's mode and palette, as drawScanline takes them
    const LineState& own = frame[line];
    ls.addr = own.addr;
    ls.rowInChar = own.rowInChar;
    ls.border = own.border;
    ls.blink = own.blink;
#else
    const LineState& ls = frame[line];
#endif
    renderLine(ls, g_machine.mem, s_shot->line, s_lut64, s_shot->scratch);
    memcpy(out640, s_shot->line, kWidth);
    return true;
}

void vgaShotDone()
{
    if (!s_shot || !s_shotInternal) return;
    heap_caps_free(s_shot);
    s_shot = nullptr;
    s_shotInternal = false;
}

bool vgaRenderFrame(uint8_t* out)
{
    for (int y = 0; y < kVisibleRows; y++)
        if (!vgaRenderLine(y, out + size_t(y) * kWidth)) return false;
    return true;
}

#ifdef VGA_STATS
volatile uint32_t g_core1Busy;

bool vgaSetExperiment(uint32_t exp)
{
    if (exp > 3) return false;
    if (exp == 1 && !s_expRam) {
        void* p = heap_caps_malloc(sizeof(ExpRam), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!p) return false;
        ExpRam* const x = new (p) ExpRam();
        x->mem.attachBlock(0, x->line);
        s_expRam = x;           // set once, before s_exp says 1
    }
    s_exp = uint8_t(exp);
    return true;
}

uint32_t vgaExperiment() { return s_exp; }

void vgaPrintStats()
{
    portDISABLE_INTERRUPTS();
    const uint32_t calls = s_stats.calls, sum = s_stats.sumCycles, max = s_stats.maxCycles, late = s_stats.late;
    const uint32_t overrun = s_stats.overrun, cacheOff = s_stats.cacheOff;
    const int core = s_stats.core;
    s_stats.calls = 0;
    s_stats.sumCycles = 0;
    s_stats.maxCycles = 0;
    s_stats.late = 0;
    s_stats.overrun = 0;
    s_stats.cacheOff = 0;
    const uint32_t entryAnd = calls ? s_intEntryAnd : 0, entryOr = s_intEntryOr, exitOr = s_intExitOr;
    const uint32_t newPending = s_intNewPending;
    s_intEntryAnd = ~0u;
    s_intEntryOr = 0;
    s_intExitOr = 0;
    s_intNewPending = 0;
    portENABLE_INTERRUPTS();
    // sysTask is on core 0: this is core 0's INTENABLE.
    uint32_t intEnable;
    __asm__ volatile("rsr.intenable %0" : "=a"(intEnable));
    const uint32_t avg = calls ? sum / calls : 0;
    const uint32_t core0Pct = unsigned(uint64_t(sum) * 100 / getCpuFrequencyMhz() / 1000000);

    // The snapshot is written here first, odd seq around it, and the serial lines are then
    // printed from it: only this task writes it. The interrupt's tables are copied with
    // interrupts on: a sample moving meanwhile is one line's worth of noise.
    DbgVgaStats& n = s_snap;
    const uint32_t seq = s_snapSeq.load(std::memory_order_relaxed);
    s_snapSeq.store(seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    n.ms = millis();
    n.core = core;
    n.calls = calls;
    n.avgCycles = avg;
    n.maxCallback = max;
    n.late = late;
    n.overrun = overrun;
    n.cacheOff = cacheOff;
    n.core0Pct = core0Pct;
    uint32_t worst[2] = {0, 0};
    int at[2] = {0, 0};
    for (int i = 0; i < kVisibleLines; i++) {
        n.done[i] = s_lineDone[i];
        s_lineDone[i] = 0;
        if (n.done[i] > worst[i & 1]) {
            worst[i & 1] = n.done[i];
            at[i & 1] = i;
        }
    }
    n.firstDone = worst[0];
    n.firstLine = at[0];
    n.secondDone = worst[1];
    n.secondLine = at[1];
    for (int i = 0; i < kEntryBins; i++) {
        n.entryHist[i] = s_entryHist[i];
        s_entryHist[i] = 0;
    }
    n.lateLine = late ? s_stats.lateLine : -1;
    n.lateEntryDescs = late ? s_stats.lateEntryDescs : 0;
    n.lateDescs = late ? s_stats.lateDescs : 0;
    n.lateCycles = late ? s_stats.lateCycles : 0;
    n.exp = s_exp;
    // Copies of the interrupt's volatile tables (a plain loop, no const_cast), static so the
    // task's stack stays small. Only this task uses them.
    static uint32_t cost[kVisibleLines];
    static uint8_t seen[kVisibleLines], busy[kVisibleLines];
    for (int i = 0; i < kVisibleLines; i++) {
        cost[i] = s_lineCost[i];
        seen[i] = s_lineSeen[i];
        busy[i] = s_lineBusy[i];
    }
    dbgVgaWorstCosts(cost, kVisibleLines, n);
    n.busyPct = dbgVgaBusyBands(busy, seen, kVisibleLines, n.busyBand);
    for (int i = 0; i < kVisibleLines; i++) {
        s_lineCost[i] = 0;
        s_lineSeen[i] = 0;
        s_lineBusy[i] = 0;
    }
    n.intEnable = intEnable;
    n.intAboveL1 = intEnable & ~uint32_t(XCHAL_INTLEVEL1_MASK);
    n.intEntryAnd = entryAnd;
    n.intEntryOr = entryOr;
    n.intExitOr = exitOr;
    n.intNewPending = newPending;
    n.seq = (seq + 2) / 2;
    s_snapSeq.store(seq + 2, std::memory_order_release);

    Serial.printf("vga core=%d calls=%u avgCycles=%u maxCallback=%u late=%u overrun=%u cacheOff=%u core0Pct=%u\n", core,
                  unsigned(calls), unsigned(avg), unsigned(max), unsigned(late), unsigned(overrun), unsigned(cacheOff),
                  unsigned(core0Pct));
    const uint32_t* const done = n.done;
    Serial.printf("vga lines firstDone=%u@%d secondDone=%u@%d", unsigned(worst[0]), at[0], unsigned(worst[1]), at[1]);
    // Lines that cost well over the average, cycles of their own.
    for (int i = 0; i < kVisibleLines; i++) {
        const uint32_t own = (i & 1) ? done[i] - done[i - 1] : done[i];
        if (calls && done[i] && own < 1000000 && own > avg * 3 / 2) Serial.printf(" %d:%u", i, unsigned(own));
    }
    Serial.println();
    Serial.print("vga entryDescs");
    for (int i = 0; i < kEntryBins; i++)
        if (n.entryHist[i]) Serial.printf(" %d:%u", i, unsigned(n.entryHist[i]));
    Serial.println();
    if (late) Serial.printf("vga late line=%d entryDescs=%u descs=%u cycles=%u\n", int(n.lateLine),
                            unsigned(n.lateEntryDescs), unsigned(n.lateDescs), unsigned(n.lateCycles));
    // Task 56c: the switch, core 1's busy share, the interrupts, the 3 worst lines' fetch/pixel.
    Serial.printf("vga exp=%u core1Busy=%u%% ints en=%08X aboveL1=%08X entryOr=%08X exitOr=%08X new=%u cost",
                  unsigned(n.exp), unsigned(n.busyPct), unsigned(intEnable), unsigned(n.intAboveL1),
                  unsigned(entryOr), unsigned(exitOr), unsigned(newPending));
    for (int r = 0; r < n.costLines && r < 3; r++)
        Serial.printf(" %d:%u/%u", int(n.costLine[r]), unsigned(n.costFetch[r]), unsigned(n.costPixel[r]));
    Serial.println();
}

// The HTTP task. A reader preempted by the writer, or reading while it writes, tries again.
bool vgaStatsSnapshot(DbgVgaStats* out)
{
    for (int tries = 0; tries < 8; tries++) {
        const uint32_t a = s_snapSeq.load(std::memory_order_acquire);
        if (a == 0) return false;               // no second completed yet
        if (!(a & 1)) {
            memcpy(out, &s_snap, sizeof *out);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (s_snapSeq.load(std::memory_order_relaxed) == a) return true;
        }
        vTaskDelay(1);
    }
    return false;
}
#endif
