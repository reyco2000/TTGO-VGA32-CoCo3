// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/log.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The firmware's log lines (Task 70): to the console (UART0) as before, and into a small
//  ring in PSRAM that the debug API serves (/api/log). Muted while the CoCo's serial port
//  owns the console (serial.cfg port=on, dest=console or both): then only the ring gets them.
// ============================================================================

// Every log line in src/platform goes through these, never Serial.print* directly: the serial
// pump (serial_port.cpp) is the only other writer of UART0. Any core 0 task, never an
// interrupt and never core 1. Lines are formatted into a buffer of kLogLineMax bytes; a
// longer one is cut there. A mutex keeps lines whole between tasks.
#pragma once
#include <cstddef>
#include <cstdint>

constexpr size_t kLogLineMax = 320;
constexpr size_t kLogRingSize = 4096;       // PSRAM

// Once, first thing in sysTask: the mutex and the ring (no PSRAM: no ring, logs still go out).
void logInit();
void logPrintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logPrint(const char* s);
void logPrintln(const char* s = "");
void logWrite(const uint8_t* p, size_t n);
// To the console only, never the ring, and nothing while muted: for bulk output a person asked
// for (the Debug screen's Print), which would otherwise push the real log lines out of the ring.
void logConsolePrintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Waits for the console to send what it holds (nothing to wait for while muted).
void logFlush();
// On: lines skip UART0 (the ring still gets them) and ESP-IDF's own log is set to none. Off:
// back to UART0, and ESP-IDF's log to the build's default level.
void logSetMuted(bool on);
bool logMuted();
// The ring's text, oldest first from a line start, into out (max bytes, no NUL); its length.
size_t logRingRead(char* out, size_t max);
