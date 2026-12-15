// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/sd_disk.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The disk service: SD card sector I/O on core 0 for the emulated drives.
// ============================================================================

// The disk service. Core 1 hands one sector at a time to a task on core 0, which does
// the card I/O while the emulation keeps running. See docs/perf.md for what it costs.
//
// The hard disks (emu/vhd.h) come the same way, through a port of their own on the same
// queue, so a floppy request and a hard disk one can both be in flight.
//
// Who owns what:
// - The request's buffer is Wd1793::buf_ or Vhd::buf_, in this file's .bss (internal
//   RAM). Once submit() has taken it, core 1 stays off it until poll() has said true
//   (Wd1793 and Vhd keep ioBusy_ through a reset or a forced interrupt, and throw that
//   answer away themselves), so a reset never gets an old result and the task never
//   writes into a sector that is in use. There is no timeout: the card driver has its own.
// - Everything else here belongs to diskTask: backends, images (bar the fields core 1
//   reads once attached), cache. Other tasks reach them through the queue, whose order
//   means anything already in flight is finished first.
// - Core 1's view of a drive changes only in diskCore1Service().
//
// Nothing here makes diskTask wait for core 1, so it cannot deadlock with a pause: a
// request in flight finishes during it and its answer waits in the flag for the resume.
#include <Arduino.h>
#include <strings.h>
#include <cstdio>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "emu/jvc.h"
#include "emu/vhd.h"
#include "emu/wd1793.h"
#include "platform/platform.h"
#include "platform/sd_backend.h"
#include "platform/sector_cache.h"

using namespace emu;

namespace {

constexpr int kDiskCore = 0;
constexpr int kDrives = 4;
constexpr int kVhdUnits = Vhd::kUnits;
// Above input (2) and sysTask (1), which only wait a request longer; under FabGL's PS/2
// (5) and audio (6). The card driver waits on its SPI transfers: data blocks end in the SPI
// driver's interrupt, on core 0 where the card was mounted (docs/perf.md, `late` and the
// SPI interrupt), and short command exchanges are polled, during which anything under
// this task waits.
constexpr UBaseType_t kDiskPriority = 3;
constexpr uint32_t kDiskStack = 4096;       // long file names go on the stack: FATFS_LFN_STACK
constexpr TickType_t kFlushAfter = pdMS_TO_TICKS(500);
constexpr size_t kMaxPath = 128;

enum class MsgKind : uint8_t { Sector, VhdIo, FlushAll, Mount, Unmount, VhdMount, VhdUnmount, Print };

struct DiskMsg {
    MsgKind kind;
    DiskRequest req;            // Sector
    VhdRequest vreq;            // VhdIo
#ifdef VGA_STATS
    int64_t submitted;
#endif
};

// One floppy and one hard disk I/O from core 1, at most one from a caller holding
// s_callers, and at most one print-to-file operation (print_file.cpp waits for each one's
// answer before the next) can be queued: a full queue can't really happen, and if it did
// submit() says no and Wd1793 or Vhd tries again on the next emulated line, and the print
// job on the next pump wake, with nothing lost.
constexpr int kQueueDepth = 4;
StaticQueue_t s_queueCtl;
uint8_t s_queueStore[kQueueDepth * sizeof(DiskMsg)];
QueueHandle_t s_queue;

// Serialises callers of diskMount, diskUnmount, diskFlushAll. diskTask never takes it.
SemaphoreHandle_t s_callers;
SemaphoreHandle_t s_ctlDone;
struct {
    int drive;
    const char* path;
    char* err;
    size_t errLen;
    bool ok;
} s_ctl;

SdDiskBackend s_backends[kDrives];
DiskImage s_images[kDrives];
char s_paths[kDrives][kMaxPath];
// A .vhd is the bare sectors: no header, any size, so the backend is all there is.
SdDiskBackend s_vhdBackends[kVhdUnits];
char s_vhdPaths[kVhdUnits][kMaxPath];
SectorCache s_cache;
bool s_flushPending;
TickType_t s_flushSince;

#ifdef VGA_STATS
// Written on one core, read and reset by the printing task; a window edge can only blur.
struct Range {
    std::atomic<uint32_t> n{0}, sum{0}, max{0}, min{UINT32_MAX};
    void note(uint32_t v)
    {
        n.fetch_add(1, std::memory_order_relaxed);
        sum.fetch_add(v, std::memory_order_relaxed);
        if (v > max.load(std::memory_order_relaxed)) max.store(v, std::memory_order_relaxed);
        if (v < min.load(std::memory_order_relaxed)) min.store(v, std::memory_order_relaxed);
    }
};
Range s_latHit, s_latRead, s_latWrite, s_latSeen, s_flushUs;
std::atomic<uint32_t> s_failed{0}, s_refused{0}, s_worstAll{0};
TaskHandle_t s_diskHandle;
#endif
std::atomic<uint32_t> s_ffInternal{0}, s_ffFallback{0};

// The answer to one request: core 0 completes it, core 1 polls it.
class Answer {
public:
    // Core 1. Zero timeout: the queue's own spinlock is all it can wait for.
    bool send(DiskMsg& m)
    {
#ifdef VGA_STATS
        m.submitted = esp_timer_get_time();
        submitted_ = m.submitted;
#endif
        // The queue's critical section also publishes what core 1 put in the buffer.
        if (xQueueSend(s_queue, &m, 0) == pdTRUE) return true;
#ifdef VGA_STATS
        s_refused.fetch_add(1, std::memory_order_relaxed);
#endif
        return false;
    }

