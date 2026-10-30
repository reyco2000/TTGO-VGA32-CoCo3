// license:BSD-3-Clause
// copyright-holders:reyco
// 640x480 VGA through FabGL's VGADirectController: one callback every four VGA
// lines, each pair being one CoCo line.
//
// The callback is an ESP_INTR_FLAG_IRAM level 1 interrupt on core 0, the core
// being set by CONFIG_ESP32_WIFI_TASK_PINNED_TO_CORE_1 in platformio.ini. It reads
// video RAM, most of it in PSRAM, so it would fault if it ran while the flash cache
// is off: nothing may write the on-board flash once VGA is up (NVS, SPIFFS, OTA).
// SD writes go through another SPI bus and leave the cache on.
#include <Arduino.h>
#include <atomic>
#include <cstring>
#include "fabgl.h"
#include "emu/font_gime.h"
#include "emu/palette.h"
#include "emu/render.h"
#include "platform/platform.h"
#ifdef VGA_STATS
#include "soc/i2s_struct.h"
#endif

using namespace emu;

namespace {

constexpr int kWidth = 640, kHeight = 480;
constexpr int kScanlinesPerCallback = 4;
constexpr uint8_t kOverlayFg = 0x3F, kOverlayBg = 0x01;     // RRGGBB: white on dark blue

fabgl::VGADirectController* s_vga;

// All of these are in internal RAM, zero-initialised .bss.
uint8_t s_raw[64];          // device pixel of each RRGGBB colour
uint8_t s_lut64[64];        // from the last buildLut
alignas(4) uint8_t s_out640[kWidth];     // renderLine writes it a word at a time
uint8_t s_font[sizeof font_gime];   // the flash copy isn't for the interrupt
uint8_t s_overlayFg, s_overlayBg;

const LineState* s_frame;   // one pointer for a whole VGA frame
std::atomic<const uint8_t*> s_overlay{nullptr};

#ifdef VIDEO_PER_FRAME_STATE
LineState s_line0;          // the frame's mode and palette
#endif

#ifdef VGA_STATS
struct VgaStats {
    uint32_t calls, sumCycles, maxCycles, late;
    int core;
};
volatile VgaStats s_stats;
#endif

const uint8_t* rawColor(uint8_t rgb) { return &s_raw[rgb & 0x3F]; }

// Text cells, drawn the way 40 columns are.
IRAM_ATTR void drawOverlay(const uint8_t* cells, int line, uint8_t* out)
{
    const unsigned row = unsigned(line) / kVgaOverlayCellLines;
    if (row >= kVgaOverlayRows) return;
    const unsigned inCell = unsigned(line) % kVgaOverlayCellLines;
    cells += row * kVgaOverlayCols;
    for (int col = 0; col < kVgaOverlayCols; col++, out += 16) {
        const uint8_t c = cells[col];
        if (!c) continue;
        uint8_t bits = inCell < 11 ? s_font[(c & 0x7F) * 12u + inCell + 1] : 0;
        if (c & 0x80) bits = uint8_t(~bits);
        for (int j = 0; j < 8; j++) {
            const uint8_t p = (bits & (0x80 >> j)) ? s_overlayFg : s_overlayBg;
            out[j * 2] = p;
            out[j * 2 + 1] = p;
        }
    }
}

// One CoCo line to the buffer its two VGA lines share.
IRAM_ATTR void drawLine(int line, uint8_t* dest)
{
#ifdef VIDEO_PER_FRAME_STATE
    LineState ls = s_line0;
    const LineState& own = s_frame[line];
    ls.addr = own.addr;
    ls.rowInChar = own.rowInChar;
    ls.border = own.border;
    ls.blink = own.blink;
    renderLine(ls, g_machine.mem, s_out640, s_lut64);
#else
    renderLine(s_frame[line], g_machine.mem, s_out640, s_lut64);
#endif

    const uint8_t* cells = s_overlay.load(std::memory_order_acquire);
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

// FabGL calls this at the end of VGA line N, N a multiple of 4, with scanLine N+4
// and that line's buffer, which the next 3 follow in memory. The DMA engine gets to
// line N+4 about 3.2 VGA lines later, 24400 cycles. Two lines per callback would
// leave 1.2 VGA lines for one CoCo line, 9150 cycles, and a line of 160 bytes in
// PSRAM can take 11000. Line 0 has all of vblank.
IRAM_ATTR void drawScanline(void*, uint8_t* dest, int scanLine)
{
#ifdef VGA_STATS
    const uint32_t t0 = ESP.getCycleCount();
    const uint32_t eofDesc = I2S1.out_eof_des_addr;
#endif

    if (scanLine == 0) {
        s_frame = g_machine.video.frontLines();
#ifdef VIDEO_PER_FRAME_STATE
        s_line0 = s_frame[0];
#endif
    }
    const int line = scanLine >> 1;
    drawLine(line, dest);
    drawLine(line + 1, dest + 2 * kWidth);
#ifdef VGA_STATS
    // A row is 3 DMA descriptors of 12 bytes: the interrupt comes after line N's
    // pixels, and line N+4's are 4 rows on.
    const uint32_t desc = (I2S1.out_link_dscr - eofDesc) / 12;
    if (scanLine != 0 && desc >= 12) s_stats.late = s_stats.late + 1;
    const uint32_t dt = ESP.getCycleCount() - t0;
    s_stats.calls = s_stats.calls + 2;
    s_stats.sumCycles = s_stats.sumCycles + dt;
    if (dt > s_stats.maxCycles) s_stats.maxCycles = dt;     // of the two lines
    s_stats.core = xPortGetCoreID();
#endif
}

} // namespace

void vgaSetMonitor(MonitorType monitor)
{
    buildLut(monitor, s_lut64, rawColor);
}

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
    s_overlayFg = s_raw[kOverlayFg];
    s_overlayBg = s_raw[kOverlayBg];
    vgaSetMonitor(MonitorType::RGB);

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

    s_frame = g_machine.video.frontLines();
    s_vga->run();

    // run() names core 0 the busy one. FabGL's quietCore() picks where its other
    // tasks and interrupts go, and core 1 is the one they must stay off.
    fabgl::CoreUsage::setBusiestCore(1);
}

void vgaSetOverlay(const uint8_t* rows, bool on)
{
    s_overlay.store(on ? rows : nullptr, std::memory_order_release);
}

#ifdef VGA_STATS
void vgaPrintStats()
{
    portDISABLE_INTERRUPTS();
    const uint32_t calls = s_stats.calls, sum = s_stats.sumCycles, max = s_stats.maxCycles, late = s_stats.late;
    const int core = s_stats.core;
    s_stats.calls = 0;
    s_stats.sumCycles = 0;
    s_stats.maxCycles = 0;
    s_stats.late = 0;
    portENABLE_INTERRUPTS();
    Serial.printf("vga core=%d calls=%u avgCycles=%u maxCycles=%u late=%u core0Pct=%u\n", core, unsigned(calls),
                  unsigned(calls ? sum / calls : 0), unsigned(max / 2), unsigned(late),
                  unsigned(uint64_t(sum) * 100 / getCpuFrequencyMhz() / 1000000));
}
#endif
