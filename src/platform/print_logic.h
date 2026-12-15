// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/print_logic.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  Print to file (Task 71, docs/serial.md): the job state machine behind serial.cfg's
//  dest=file|both. Knows nothing of the board, so the native tests run it; print_file.cpp
//  drives it and runs its card operations on the disk task.
// ============================================================================

// A print job is the CoCo's output from its first byte to 5 s with none: one file each,
// /coco/print/PRINTnnn.TXT, nnn the first number from 001 to 999 that no file in the folder
// has at the job's first byte. Raw bytes, no translation.
//
//   Idle --first byte--> Scanning --list read--> Opening --open--> Open --5 s idle--> Closing --> Idle
//                            |                ^     | |              |  (writes 512 B chunks, the
//                            |                +-----+ | name there:  |   rest at the end)
//                            |               the next free number    |
//                            +-- 999 taken: Full -----+-- card error +
//                                          \________________________/
//                                                       v
//                                Dropping (bytes counted, never written) --5 s idle--> Idle
//
// The bytes wait in a ring the caller gives (PSRAM on the board); a byte that finds it full
// is dropped and counted, as is every byte of a job that hit 999 files or a card error. One
// card operation at a time: next() hands it out, done() takes its result.
//
// The file is not held open across the job (print_file.cpp): Open creates it, empty, and each
// Write opens it to append, writes and closes, so each chunk is on the card when it is done
// and no FATFS file slot is taken between writes. Close is then only the job's end.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace printjob {

constexpr int kMaxFiles = 999;
constexpr uint32_t kIdleMs = 5000;          // a job ends after this long with no byte
constexpr size_t kChunk = 512;              // a write: a card sector
constexpr int kScanStep = 64;               // directory entries a scan step reads at most
constexpr size_t kNameSize = 13;            // "PRINT001.TXT" and its NUL

// "PRINTnnn.TXT" in any case, nnn 001 to 999: nnn. Anything else: 0.
inline int fileNumber(const char* name)
{
    if (!name || strlen(name) != 12) return 0;
    static const char kPre[] = "PRINT", kExt[] = ".TXT";
    auto up = [](char c) { return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c; };
    for (int i = 0; i < 5; i++)
        if (up(name[i]) != kPre[i]) return 0;
    for (int i = 0; i < 4; i++)
        if (up(name[8 + i]) != kExt[i]) return 0;
    int n = 0;
    for (int i = 5; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9') return 0;
        n = n * 10 + (name[i] - '0');
    }
    return n >= 1 && n <= kMaxFiles ? n : 0;
}

inline void fileName(int n, char* out, size_t len) { snprintf(out, len, "PRINT%03d.TXT", n); }

// The numbers the folder's files take.
class Used {
public:
    void clear() { memset(bits_, 0, sizeof bits_); }
    void mark(int n)
    {
        if (n >= 1 && n <= kMaxFiles) bits_[n >> 3] |= uint8_t(1u << (n & 7));
    }
    void markName(const char* name) { mark(fileNumber(name)); }
    bool taken(int n) const { return n >= 1 && n <= kMaxFiles && (bits_[n >> 3] >> (n & 7) & 1); }
    // The lowest free number, or 0 when all 999 are taken.
    int firstFree() const
    {
        for (int n = 1; n <= kMaxFiles; n++)
            if (!taken(n)) return n;
        return 0;
    }

private:
    uint8_t bits_[kMaxFiles / 8 + 1] = {};
};

// A card operation. Scan: read the folder (made first if missing) into used(), kScanStep
// entries a step (a read error ends the list: Open's Exists covers a name it missed); first
// is the step that opens it. Open: create PRINTnnn.TXT (number), never over a file there.
// Write: data, len bytes to the end of file number. Close: the job's end.
enum class Op : uint8_t { None, Scan, Open, Write, Close };
// Ok; More (a scan step with entries left); Exists (Open: that name is there, so the next free
// number is tried); Failed (no card, a card error).
enum class Result : uint8_t { Ok, More, Exists, Failed };
struct Request {
    Op op = Op::None;
    bool first = false;
    int number = 0;
    const uint8_t* data = nullptr;
    size_t len = 0;
};
// For the log, one a job at most bar Opened then Closed: taken with takeEvent().
enum class Event : uint8_t { None, Opened, Closed, Full, Failed };
enum class State : uint8_t { Idle, Scanning, Opening, Open, Closing, Dropping };

class Job {
public:
    // The ring: cap bytes at buf. No ring (cap 0): every byte is dropped and counted.
    void attach(uint8_t* buf, size_t cap)
    {
        buf_ = buf;
        cap_ = buf ? cap : 0;
        rd_ = count_ = 0;
    }

    // The CoCo's bytes, at now (ms).
    void feed(const uint8_t* p, size_t n, uint32_t now)
    {
        if (!n) return;
        last_ = now;
        if (state_ == State::Dropping || !cap_) {
            drops_ += uint32_t(n);
            return;
        }
        const size_t take = n < cap_ - count_ ? n : cap_ - count_;
        drops_ += uint32_t(n - take);
        size_t wr = (rd_ + count_) % cap_;
        for (size_t done = 0; done < take;) {
            const size_t run = take - done < cap_ - wr ? take - done : cap_ - wr;
            memcpy(buf_ + wr, p + done, run);
            done += run;
            wr = (wr + run) % cap_;
        }
        count_ += take;
    }