    // Core 1.
    bool poll(bool& ok)
    {
        // Acquire: pairs with complete(), so the sector is there before it's read.
        if (!done_.load(std::memory_order_acquire)) return false;
        ok = ok_;
        done_.store(false, std::memory_order_relaxed);
#ifdef VGA_STATS
        s_latSeen.note(uint32_t(esp_timer_get_time() - submitted_));
#endif
        return true;
    }

    // Core 0.
    void complete(bool ok)
    {
        ok_ = ok;
        done_.store(true, std::memory_order_release);
    }

private:
    std::atomic<bool> done_{false};
    bool ok_ = false;
#ifdef VGA_STATS
    int64_t submitted_ = 0;
#endif
};

class QueueDiskPort : public DiskPort {
public:
    bool submit(const DiskRequest& r) override
    {
        DiskMsg m{MsgKind::Sector, r, {}};
        return answer.send(m);
    }
    bool poll(bool& ok) override { return answer.poll(ok); }
    Answer answer;
};

class QueueVhdPort : public VhdPort {
public:
    bool submit(const VhdRequest& r) override
    {
        DiskMsg m{MsgKind::VhdIo, {}, r};
        return answer.send(m);
    }
    bool poll(bool& ok) override { return answer.poll(ok); }
    Answer answer;
};

QueueDiskPort s_port;
Wd1793 s_fdc(s_port);
QueueVhdPort s_vhdPort;
Vhd s_vhd(s_vhdPort);

// Mailbox to core 1; see diskCore1Service(). A floppy drive gets an image, a hard disk
// unit only mounted or not: its file stays on this side.
std::atomic<bool> s_swapPending{false};
int s_swapDrive;
DiskImage* s_swapImage;
bool s_swapVhd, s_swapVhdOn;

void core1Swap()
{
    s_swapPending.store(true, std::memory_order_release);
    while (s_swapPending.load(std::memory_order_acquire)) vTaskDelay(1);
}

void core1SetDrive(int drive, DiskImage* image)
{
    s_swapVhd = false;
    s_swapDrive = drive;
    s_swapImage = image;
    core1Swap();
}

void core1SetVhd(int unit, bool on)
{
    s_swapVhd = true;
    s_swapDrive = unit;
    s_swapVhdOn = on;
    core1Swap();
}

void markWritten(SdDiskBackend& b)
{
    if (b.dirty() && !s_flushPending) {
        s_flushPending = true;
        s_flushSince = xTaskGetTickCount();
    }
}

void flushOne(SdDiskBackend& b, uint8_t cacheDrive, const char* what, int n)
{
    if (!b.dirty()) return;
#ifdef VGA_STATS
    const int64_t t0 = esp_timer_get_time();
#endif
    b.flush();
#ifdef VGA_STATS
    s_flushUs.note(uint32_t(esp_timer_get_time() - t0));
#endif
    if (b.flushFailed()) {
        s_cache.invalidateDrive(cacheDrive);
        logPrintf("disk: flush failed on %s %d, recent writes may be lost\n", what, n);
    }
}

void flushAll()
{
    for (int u = 0; u < kVhdUnits; u++) flushOne(s_vhdBackends[u], uint8_t(kVhdCacheDrive + u), "hard disk", u);
    for (int d = 0; d < kDrives; d++) flushOne(s_backends[d], uint8_t(d), "drive", d);
    s_flushPending = false;
}

void closeDrive(int d)
{
    s_images[d].unmount();      // before the backend goes
    s_backends[d].flush();
    if (s_backends[d].flushFailed()) logPrintf("disk: flush failed on drive %d, recent writes may be lost\n", d);
    s_backends[d].close();
    s_cache.invalidateDrive(uint8_t(d));
    s_paths[d][0] = 0;
}

void closeVhd(int u)
{
    SdDiskBackend& b = s_vhdBackends[u];
    b.flush();
    if (b.flushFailed()) logPrintf("disk: flush failed on hard disk %d, recent writes may be lost\n", u);
    b.close();
    s_cache.invalidateDrive(uint8_t(kVhdCacheDrive + u));
    s_vhdPaths[u][0] = 0;
}

// Two open files on one image would each keep their own sector: across floppies and
// hard disks alike.
bool alreadyOpen(const char* full, char* err, size_t errLen)
{
    for (int o = 0; o < kDrives; o++) {
        if (strcasecmp(s_paths[o], full) == 0) {
            snprintf(err, errLen, "Already in drive %d", o);
            return true;
        }
    }
    for (int u = 0; u < kVhdUnits; u++) {
        if (strcasecmp(s_vhdPaths[u], full) == 0) {
            snprintf(err, errLen, "Already in hard disk %d", u);
            return true;
        }
    }
    return false;
}

const char* jvcReason(JvcError e)
{
    switch (e) {
    case JvcError::Empty:     return "empty";
    case JvcError::BadHeader: return "bad header";
    case JvcError::BadSize:   return "bad size";
    case JvcError::TooLarge:  return "too large";
    default:                  return "unknown";
    }
}

bool mountDrive(int d, const char* path, char* err, size_t errLen)
{
    closeDrive(d);
    char full[kMaxPath];
    if (snprintf(full, sizeof full, "%s%s", kSdMountPath, path) >= int(sizeof full)) {
        snprintf(err, errLen, "Path too long");
        return false;
    }
    if (alreadyOpen(full, err, errLen)) return false;
    if (!s_backends[d].open(full)) {
        snprintf(err, errLen, "Cannot open %s", path);
        return false;
    }
    if (!s_images[d].mount(&s_backends[d])) {
        snprintf(err, errLen, "Bad disk image: %s", jvcReason(s_images[d].lastError()));
        s_backends[d].close();
        return false;
    }
    strcpy(s_paths[d], full);
    return true;
}

bool mountVhd(int u, const char* path, char* err, size_t errLen)
{
    closeVhd(u);
    char full[kMaxPath];
    if (snprintf(full, sizeof full, "%s%s", kSdMountPath, path) >= int(sizeof full)) {
        snprintf(err, errLen, "Path too long");
        return false;
    }
    if (alreadyOpen(full, err, errLen)) return false;
    // MAME call_load takes any file: no header to check. A read-only one mounts, and
    // its writes answer $05.
    if (!s_vhdBackends[u].open(full)) {
        snprintf(err, errLen, "Cannot open %s", path);
        return false;
    }
    strcpy(s_vhdPaths[u], full);
    return true;
}

#ifdef VGA_STATS
void noteLatency(const DiskMsg& m, SectorResult res)
{
    const uint32_t us = uint32_t(esp_timer_get_time() - m.submitted);
    if (res == SectorResult::Hit) s_latHit.note(us);
    else if (res == SectorResult::Read) s_latRead.note(us);
    else if (res == SectorResult::Written) s_latWrite.note(us);
    else s_failed.fetch_add(1, std::memory_order_relaxed);
}
#endif

void serve(const DiskMsg& m)
{
    switch (m.kind) {
    case MsgKind::Sector: {
        const uint8_t d = m.req.drive;
        const SectorResult res = serveSector(s_cache, s_images[d], m.req);
        if (m.req.write) markWritten(s_backends[d]);
#ifdef VGA_STATS
        noteLatency(m, res);
#endif
        s_port.answer.complete(res != SectorResult::Failed);
        return;
    }
    case MsgKind::VhdIo: {
        const uint8_t u = m.vreq.unit;
        SdDiskBackend& b = s_vhdBackends[u];
        if (m.vreq.cmd == kVhdFlush) {
            flushOne(b, uint8_t(kVhdCacheDrive + u), "hard disk", u);
            s_vhdPort.answer.complete(true);
            return;
        }
        const SectorResult res = serveVhd(s_cache, b.isOpen() ? &b : nullptr, m.vreq);
        if (m.vreq.cmd == kVhdWrite) markWritten(b);
#ifdef VGA_STATS
        noteLatency(m, res);
#endif
        s_vhdPort.answer.complete(res != SectorResult::Failed);
        return;
    }
    case MsgKind::Print:
        // One operation of a print job (Task 71): a folder read step, an open, a 512-byte
        // write or a close. Its answer is print_file.cpp's, not s_ctlDone.
        printFileServe();
        return;
    case MsgKind::FlushAll:
        flushAll();
        break;
    case MsgKind::Mount:
        s_ctl.ok = mountDrive(s_ctl.drive, s_ctl.path, s_ctl.err, s_ctl.errLen);
        break;
    case MsgKind::Unmount:
        closeDrive(s_ctl.drive);
        s_ctl.ok = true;
        break;
    case MsgKind::VhdMount:
        s_ctl.ok = mountVhd(s_ctl.drive, s_ctl.path, s_ctl.err, s_ctl.errLen);
        break;
    case MsgKind::VhdUnmount:
        closeVhd(s_ctl.drive);
        s_ctl.ok = true;
        break;
    }
    xSemaphoreGive(s_ctlDone);
}

// Holding s_callers, so this is the only such message: the send can only wait on a sector.
bool control(MsgKind kind)
{
    const DiskMsg m{kind, {}, {}};
    xQueueSend(s_queue, &m, portMAX_DELAY);
    xSemaphoreTake(s_ctlDone, portMAX_DELAY);
    return s_ctl.ok;
}

bool takeCallers(uint32_t waitMs)
{
    const TickType_t t = waitMs == kDiskWaitForever ? portMAX_DELAY : pdMS_TO_TICKS(waitMs);
    return xSemaphoreTake(s_callers, t) == pdTRUE;
}

} // namespace

