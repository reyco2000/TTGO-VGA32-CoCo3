// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/print_file.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Print to file (Task 71, docs/serial.md): serial.cfg's dest=file|both. The serial pump
//  (sysTask) feeds the CoCo's bytes to a print job (print_logic.h); its card operations run
//  on the disk task, one at a time, in the same queue as the CoCo's own disk I/O.
// ============================================================================

// Who owns what:
// - s_job, s_req (when no operation is queued), s_queued, s_haveReq: sysTask, through the
//   pump (printFileFeed, printFileTick).
// - s_fd, s_dir: diskTask, in printFileServe.
// - s_req while queued, and s_job.used() during a Scan: diskTask reads and fills them; sysTask
//   doesn't touch them until s_answered says the operation is over. The queue's critical
//   section publishes s_req one way, s_answered's release store the result the other.
// - s_status: a copy for the debug API and the menu, under s_statusMux.
//
// Why the disk task: a card write can take a while (a slow card, the FAT lock behind a CoCo
// sector), and the pump must keep draining core 1's 256-byte TX ring meanwhile. The disk task
// serves one request at a time from its queue, so the CoCo's next sector waits for one print
// operation at most, never for a whole job. The bytes wait in a 4 KB ring in PSRAM.
#include <Arduino.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "platform/platform.h"
#include "platform/print_logic.h"

using namespace printjob;

namespace {

constexpr size_t kRingSize = 4096;      // 4.2 s at 9600 baud for a card that stalls

Job s_job;
Request s_req;
bool s_haveReq;             // s_req came from next() but the queue had no room: sent next wake
bool s_queued;              // s_req is the disk task's until s_answered
std::atomic<bool> s_answered{false};
Result s_result;

int s_fd = -1;
DIR* s_dir;

PrintFileStatus s_status;
portMUX_TYPE s_statusMux = portMUX_INITIALIZER_UNLOCKED;

const char* printDir(char* out, size_t n)
{
    snprintf(out, n, "%s/coco/print", kSdMountPath);
    return out;
}

// --- the disk task's side ---------------------------------------------------

// The folder made if missing (mkdir is not recursive: /coco first), then read kScanStep
// entries a step. An end of the list and a read error look the same to readdir: either way
// the open below never goes over a file there (O_EXCL).
Result scanStep(bool first, Used& used)
{
    char dir[40];
    printDir(dir, sizeof dir);
    if (first) {
        if (s_dir) closedir(s_dir);
        char coco[32];
        snprintf(coco, sizeof coco, "%s/coco", kSdMountPath);
        mkdir(coco, 0777);
        mkdir(dir, 0777);
        s_dir = opendir(dir);
    }
    if (!s_dir) return Result::Failed;
    for (int k = 0; k < kScanStep; k++) {
        const dirent* e = readdir(s_dir);
        if (!e) {
            closedir(s_dir);
            s_dir = nullptr;
            return Result::Ok;
        }
        if (e->d_type != DT_DIR) used.markName(e->d_name);
    }
    return Result::More;
}

Result openFile(int number)
{
    if (s_fd >= 0) close(s_fd);
    char dir[40], path[56], name[kNameSize];
    fileName(number, name, sizeof name);
    snprintf(path, sizeof path, "%s/%s", printDir(dir, sizeof dir), name);
    // O_EXCL: FATFS's FA_CREATE_NEW, so a file there is never written over.
    s_fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    return s_fd >= 0 ? Result::Ok : Result::Failed;
}

// The data is in PSRAM: the card driver copies each sector through a DMA-capable buffer of
// its own on the way out (sdmmc_write_sectors), as for any buffer that isn't.
Result writeFile(const uint8_t* data, size_t len)
{
    return s_fd >= 0 && write(s_fd, data, len) == ssize_t(len) ? Result::Ok : Result::Failed;
}

Result closeFile()
{
    if (s_fd < 0) return Result::Failed;
    const int rc = close(s_fd);         // f_close: the data, the FAT and the directory entry
    s_fd = -1;
    return rc == 0 ? Result::Ok : Result::Failed;
}

// --- the pump's side ----------------------------------------------------------

void publish()
{
    PrintFileStatus st;
    st.job = s_job.active();
    st.full = s_job.full();
    st.error = s_job.error();
    st.bytes = s_job.fileBytes();
    st.drops = s_job.drops();
    snprintf(st.file, sizeof st.file, "%s", s_job.name());
    portENTER_CRITICAL(&s_statusMux);
    s_status = st;
    portEXIT_CRITICAL(&s_statusMux);
}

// One line a job when it opens and when it closes, and one at most when it fails or the
// folder is full.
void logEvent(Event e, Op op)
{
    switch (e) {
    case Event::Opened:
        logPrintf("print: job started, /coco/print/%s\n", s_job.name());
        break;
    case Event::Closed:
        logPrintf("print: %s closed, %u bytes\n", s_job.name(), unsigned(s_job.fileBytes()));
        break;
    case Event::Full:
        logPrintf("print: /coco/print has PRINT001-PRINT%03d.TXT, the job's bytes are dropped\n", kMaxFiles);
        break;
    case Event::Failed:
        logPrintf("print: %s, the job's bytes are dropped (%u dropped since boot)\n",
                  op == Op::Scan    ? "no card or cannot read /coco/print"
                  : op == Op::Open  ? "cannot create the file"
                  : op == Op::Write ? "card write failed"
                                    : "card close failed, the file may be short",
                  unsigned(s_job.drops()));
        break;
    default:
        break;
    }
}

} // namespace

void printFileBegin()
{
    static bool done;
    if (done) return;
    done = true;
    auto* buf = static_cast<uint8_t*>(heap_caps_malloc(kRingSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    s_job.attach(buf, kRingSize);
    if (!buf) logPrintln("print: no PSRAM for the print buffer, printing to a file drops every byte");
    publish();
}

void printFileFeed(const uint8_t* p, size_t n) { s_job.feed(p, n, millis()); }

void printFileTick(bool toFile)
{
    // The disk task is above sysTask on core 0, so a request queued is often served before
    // the send returns: a few rounds take its answer and hand out the next at once.
    for (int round = 0; round < 4; round++) {
        if (s_queued) {
            if (!s_answered.load(std::memory_order_acquire)) break;
            s_answered.store(false, std::memory_order_relaxed);
            s_queued = false;
            const Op op = s_req.op;
            s_job.done(s_result);
            logEvent(s_job.takeEvent(), op);
        }
        if (!toFile && s_job.active()) s_job.end();
        if (!s_haveReq) {
            s_req = s_job.next(millis());
            s_haveReq = s_req.op != Op::None;
        }
        if (!s_haveReq || !diskPrintSubmit()) break;
        s_haveReq = false;
        s_queued = true;
    }
    publish();
}

PrintFileStatus printFileStatus()
{
    portENTER_CRITICAL(&s_statusMux);
    const PrintFileStatus st = s_status;
    portEXIT_CRITICAL(&s_statusMux);
    return st;
}

void printFileServe()
{
    Result r = Result::Failed;
    switch (s_req.op) {
    case Op::Scan:  r = scanStep(s_req.first, s_job.used()); break;
    case Op::Open:  r = openFile(s_req.number); break;
    case Op::Write: r = writeFile(s_req.data, s_req.len); break;
    case Op::Close: r = closeFile(); break;
    default: break;
    }
    s_result = r;
    s_answered.store(true, std::memory_order_release);
}