    // The output went elsewhere: the job ends now, as if 5 s had gone by. What is in the
    // ring is still written first. Cleared when the job is over.
    void end() { ending_ = true; }

    // The next card operation, or Op::None: nothing to do, or one under way (done() not yet).
    Request next(uint32_t now)
    {
        if (busy_) return Request{};
        const bool idle = ending_ || uint32_t(now - last_) >= kIdleMs;
        Request q;
        switch (state_) {
        case State::Idle:
            if (!count_) {
                ending_ = false;
                return q;
            }
            used_.clear();
            state_ = State::Scanning;
            q.op = Op::Scan;
            q.first = true;
            break;
        case State::Scanning:
            q.op = Op::Scan;
            break;
        case State::Opening:
            q.op = Op::Open;
            q.number = number_;
            break;
        case State::Open:
            if (count_ >= kChunk || (count_ && idle)) {
                q.op = Op::Write;
                q.number = number_;
                q.data = buf_ + rd_;
                size_t len = count_ < kChunk ? count_ : kChunk;
                if (len > cap_ - rd_) len = cap_ - rd_;
                q.len = len;
            } else if (idle) {
                state_ = State::Closing;
                q.op = Op::Close;
            }
            break;
        case State::Closing:
            q.op = Op::Close;
            break;
        case State::Dropping:
            if (idle) {
                state_ = State::Idle;
                ending_ = false;
            }
            return q;
        }
        if (q.op != Op::None) {
            busy_ = true;
            req_ = q;
        }
        return q;
    }

    // The result of what next() handed out.
    void done(Result r)
    {
        if (!busy_) return;
        busy_ = false;
        switch (req_.op) {
        case Op::Scan:
            if (r == Result::More) return;
            if (r == Result::Failed) return fail(false);
            return pickNumber();
        case Op::Open:
            if (r == Result::Exists) {
                // Missed by the scan (a read error cut it short): the next free one, never a
                // rescan. Bounded: each try marks one more of the 999.
                used_.mark(number_);
                return pickNumber();
            }
            if (r != Result::Ok) return fail(false);
            fileName(number_, name_, sizeof name_);
            bytes_ = 0;
            full_ = error_ = false;
            state_ = State::Open;
            event_ = Event::Opened;
            return;
        case Op::Write:
            if (r != Result::Ok) return fail(true);
            rd_ = (rd_ + req_.len) % cap_;
            count_ -= req_.len;
            bytes_ += uint32_t(req_.len);
            return;
        case Op::Close:
            if (closeFailed_) {
                closeFailed_ = false;
                return drop();
            }
            if (r != Result::Ok) {
                error_ = true;
                event_ = Event::Failed;
            } else {
                event_ = Event::Closed;
            }
            state_ = State::Idle;
            return;
        default:
            return;
        }
    }

    // The settings changed (Output, Port): the last job's full and error no longer stand.
    void clearFlags() { full_ = error_ = false; }

    Event takeEvent()
    {
        const Event e = event_;
        event_ = Event::None;
        return e;
    }

    State state() const { return state_; }
    bool busy() const { return busy_; }
    // A job under way, from its first byte to its end.
    bool active() const { return state_ != State::Idle || count_; }
    // The file now, or the last one ("" before the first).
    const char* name() const { return name_; }
    // Bytes written to name().
    uint32_t fileBytes() const { return bytes_; }
    // Bytes dropped since the start: the ring full, 999 files, a card error.
    uint32_t drops() const { return drops_; }
    // The last job found 999 files / had a card error; cleared when a file opens.
    bool full() const { return full_; }
    bool error() const { return error_; }
    size_t pending() const { return count_; }
    // The scan's list: the disk task fills it during a Scan, and only then.
    Used& used() { return used_; }
    int number() const { return number_; }

private:
    // After the scan, or a name found there at Open: the first free number, or Full.
    void pickNumber()
    {
        number_ = used_.firstFree();
        if (!number_) {
            full_ = true;
            event_ = Event::Full;
            return drop();
        }
        full_ = false;
        state_ = State::Opening;
    }
    // A card error: the job's bytes go nowhere until it ends. open: a file is open, closed first.
    void fail(bool open)
    {
        error_ = true;
        event_ = Event::Failed;
        dropRing();
        if (open) {
            closeFailed_ = true;
            state_ = State::Closing;
        } else {
            state_ = State::Dropping;
        }
    }
    void drop()
    {
        dropRing();
        state_ = State::Dropping;
    }
    void dropRing()
    {
        drops_ += uint32_t(count_);
        rd_ = count_ = 0;
    }

    uint8_t* buf_ = nullptr;
    size_t cap_ = 0, rd_ = 0, count_ = 0;
    State state_ = State::Idle;
    bool busy_ = false, ending_ = false, full_ = false, error_ = false, closeFailed_ = false;
    Request req_;
    Event event_ = Event::None;
    uint32_t last_ = 0, bytes_ = 0, drops_ = 0;
    int number_ = 0;
    char name_[kNameSize] = "";
    Used used_;
};

} // namespace printjob