// ff_memalloc prefers PSRAM in this sdkconfig (FATFS_ALLOC_PREFER_EXTRAM), and it holds
// the volume's window and each open file's sector, so FATFS would be storing to PSRAM on
// core 0 for every sector. Whether the VGA interrupt's PSRAM cache fills can harm such a
// store is not established, and this way the question doesn't arise. --wrap in
// platformio.ini.
extern "C" void* __real_ff_memalloc(unsigned size);
extern "C" void* __wrap_ff_memalloc(unsigned size)
{
    void* p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (p) {
        s_ffInternal.fetch_add(size, std::memory_order_relaxed);
        return p;
    }
    s_ffFallback.fetch_add(size, std::memory_order_relaxed);
    return __real_ff_memalloc(size);
}

void diskTask(void*)
{
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (s_flushPending) {
            const TickType_t since = xTaskGetTickCount() - s_flushSince;
            wait = since >= kFlushAfter ? 0 : kFlushAfter - since;
        }
        DiskMsg m;
        if (xQueueReceive(s_queue, &m, wait) == pdTRUE) serve(m);
        if (s_flushPending && xTaskGetTickCount() - s_flushSince >= kFlushAfter) flushAll();
    }
}

void diskBegin(Coco3& machine)
{
    s_queue = xQueueCreateStatic(kQueueDepth, sizeof(DiskMsg), s_queueStore, &s_queueCtl);
    s_callers = xSemaphoreCreateMutex();
    s_ctlDone = xSemaphoreCreateBinary();
#ifdef VGA_STATS
    TaskHandle_t* const handle = &s_diskHandle;
#else
    TaskHandle_t* const handle = nullptr;
#endif
    if (!s_callers || !s_ctlDone ||
        xTaskCreatePinnedToCore(diskTask, "disk", kDiskStack, nullptr, kDiskPriority, handle, kDiskCore) != pdPASS)
        fatalHalt("Cannot start disk task");
    logPrintf("disk: FATFS buffers %u bytes internal, %u PSRAM\n",
                  unsigned(s_ffInternal.load(std::memory_order_relaxed)),
                  unsigned(s_ffFallback.load(std::memory_order_relaxed)));
    machine.fdc = &s_fdc;
    machine.attachVhd(&s_vhd);
}

