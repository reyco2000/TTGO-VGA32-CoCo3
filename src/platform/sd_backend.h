// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/sd_backend.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  A disk image in a file, through POSIX calls.
// ============================================================================

// A disk image in a file: POSIX calls only, which on the board are ESP-IDF's VFS over
// FATFS, so test/test_disk_service runs it natively against real files.
//
// Not buffered here. FATFS keeps one 512-byte sector per open file, so a write that
// returned is in the file as read back through this object, and reaches the card when
// FATFS moves off that sector or at flush(). A card error found then sticks to the open
// file in FATFS, and every later call on it fails until close().
#pragma once
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdint>
#include "emu/disk_backend.h"

class SdDiskBackend : public emu::DiskBackend {
public:
    ~SdDiskBackend() override { close(); }

    // Read-only if the file cannot be opened for writing. On FAT that is the RO attribute:
    // f_open gives FR_DENIED, which newlib sees the same way for fopen "r+" and O_RDWR.
    bool open(const char* path)
    {
        close();
        fd_ = ::open(path, O_RDWR);
        ro_ = false;
        if (fd_ < 0) {
            fd_ = ::open(path, O_RDONLY);
            ro_ = true;
        }
        if (fd_ < 0) return false;
        struct stat st;
        if (::fstat(fd_, &st) != 0 || !S_ISREG(st.st_mode)) {
            close();
            return false;
        }
        size_ = uint32_t(st.st_size);
        return true;
    }

    void close()
    {
        if (fd_ < 0) return;
        flush();
        ::close(fd_);
        fd_ = -1;
        size_ = 0;
        ro_ = false;
        dirty_ = false;
        flushFailed_ = false;
    }

    // Everything answered as written is on the card once this returns with no failure.
    void flush()
    {
        if (fd_ < 0 || !dirty_) return;
        dirty_ = false;
        if (::fsync(fd_) != 0) flushFailed_ = true;
    }

    bool isOpen() const { return fd_ >= 0; }
    bool dirty() const { return dirty_; }
    // Writes already answered as good may be lost. Stays set until close().
    bool flushFailed() const { return flushFailed_; }

    uint32_t size() const override { return size_; }

    bool readAt(uint32_t off, uint8_t* buf, uint32_t len) override
    {
        if (fd_ < 0 || uint64_t(off) + len > size_) return false;
        return ::lseek(fd_, off_t(off), SEEK_SET) == off_t(off) && ::read(fd_, buf, len) == ssize_t(len);
    }

    // A write past the end extends the file, with zeros in any gap: FATFS leaves the
    // bytes of a seek past the end undefined.
    bool writeAt(uint32_t off, const uint8_t* buf, uint32_t len) override
    {
        if (fd_ < 0 || ro_ || flushFailed_) return false;
        dirty_ = true;
        if (off > size_ && !fillTo(off)) return false;
        if (::lseek(fd_, off_t(off), SEEK_SET) != off_t(off) || ::write(fd_, buf, len) != ssize_t(len)) return false;
        if (off + len > size_) size_ = off + len;
        return true;
    }

    // Cached at open: called on the emulation core, so it must not touch the card.
    bool readOnly() const override { return ro_; }

private:
    bool fillTo(uint32_t off)
    {
        static const uint8_t zeros[64] = {};
        if (::lseek(fd_, off_t(size_), SEEK_SET) != off_t(size_)) return false;
        while (size_ < off) {
            const uint32_t n = off - size_ < sizeof zeros ? off - size_ : uint32_t(sizeof zeros);
            if (::write(fd_, zeros, n) != ssize_t(n)) return false;
            size_ += n;
        }
        return true;
    }

    int fd_ = -1;
    uint32_t size_ = 0;
    bool ro_ = false, dirty_ = false, flushFailed_ = false;
};
