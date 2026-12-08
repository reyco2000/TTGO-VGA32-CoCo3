// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/audio_out.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The CoCo's sound on GPIO25: I2S0 driving the built-in DAC by DMA.
// ============================================================================

// The CoCo's sound on GPIO25: I2S0 driving the built-in DAC by DMA, as FabGL's
// SoundGenerator does (soundgen.cpp dac_init) and with the same channel setting.
//
// There is no interrupt and no critical section: the DMA loops over its descriptors for
// good and a task polls where it has got to, so nothing here can delay the VGA callback
// on this core. The task refills each buffer once the DMA has fetched it, and never the
// one being fetched (dmaRefill in audio_feed.h). If the task is ever too late the DMA
// replays old samples: a buffer is fetched again 3 buffers, about 12 ms, after it is
// done, so that is the margin (lateRefills). Nothing reached by an interrupt lives here,
// so all of it can stay in flash.
#include <Arduino.h>
#include <atomic>
#include "driver/dac.h"
#include "driver/periph_ctrl.h"
#include "rom/lldesc.h"
#include "soc/dport_reg.h"
#include "soc/i2s_struct.h"
#include "emu/audio_feed.h"
#include "platform/platform.h"

using namespace emu;

namespace {

constexpr int kAudioCore = 0;
constexpr uint32_t kAudioStack = 2048;
constexpr UBaseType_t kAudioPriority = 6;   // over every other task on the core: FabGL's at 5, input at 2
constexpr TickType_t kPollTicks = pdMS_TO_TICKS(2);

constexpr int kDmaBufs = 4, kDmaWords = 64;     // each about 4.1 ms
// Only measured with 4 buffers, where 2 ahead and 2 behind are the same buffer: the sign of
// kDmaDscrAhead rests on the VGA chain (audio_feed.h). Another count needs it measured again.
static_assert(kDmaBufs == 4, "out_link_dscr lead measured only with 4 buffers");

// A sample every (N + b/a) * M cycles of the 80 MHz clock, in this I2S mode. The rate that
// matters is the one samples arrive at, 262 per 16683 us, not the real CoCo's 15734 Hz:
// that would run the ring dry at 29 samples a second. The pacing timer and this clock
// come off the same crystal, so the difference below stays what it is. 15704.6 Hz is
// 0.19% under a real CoCo, 3 cents of pitch.
constexpr int kDivN = 181, kDivB = 40, kDivA = 43, kDivM = 28;
constexpr double kCyclesPerSample = (kDivN + double(kDivB) / kDivA) * kDivM;
constexpr double kCyclesWanted = 80.0 * kFramePeriodUs / kLinesPerFrame;
static_assert(kCyclesPerSample - kCyclesWanted < 0.001 && kCyclesWanted - kCyclesPerSample < 0.001, "rate off");

// Samples in the ring. By arithmetic, starting at 280 somewhere in a frame's wait puts
// the top of the sawtooth at 345-464; a backlog repaid after that takes it up to the high
// mark, which is where it was after boot in every run: 231-407 at the fast clock, about
// 15 ms clear of empty. The high mark is what the 2-frame backlog, 524 samples, must fit
// under in the ring. See docs/perf.md.
constexpr size_t kStartFill = 280, kHighFill = 500;

// In .bss, which is DMA-capable internal RAM.
alignas(4) uint16_t s_words[kDmaBufs][kDmaWords];
lldesc_t s_descs[kDmaBufs];

AudioFeed<kAudioRingSize>* s_feed;
std::atomic<bool> s_muted{false};
#ifdef VGA_STATS
std::atomic<uint32_t> s_lateRefills{0}, s_wraps{0};
TaskHandle_t s_audioHandle;
#endif

void startDma()
{
    for (int i = 0; i < kDmaBufs; i++) {
        for (int j = 0; j < kDmaWords; j++) s_words[i][j] = uint16_t(AudioFeed<kAudioRingSize>::kMidpoint) << 8;
        lldesc_t& d = s_descs[i];
        d.size = d.length = kDmaWords * sizeof(uint16_t);
        d.buf = reinterpret_cast<uint8_t*>(s_words[i]);
        d.offset = 0;
        d.sosf = 0;
        d.eof = 0;      // no out_eof: nothing is listening
        d.owner = 1;
        d.qe.stqe_next = &s_descs[(i + 1) % kDmaBufs];
    }

    periph_module_enable(PERIPH_I2S0_MODULE);
    I2S0.int_ena.val = 0;
    I2S0.int_clr.val = 0xFFFFFFFF;

    I2S0.conf.tx_reset = 1;
    I2S0.conf.tx_reset = 0;
    I2S0.lc_conf.out_rst = 1;
    I2S0.lc_conf.out_rst = 0;
    I2S0.conf.tx_fifo_reset = 1;
    I2S0.conf.tx_fifo_reset = 0;

    I2S0.conf_chan.tx_chan_mod = 3;             // GPIO25's DAC
    I2S0.fifo_conf.tx_fifo_mod_force_en = 1;
    I2S0.fifo_conf.tx_fifo_mod = 1;             // 16 bits, single channel
    I2S0.fifo_conf.dscr_en = 1;
    I2S0.conf.tx_mono = 1;
    I2S0.conf.tx_start = 0;
    I2S0.conf.tx_msb_right = 1;
    I2S0.conf.tx_right_first = 1;
    I2S0.conf.tx_slave_mod = 0;
    I2S0.conf.tx_short_sync = 0;
    I2S0.conf.tx_msb_shift = 0;
    I2S0.conf2.lcd_en = 1;
    I2S0.conf2.camera_en = 0;

    I2S0.clkm_conf.clka_en = 0;                 // PLL_D2, not the APLL VGA has
    I2S0.clkm_conf.clkm_div_a = kDivA;
    I2S0.clkm_conf.clkm_div_b = kDivB;
    I2S0.clkm_conf.clkm_div_num = kDivN;
    I2S0.sample_rate_conf.tx_bck_div_num = kDivM;
    I2S0.sample_rate_conf.tx_bits_mod = 16;

    I2S0.out_link.addr = uint32_t(uintptr_t(&s_descs[0]));
    I2S0.out_link.start = 1;
    I2S0.conf.tx_start = 1;

    dac_i2s_enable();
    dac_output_enable(DAC_CHANNEL_1);
}

// The descriptor out_link_dscr names, two after the one being fetched (kDmaDscrAhead), or
// -1 if it is none of ours.
int dmaDscr()
{
    const uint32_t off = I2S0.out_link_dscr - uint32_t(uintptr_t(&s_descs[0]));
    const uint32_t i = off / sizeof(lldesc_t);
    return i < kDmaBufs ? int(i) : -1;
}

} // namespace