void diskCore1Service()
{
    if (!s_swapPending.load(std::memory_order_acquire)) return;
    if (s_swapVhd) s_vhd.setMounted(s_swapDrive, s_swapVhdOn);
    else s_fdc.setDrive(s_swapDrive, s_swapImage);
    s_swapPending.store(false, std::memory_order_release);
}

bool diskMount(int drive, const char* path, char* errMsg, size_t errLen)
{
    if (drive < 0 || drive >= kDrives || !path) {
        snprintf(errMsg, errLen, "No such drive");
        return false;
    }
    xSemaphoreTake(s_callers, portMAX_DELAY);
    core1SetDrive(drive, nullptr);
    s_ctl.drive = drive;
    s_ctl.path = path;
    s_ctl.err = errMsg;
    s_ctl.errLen = errLen;
    const bool ok = control(MsgKind::Mount);
    if (ok) core1SetDrive(drive, &s_images[drive]);
    xSemaphoreGive(s_callers);
    return ok;
}

void diskUnmount(int drive)
{
    if (drive < 0 || drive >= kDrives) return;
    xSemaphoreTake(s_callers, portMAX_DELAY);
    core1SetDrive(drive, nullptr);
    s_ctl.drive = drive;
    control(MsgKind::Unmount);
    xSemaphoreGive(s_callers);
}

