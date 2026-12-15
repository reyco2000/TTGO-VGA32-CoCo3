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
// - s_dir, s_path, s_coco: diskTask, in printFileServe. No file is held open between
//   operations (print_logic.h).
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

DIR* s_dir;
// diskTask's path buffers: static, not on its 4 KB stack, which the FATFS calls below need
// (a readdir puts a FILINFO and the long-name buffer there).
char s_path[48];
char s_coco[24];

PrintFileStatus s_status;
portMUX_TYPE s_statusMux = portMUX_INITIALIZER_UNLOCKED;
// Set by serialConfigApply (inputTask), taken by printFileTick (sysTask): the last job's
// full and error flags no longer stand.
std::atomic<bool> s_settingsChanged{false};

// s_path: the folder, or a file in it.
const char* printPath(int number)
{
    const int n = snprintf(s_path, sizeof s_path, "%s/coco/print", kSdMountPath);
    if (number) {
        s_path[n] = '/';
        fileName(number, s_path + n + 1, sizeof s_path - size_t(n) - 1);
    }
    return s_path;
}

// --- the disk task's side ---------------------------------------------------

// The folder made if missing (mkdir is not recursive: /coco first), then read kScanStep
// entries a step. An end of the list and a read error look the same to readdir: either way
// the open below never goes over a file there (O_EXCL), and a name it finds there sends the
// job to the next free number (Result::Exists).
Result scanStep(bool first, Used& used)
{
    if (first) {
        if (s_dir) closedir(s_dir);
        snprintf(s_coco, sizeof s_coco, "%s/coco", kSdMountPath);
        mkdir(s_coco, 0777);
        mkdir(printPath(0), 0777);
        s_dir = opendir(s_path);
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

// The file is made, empty, and closed at once: O_EXCL is FATFS's FA_CREATE_NEW, so a file
// there is never written over (EEXIST: Exists, the job tries the next number).
Result openFile(int number)
{
    const int fd = open(printPath(number), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return errno == EEXIST ? Result::Exists : Result::Failed;
    return close(fd) == 0 ? Result::Ok : Result::Failed;
}

// Open to append, write, close: the file holds one of FATFS's kSdMaxFiles slots only for this
// one operation, and the chunk is on the card (data, FAT and directory entry) once it returns.
// The data is in PSRAM: a whole sector goes from it straight to the card driver, which copies
// it through a 512-byte DMA-capable buffer it allocates from the internal heap
// (sdmmc_write_sectors); with no heap for that, the write fails and the job's bytes are
// dropped, with one log line.
Result writeFile(int number, const uint8_t* data, size_t len)
{
    const int fd = open(printPath(number), O_WRONLY | O_APPEND);
    if (fd < 0) return Result::Failed;
    const bool wrote = write(fd, data, len) == ssize_t(len);
    const bool closed = close(fd) == 0;
    return wrote && closed ? Result::Ok : Result::Failed;
}

// --- the pump's side ----------------------------------------------------------

void publish()
{
    PrintFileStatus st;
    st.job = s_job.active();
    switch (s_job.state()) {
    case State::Scanning: st.state = "scanning"; break;
    case State::Opening:  st.state = "opening"; break;
    case State::Open:
    case State::Closing:  st.state = "open"; break;
    default:              st.state = s_job.full() ? "full" : s_job.error() ? "error" : "idle"; break;
    }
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
                  : op == Op::Write ? "card write failed (or no internal heap for its DMA buffer)"
                                    : "card error",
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
    if (s_settingsChanged.exchange(false, std::memory_order_relaxed)) s_job.clearFlags();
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

void printFileSettingsChanged() { s_settingsChanged.store(true, std::memory_order_relaxed); }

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
    case Op::Write: r = writeFile(s_req.number, s_req.data, s_req.len); break;
    case Op::Close: r = Result::Ok; break;      // each write closed its file: nothing held
    default: break;
    }
    s_result = r;
    s_answered.store(true, std::memory_order_release);
}