void audioBegin(AudioRing<kAudioRingSize>& ring)
{
    // By now VGA is running, so this is the proof: I2S1 is up and I2S0 is not.
    const uint32_t clocks = DPORT_REG_READ(DPORT_PERIP_CLK_EN_REG);
    const bool i2s0 = clocks & DPORT_I2S0_CLK_EN, i2s1 = clocks & DPORT_I2S1_CLK_EN;
    Serial.printf("audio: before init I2S0 %s, I2S1 %s\n", i2s0 ? "on" : "off", i2s1 ? "on" : "off");
    if (i2s0) {
        Serial.println("audio: I2S0 already in use, no sound");     // past fatalHalt: emulation goes on
        return;
    }

    static AudioFeed<kAudioRingSize> feed(ring, kStartFill, kHighFill);
    s_feed = &feed;
    startDma();
    Serial.printf("audio: GPIO25, %.1f Hz\n", 80e6 / kCyclesPerSample);

#ifdef VGA_STATS
    TaskHandle_t* const handle = &s_audioHandle;
#else
    TaskHandle_t* const handle = nullptr;
#endif
    if (xTaskCreatePinnedToCore(audioTask, "audio", kAudioStack, nullptr, kAudioPriority, handle, kAudioCore) != pdPASS)
        Serial.println("audio: cannot start task");
}

void audioTask(void*)
{
    // The ring has been full since long before output started.
    s_feed->restart();

    const int first = dmaDscr();
    int next = dmaFirstRefill(dmaFetching(first < 0 ? 0 : first, kDmaBufs), kDmaBufs);
#ifdef VGA_STATS
    int64_t lastPoll = esp_timer_get_time();
#endif
    for (;;) {
        const int dscr = dmaDscr();
        if (dscr >= 0) {
#ifdef VGA_STATS
            static int lastDscr;
            if (dscr < lastDscr) s_wraps.fetch_add(1, std::memory_order_relaxed);
            lastDscr = dscr;
            // Longer than that between polls, and a buffer may have been fetched again
            // before it was refilled.
            const int64_t now = esp_timer_get_time();
            if (now - lastPoll > int64_t((kDmaBufs - 1) * kDmaWords * kCyclesPerSample / 80.0))
                s_lateRefills.fetch_add(1, std::memory_order_relaxed);
            lastPoll = now;
#endif
            next = dmaRefill(next, dscr, kDmaBufs, [](int b) {
                s_feed->fill(s_words[b], kDmaWords, s_muted.load(std::memory_order_relaxed));
            });
        }
        vTaskDelay(kPollTicks);
    }
}

void audioMute(bool on)
{
    s_muted.store(on, std::memory_order_relaxed);
}

#ifdef VGA_STATS
void audioPrintStats(AudioRing<kAudioRingSize>& ring, uint32_t fillMin, uint32_t fillMax)
{
    Serial.printf("audio fill=%u..%u underruns=%u held=%u dropped=%u overflows=%u lateRefills=%u wraps=%u stackFree=%u\n",
                  unsigned(fillMin), unsigned(fillMax), unsigned(s_feed ? s_feed->underruns() : 0),
                  unsigned(s_feed ? s_feed->heldSamples() : 0), unsigned(s_feed ? s_feed->dropped() : 0),
                  unsigned(ring.overflows()), unsigned(s_lateRefills.load(std::memory_order_relaxed)),
                  unsigned(s_wraps.load(std::memory_order_relaxed)),
                  s_audioHandle ? unsigned(uxTaskGetStackHighWaterMark(s_audioHandle)) : 0u);
}
#endif