bool vhdMount(int unit, const char* path, char* errMsg, size_t errLen)
{
    if (unit < 0 || unit >= kVhdUnits || !path) {
        snprintf(errMsg, errLen, "No such hard disk");
        return false;
    }
    xSemaphoreTake(s_callers, portMAX_DELAY);
    core1SetVhd(unit, false);
    s_ctl.drive = unit;
    s_ctl.path = path;
    s_ctl.err = errMsg;
    s_ctl.errLen = errLen;
    const bool ok = control(MsgKind::VhdMount);
    if (ok) core1SetVhd(unit, true);
    xSemaphoreGive(s_callers);
    return ok;
}

void vhdUnmount(int unit)
{
    if (unit < 0 || unit >= kVhdUnits) return;
    xSemaphoreTake(s_callers, portMAX_DELAY);
    core1SetVhd(unit, false);
    s_ctl.drive = unit;
    control(MsgKind::VhdUnmount);
    xSemaphoreGive(s_callers);
}

bool diskFlushAll(uint32_t waitMs)
{
    // Not taken in time: nothing was sent and nothing touched. The mount or flush that holds
    // s_callers carries on alone, and the 500 ms flush in diskTask still runs.
    if (!takeCallers(waitMs)) return false;
    control(MsgKind::FlushAll);
    xSemaphoreGive(s_callers);
    return true;
}

bool diskPrintSubmit()
{
    if (!s_queue) return false;
    const DiskMsg m{MsgKind::Print, {}, {}};
    return xQueueSend(s_queue, &m, 0) == pdTRUE;
}

namespace {

// s_callers held: no mount, unmount or flush is under way. diskTask may be serving a sector
// meanwhile; size and dirty are then a moment stale at worst.
bool info(const char* full, const SdDiskBackend& b, char* path, size_t pathLen, uint32_t* bytes, bool* readOnly,
          bool* dirty)
{
    if (!full[0] || !b.isOpen()) return false;
    const size_t root = strlen(kSdMountPath);
    snprintf(path, pathLen, "%s", strncmp(full, kSdMountPath, root) == 0 ? full + root : full);
    *bytes = b.size();
    *readOnly = b.readOnly();
    *dirty = b.dirty();
    return true;
}

} // namespace

DiskQuery diskInfo(int drive, char* path, size_t pathLen, uint32_t* bytes, bool* readOnly, bool* dirty, uint32_t waitMs)
{
    if (drive < 0 || drive >= kDrives) return DiskQuery::Empty;
    if (!takeCallers(waitMs)) return DiskQuery::Busy;
    const bool on = info(s_paths[drive], s_backends[drive], path, pathLen, bytes, readOnly, dirty);
    xSemaphoreGive(s_callers);
    return on ? DiskQuery::Mounted : DiskQuery::Empty;
}

DiskQuery vhdInfo(int unit, char* path, size_t pathLen, uint32_t* bytes, bool* readOnly, bool* dirty, uint32_t waitMs)
{
    if (unit < 0 || unit >= kVhdUnits) return DiskQuery::Empty;
    if (!takeCallers(waitMs)) return DiskQuery::Busy;
    const bool on = info(s_vhdPaths[unit], s_vhdBackends[unit], path, pathLen, bytes, readOnly, dirty);
    xSemaphoreGive(s_callers);
    return on ? DiskQuery::Mounted : DiskQuery::Empty;
}

#ifdef VGA_STATS
static void printRange(const char* name, Range& r)
{
    const uint32_t n = r.n.exchange(0, std::memory_order_relaxed), sum = r.sum.exchange(0, std::memory_order_relaxed);
    const uint32_t max = r.max.exchange(0, std::memory_order_relaxed), min = r.min.exchange(UINT32_MAX, std::memory_order_relaxed);
    if (n) logPrintf(" %s=%u:%u/%u/%u", name, unsigned(n), unsigned(min), unsigned(sum / n), unsigned(max));
    else logPrintf(" %s=0", name);
}

void diskPrintStats()
{
    logPrint("disk");
    printRange("hit", s_latHit);
    printRange("read", s_latRead);
    printRange("write", s_latWrite);
    printRange("seen", s_latSeen);
    printRange("flush", s_flushUs);
    // t: the printing task's windows stretch under load, so calls per window aren't a rate.
    logPrintf(" failed=%u refused=%u stackFree=%u t=%lld\n", unsigned(s_failed.load(std::memory_order_relaxed)),
                  unsigned(s_refused.load(std::memory_order_relaxed)),
                  s_diskHandle ? unsigned(uxTaskGetStackHighWaterMark(s_diskHandle)) : 0u, esp_timer_get_time());
}
#endif
