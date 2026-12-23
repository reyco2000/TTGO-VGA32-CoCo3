// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/platform.h
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  What the platform files share. Only src/platform includes this: src/emu must
//  stay free of Arduino and ESP-IDF.
// ============================================================================
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include "emu/coco3.h"
#include "emu/keymap.h"
#include "emu/palette.h"
#include "platform/debug_logic.h"
#include "platform/dw_logic.h"
#include "platform/halt_logic.h"
#include "platform/input_logic.h"
#include "platform/log.h"
#include "platform/menu_logic.h"
#include "platform/net_config.h"
#include "platform/serial_logic.h"
#include "platform/wifi_logic.h"

extern emu::Coco3 g_machine;

// --- main.cpp ---------------------------------------------------------------
// Ask with pauseHold (below), then wait for g_paused: emuTask stops between frames and
// stays stopped until the request is cleared. Time spent paused is not owed.
// g_paused still reads true for a moment after the request is cleared; a request
// made then takes that as its acknowledgement, which is safe: emuTask looks at the
// request again after clearing g_paused and runs no frame while it is set.
extern std::atomic<bool> g_pauseRequest, g_paused;
// Any core: emuTask resets the machine before its next frame. Ask with
// menuRequestReset() (menu_logic.h, with kResetNone/Soft/Hard): of two requests in
// the same frame, a hard one wins.
extern std::atomic<int> g_resetRequest;
// The RAM size, kBlockCount (512K) or kMaxBlockCount (2 MB), that emuTask gives the
// machine at its next hard reset. Store it before the reset request: that store's
// release publishes it. Power-on 512K, and not kept anywhere across a power cycle.
extern std::atomic<uint32_t> g_ramBlocks;
// The same for the CPU, emu::CpuModel::MC6809 (power-on) or HD6309. Never saved.
extern std::atomic<emu::CpuModel> g_cpuModel;
void emuTask(void*);
// Who holds the pause (debug_logic.h): the menu and the debug API each take and drop their
// own, and g_pauseRequest is on while either holds it, so closing the menu does not end an API
// pause nor /api/resume one under the open menu. Any task; the only writer of g_pauseRequest.
// Waiting for g_paused afterwards is the caller's, as above.
void pauseHold(PauseOwner who, bool on);
bool pauseHeld(PauseOwner who);
// Any core: the RAM blocks and the CPU the machine runs now, as of its last reset (g_ramBlocks
// and g_cpuModel are what the next hard reset takes).
void emuMachineNow(uint32_t* blocks, bool* hd6309);
// Core 1 only (a debugRunOnCore1 function): the CPU cycles run since boot, at the last frame's end.
uint64_t emuCpuCycles();
// Any core: a reset asked for (menuRequestReset) is not yet done. A hard reset is done once its
// RAM clear is (emuTask runs it paced, paused or running: about 0.6 s at 2 MB). Once false,
// emuMachineNow and the machine have it, RAM included.
bool emuResetPending();
// Hard resets core 1 has taken since power-on (a dump compares it with its start).
uint32_t emuResetCount();

// --- task_pin.cpp -----------------------------------------------------------
// Prints the tasks asked for with no core (FabGL's are), which it put on core 0.
void taskPinReport();

// --- input_ps2.cpp ----------------------------------------------------------
// Call from core 0, with emuTask running or not. Centres the joysticks, looks for both
// devices, reports them on Serial and starts inputTask. Up to a few seconds with
// devices missing, never a hang. A device plugged in later is not looked for again.
void inputBegin(emu::Coco3&, emu::KeyMapper&);
void inputTask(void*);
// Any core, taking effect in inputTask within a few ms: which stick the mouse drives,
// and the key mapping mode (held keys stay as they were). Default right, Symbol.
void inputSetMouseLeftJoystick(bool left);
void inputSetKeyMapMode(emu::KeyMapMode mode);
// Any core, within a few ms: the keyboard stick (arrows, Right Ctrl and Right Alt), off or on
// the right or left stick (kKeyJoyOff, kKeyJoyRight, kKeyJoyLeft; anything else is off).
// While on, those keys go to the stick only. inputKeyJoystick is what was set last.
void inputSetKeyJoystick(uint8_t mode);
uint8_t inputKeyJoystick();
// Any core, within a few ms: the layout of the physical keyboard. Symbol mode only, the
// task keeps the US layout in Positional mode. inputLanguage is what was set last.
void inputSetLanguage(emu::KbdLang lang);
emu::KbdLang inputLanguage();
// /sdcard/coco/keyboard.cfg: the language, the keyboard stick and the Key Mapper's bindings.
// Load runs on inputTask at its start (missing or bad file: US, stick off, no bindings, one
// line on Serial) and applies the language and the stick; save is from the menu and is false
// on any failure. Save blocks the input task on the SD card (a few writes and a rename).
emu::KbdLang keyboardConfigLoad();
bool keyboardConfigSave(emu::KbdLang lang, uint8_t keyJoy);
// inputTask's key bindings. Read and written from inputTask only (the menu runs there).
emu::KeyRemap& inputRemap();
// False for the keys the platform keeps: F3, F11, F12, both Shifts, Esc, Delete.
bool inputBindable(uint16_t vk);
// FabGL's name of a virtual key without its VK_ ("HASH", "F7"), "KEY <n>" past its table.
// Good until the next call.
const char* inputKeyName(uint16_t vk);
// The debug API's keys, from any core 0 task: queued (8 deep; false if full), then
// inputTask presses vk (a FabGL VirtualKey) with LSHIFT and/or LCTRL around it when asked,
// holds it about 2 frames, releases it and leaves as long again before the next. It goes
// the way a PS/2 key goes (the menu while it is open, else the CoCo).
bool inputInjectKey(uint16_t vk, bool shift, bool ctrl);
#ifdef VGA_STATS
void inputPrintStats();         // one line to Serial per call
#endif

// --- menu.cpp ---------------------------------------------------------------
// All from inputTask, which is what drives the menu: it keeps draining the keyboard and
// mouse with the menu open, and KeyFeed and KeyMapper stay its own. A slow step (the
// listing, a new disk, a mount) holds up only that task, and FabGL's queue keeps the keys
// meanwhile.
//
// menuOpen pauses the machine at a frame boundary, holds the sound, flushes the disks and
// shows the menu. The caller then clears its held keys. menuKey takes each key press
// (first false for a typematic repeat), and when menuActive goes false the menu has shut:
// the machine runs again with no time owed.
//
// The overlay: the menu is the pixel overlay (vgaSetPixelOverlay), the whole picture while
// it is up; it does not open if vgaPixelBuffer() is null. The perf overlay keeps its on/off
// state underneath, F11 or the Setup row changing it, and comes back on close.
//
// Swapping a disk: a write the machine has assembled but not yet sent to the disk service
// lands on the image then in the drive, as it would on a real floppy with a disk changed
// mid-write. No warning is given.
void menuOpen();
void menuKey(MenuKey key, bool first);
// The Key Mapper's Capture and Test screens want every key but Esc, Delete and F3 raw (once
// a press, not for a repeat): see MenuModel::rawKey. describe is what the key types.
bool menuWantsRawKey();
void menuRawKey(uint16_t id, uint16_t vk, bool bindable, const char* name, const char* describe);
// The WiFi screen's name and password entry wants every key but F3 as text (menuRoute in
// input_logic.h): ascii is what the keyboard's layout makes of it (FabGL), first false for
// a typematic repeat. See MenuModel::textKey.
bool menuWantsText();
void menuTextKey(TextKey key, uint8_t ascii, bool first);
bool menuActive();
// A debugRunOnCore1 function, ctx a DebugState (menu_debug.h): the CPU registers, the GIME's
// FF90-FF9F, the MMU and the palette, as the Debug screen's Status page shows them.
void menuStateOnCore1(void* ctx);
// Now and then while the menu is open (inputTask's loop calls it every pass): repaints the
// Network screen's WiFi row (and the Network tile's badge) when the state has changed. Cheap when shut or too soon.
// While the Debug screen's RAM dump runs, every pass writes one step of it (8K of memory) to the card.
void menuPoll();

// --- audio_out.cpp ----------------------------------------------------------
// Call from core 0, once, after vgaBegin: starts I2S0 on GPIO25 and audioTask, which
// takes samples from the ring. No interrupts. Past fatalHalt, so a failure only logs.
void audioBegin(emu::AudioRing<emu::kAudioRingSize>&);
void audioTask(void*);
// Any core: while on, the output holds its last level, so turning it on makes no thump, and
// samples are still taken and thrown away. Meant for a paused machine: off again, it waits
// for the ring to fill as it did at the start.
void audioMute(bool on);
#ifdef VGA_STATS
void audioPrintStats(emu::AudioRing<emu::kAudioRingSize>&, uint32_t fillMin, uint32_t fillMax);
#endif

// --- sd_disk.cpp ------------------------------------------------------------
// Call from core 0, once, after the card is mounted and before machine.reset(): starts
// diskTask on core 0 and gives the machine its floppy controller and its two virtual hard
// disks (emu/vhd.h), all drives empty.
void diskBegin(emu::Coco3& machine);
void diskTask(void*);
// emuTask calls this between frames and while paused: drive changes reach the controller
// here. Costs one atomic load when there are none.
void diskCore1Service();
// These five: from core 0, not from diskTask, with emuTask started, and paused or not.
// They wait for the request in flight, then the card, and for mount and unmount also for
// the next frame boundary or pause tick, so up to about a frame plus the card's time.
// A request still queued for the old image finishes on it first.
//
// path is relative to the volume, like kDiskDir + name. On failure the drive is left empty
// and errMsg has one line for the user. An image in two drives at once is refused, hard
// disks included. At most kSdMaxFiles (rom_loader.cpp) images can be open.
bool diskMount(int drive, const char* path, char* errMsg, size_t errLen);
void diskUnmount(int drive);    // flush + close
// The same for hard disk unit 0 or 1 and a .vhd: any file mounts (MAME checks nothing),
// and a read-only one answers its writes with $05. Not kept across a power cycle.
bool vhdMount(int unit, const char* path, char* errMsg, size_t errLen);
void vhdUnmount(int unit);      // flush + close
constexpr uint32_t kDiskWaitForever = UINT32_MAX;
// Writes are flushed within 500 ms of the first one since the last flush. A mount, unmount
// or flush in progress is waited for, up to waitMs (forever by default): false, and nothing
// sent to the disk task, if it is still going then.
bool diskFlushAll(uint32_t waitMs = kDiskWaitForever);
// print_file.cpp's printFileTick (sysTask) only: queue its card operation for the disk task,
// which runs printFileServe() in turn with the CoCo's sectors. Never waits: false if the
// queue is full, or before diskBegin.
bool diskPrintSubmit();
// What a drive holds now, for the debug API and the menu: Empty, or Mounted with its path on
// the volume (as diskMount takes it), size in bytes, read-only, and written but not yet
// flushed. Any core 0 task but diskTask. A mount, unmount or flush in progress is waited
// for, up to waitMs (forever by default): Busy, and nothing filled in, if it is still going.
enum class DiskQuery : uint8_t { Empty, Mounted, Busy };
DiskQuery diskInfo(int drive, char* path, size_t pathLen, uint32_t* bytes, bool* readOnly, bool* dirty,
                   uint32_t waitMs = kDiskWaitForever);
DiskQuery vhdInfo(int unit, char* path, size_t pathLen, uint32_t* bytes, bool* readOnly, bool* dirty,
                  uint32_t waitMs = kDiskWaitForever);
#ifdef VGA_STATS
void diskPrintStats();          // one line to Serial per call
#endif

// --- ram_alloc.cpp ----------------------------------------------------------
// Where the memory goes is the Network setting read at boot (networkConfigLoad), fixed until
// the next boot: a hard reset does not reallocate.
//   network off: blocks 0x38-0x3F (the 512K screen gshell uses) in internal RAM, the
//                other blocks in PSRAM. The VGA interrupt reads the displayed screen, and
//                from PSRAM that costs it ~500 cycles a line.
//   network on:  all blocks in PSRAM, to leave internal RAM for WiFi (~67.5 KB).
// ROM, cartridge and ROM-write scratch (56 KB) in one PSRAM heap block in both layouts (Task
// 43a fix: WiFi's static DRAM left no room for them internal), attached to the machine.
// Call before allocateCocoRam() and loadRoms(); false if the block is not available.
bool allocateRomBuffers(emu::Coco3&);
// All kMaxBlockCount (2 MB), whatever size is in use, placed as above.
// All or nothing: on failure nothing stays allocated or attached and *failedBlock names the block.
bool allocateCocoRam(emu::Coco3&, bool network, int* failedBlock = nullptr);

// --- sd_config.cpp ----------------------------------------------------------
// The settings files in /sdcard/coco/, name like "keyboard.cfg". With the card mounted, from
// core 0, never core 1. Read: name, or if it is missing name.tmp when that ends in a newline
// (what a save cut short leaves); *fromTmp (may be null) says which. 0 if neither is there,
// -1 if the file can't be read whole within max bytes, else the length; buf needs max + 1,
// and holds the text NUL-terminated. Write: name.tmp, then unlink name and rename; false on
// any failure. A failed rename keeps the .tmp, which the next read takes.
int sdConfigRead(const char* name, char* buf, size_t max, bool* fromTmp);
bool sdConfigWrite(const char* name, const char* text);

// --- serial_port.cpp (Task 70) ----------------------------------------------
// The CoCo's bitbanger port on the console (UART0), docs/serial.md. Load: once, from sysTask,
// after network.cfg (the card mounted) and before emuTask starts: reads serial.cfg (missing or
// bad: Off, Console, Printer, 600), sets the machine directly, and with the CoCo's bytes on the
// console (port=on, dest=console or both) mutes the log lines (log.h) after one line saying
// so. Also sets up the print-to-file ring (printFileBegin).
void serialConfigLoad();
// The settings now (the boot's, then each serialConfigApply's): a copy, any task.
SerialCfg serialConfig();
// From the menu (inputTask): core 1 takes the settings through the debug slot
// (debugRunOnCore1, so it runs with the machine paused too) and drops the rx bytes still
// waiting; the console's input so far is dropped too; then the log is muted or not. False:
// core 1 did not take them in time, and nothing changed. Not saved: serialConfigSave writes
// the settings now to serial.cfg, blocking the task on the card (the menu calls it once the
// value has settled, not at each key).
bool serialConfigApply(const SerialCfg& cfg);
bool serialConfigSave();
// The bytes the CoCo was sent since boot: Bitbanger's rxBytes less those a change dropped.
uint32_t serialRxBytes();
// sysTask, every few ms: with the port on, the CoCo's bytes to UART0 (no more than it takes
// without waiting) and/or to the print job (print_file.cpp), as dest= says, and in Terminal
// mode the console's bytes into the CoCo (no more than the rx ring takes). Port off: what
// core 1 decoded before the change is thrown away, and a print job under way ends.
void serialPump();

// --- print_file.cpp (Task 71) -----------------------------------------------
// Print to file: a job a file, /sdcard/coco/print/PRINTnnn.TXT (print_logic.h). Begin: once,
// from sysTask (serialConfigLoad): the 4 KB ring in PSRAM. Feed and Tick: the pump only (sysTask).
// Feed takes the CoCo's bytes; Tick, every wake, hands the job's card operations to the disk
// task one at a time and takes their results; toFile false ends a job under way.
void printFileBegin();
void printFileFeed(const uint8_t* p, size_t n);
void printFileTick(bool toFile);
struct PrintFileStatus {
    bool job = false;           // a job under way (first byte to 5 s with none)
    bool full = false;          // the last job found 999 files; until a job finds a free number
    bool error = false;         // the last job had a card error; until a file opens
    // Both clear on a settings change too (printFileSettingsChanged).
    // "idle", "scanning" (reading the folder), "opening", "open" (file is the job's), "full"
    // or "error" (the last job's, while it drops and after it): a string literal.
    const char* state = "idle";
    uint32_t bytes = 0;         // written to file
    uint32_t drops = 0;         // bytes dropped since boot (ring full, 999 files, card error)
    char file[13] = "";         // the file now or the last one; "" before the first
};
// Any task: a copy, at most one pump wake old.
PrintFileStatus printFileStatus();
// serialConfigApply: Output or Port changed, so the last job's full and error are cleared.
void printFileSettingsChanged();
// diskTask only: the operation printFileTick queued (diskPrintSubmit).
void printFileServe();

// --- net_config.cpp ---------------------------------------------------------
// /sdcard/coco/network.cfg, the Network setting (net_config.h). Load from sysTask at boot,
// before the memory is allocated: it mounts the card, and no card, no file or a bad file is
// Off; one line on Serial. It sets both values below, and *wifi and *cfg to the file's
// ssid= and password= (netCfgWifi; None without a file). The password is never printed: the
// caller wipes *wifi once wifiBegin has it. Save from the menu (inputTask): false on any
// failure, and then the saved value stays as it was; a file there that can't be read (over
// kNetCfgMax, say) is a failure too, not replaced. Blocks that task on the card. Every save
// and networkConfigReadWifi take one lock around the file's read-modify-write (made by
// load), so a save from the httpd task (/api/bus) and one from the menu never lose either.
// *dw and *dwCfg get the DriveWire keys (netCfgDw; Off without a file) and a line on Serial
// when drivewire=on.
bool networkConfigLoad(NetWifi* wifi, WifiCfg* cfg, NetDw* dw, DwCfg* dwCfg);
// The Network row's save: network=, and with Off debug=off in the same write (netCfgSerialize).
bool networkConfigSave(bool on);
// The WiFi screen's save: ssid= and password= replaced (ssid null or "": both removed, for
// Forget), every other line kept. False on any failure, with why a short reason for the
// screen ("cannot write the card"); the file is then as it was. Logs the SSID, never the
// password. From inputTask, blocking it on the card.
bool networkConfigSaveWifi(const char* ssid, const char* pass, char* why, size_t whyLen);
// The file's ssid= and password= now (netCfgWifi; None if it can't be read). inputTask.
WifiCfg networkConfigReadWifi(NetWifi* wifi);
// The SSID the file has, as of the boot's load and the saves since ("" for none).
const char* networkSavedSsid();
// The Debug Server row's save: debug= replaced, every other line kept; false on any failure,
// and then the saved value stays as it was. From inputTask, blocking it on the card.
bool networkConfigSaveDebug(bool on);
// The DriveWire save: the keys in fields (kDwFieldOn...: Setup's DriveWire screen the one the
// user changed, /api/bus all four) replaced (netCfgSerializeDw), every other line kept, the
// other DriveWire lines too, bad or not, for the next boot. False on any failure, with why a
// short reason; the file is then as it was. From a core 0 task, blocking it on the card.
bool networkConfigSaveDw(uint8_t fields, bool on, const NetDw& dw, char* why, size_t whyLen);
// DriveWire as network.cfg has it now (netCfgDwFile, as of the boot's load and the DriveWire
// saves since). Setup's DriveWire screen shows it and saves from it. Takes the file's lock:
// inputTask.
void networkDwSaved(NetDwFile* dw);
// The same as this boot read it: what this boot runs (dwConfig() is its netCfgDw side).
const NetDwFile& networkDwBoot();
bool networkDebugSaved();       // debug= as of the boot's load and the saves since
bool networkRunning();          // the layout this boot has
bool networkSaved();            // what the next boot will read

// --- wifi_sta.cpp -----------------------------------------------------------
// wifiBegin: once, from sysTask, after the memory and the ROMs and before emuTask and
// vgaBegin (it may write flash: see the file). With network false: Off and nothing else.
// With Network On and cfg Ok it starts the station and asks to connect; any step failing
// leaves WiFi off with a line on Serial, never a halt. A copy of wifi is the driver's.
// wifiTick: sysTask, about once a second: logs the changes, reconnects when the backoff says
// so (wifi_logic.h), and prints the heap once, 10 s after the first IP.
// The rest from any task on core 0.
void wifiBegin(bool network, WifiCfg cfg, const NetWifi& wifi);
void wifiTick();
WifiState wifiState();
bool wifiIp(char* out, size_t n);           // "a.b.c.d" while Connected, else false and ""
void wifiStatusText(char* out, size_t n);   // the menu's WiFi row: WifiLink::text
void wifiPanel(WifiPanel* out);             // the WiFi screen's status panel
// The WiFi screen, from inputTask. With Network On the driver is started at boot even with
// no SSID in network.cfg, so these work; wifiDriverUp is false with Network Off or when the
// start failed, and then the rest do nothing (false, -1). Nothing here writes flash or
// inits the driver again: storage is RAM, the driver is never stopped.
bool wifiDriverUp();
// A scan in the background (esp_wifi_scan_start, not blocking). A connection being tried
// is stopped first (Stopped: the scan fails while connecting); a connected one stays.
bool wifiScanStart();
bool wifiScanDone();                        // the scan has ended: take its results
// The results into out, strongest first, one per SSID (wifiNetAdd), at most max; the
// driver's list and the records buffer are freed. -1 on a failure. Logs the heap.
int wifiScanTake(WifiNet* out, int max);
void wifiScanCancel();                      // stops a scan and frees what it found
// Connects to w (copied into the driver's config; the caller wipes w), from any state:
// a connection there is left first. False if esp_wifi_set_config failed (then Stopped).
// These calls, and wifiTick's retry, are serialised: a decision and its driver call are
// never split by another (wifi_sta.cpp).
bool wifiConnectTo(const NetWifi& w);
// Leaves the network and stays off it (Stopped) until wifiConnectTo or the next boot.
void wifiDisconnect();
// Forget: as wifiDisconnect, and the driver's config (SSID, password) and the panel's SSID
// are cleared too.
void wifiForgetDriver();

// --- dw_client.cpp ----------------------------------------------------------
// The DriveWire client for the Becker port (emu/becker.h), a low-priority task on core 0.
// dwBegin: once, from sysTask, after wifiBegin and before emuTask. With the port enabled
// (network, and cfg Ok) it starts the task, which waits for WiFi, connects to dw.host:port
// over TCP, moves bytes between the socket and the machine's rings, and reconnects with a
// backoff of 1..30 s; else it only records why it is off. A CoCo reset keeps the connection
// (the rings are flushed and the old reply drained); it is opened again only when it fails. dwTick: sysTask, once a second: logs the changes (and in
// VGA_STATS builds the counters every second). The rest from any task on core 0.
void dwBegin(bool network, DwCfg cfg, const NetDw& dw);
void dwTick();
bool dwEnabled();                           // the Becker port is on this boot
DwState dwState();
void dwStatusText(char* out, size_t n);     // the WiFi panel's DriveWire line (DwLink::text)
struct DwStats {
    uint32_t toServer, fromServer;          // bytes over TCP since boot
    uint32_t cocoRead, cocoWrote;           // bytes through $FF42 since boot (Becker counters)
    uint32_t txDropped, underruns;          // Becker: a full tx ring, a data read with nothing there
    uint32_t connects, maxReplyMs;          // connections made; longest server bytes -> all read by the CoCo
    uint32_t resyncs, resyncDiscarded;      // CoCo resets on the connection; old-reply bytes thrown away
    uint32_t lost;                          // connections lwIP aborted: the server vanished (keepalive)
    uint32_t replays, replayOverflows;      // unanswered requests sent again on a new connection; copies past 512 B (Task 52)
    uint32_t replaySkipped;                 // copies not sent again: not one whole disk request, too old, too many tries, timeout ROM
    uint32_t portFallbacks;                 // tries from an ephemeral port, the fixed local port busy (Task 53)
    uint32_t portReturns;                   // links closed at an idle moment to go back to the fixed port (Task 53b)
};
void dwStats(DwStats* out);
// Before a deliberate restart (Setup's DriveWire screen, Restart now; /api/bus): the connection is closed with a
// FIN, and the task then stays stopped. Waits up to timeoutMs; false if it did not finish.
// A power cycle sends no FIN; the fixed local port (DwLocalPort, dw_logic.h) then clears the
// server's dead connection on the next connect (README).
bool dwShutdown(uint32_t timeoutMs);
// What network.cfg had at boot, for Setup's DriveWire screen's "Restart to apply": host ("" if none or not Ok),
// port and the ROM variant (dw_rom=timeout).
const NetDw& dwConfig();
// The byte trace for the debug API's /api/becker (Task 45e): the Becker port's accesses
// (emu/becker.h, core 1, stamped with Coco3::traceStamp()) and the client's socket events
// (recv, send, connect, close, with esp_timer_get_time()), in two rings in PSRAM, 2048 and
// 256 entries. dwTraceEnable: the debug server's start (on) and stop (off), with the port
// enabled; false if there is no memory, or no port. Off detaches the port ring and waits for
// core 1 to pass a frame boundary (debugRunOnCore1, so the server must still be running)
// before it frees it; if core 1 does not answer, the rings stay allocated, detached, and are
// used again at the next on. The copies are taken while the rings run (no pause): once the
// port ring has wrapped, core 1's pushes during a copy may overwrite (tear) its oldest
// entries (trace_ring.h). The net ring is copied under the client's lock. dwTraceClear
// empties both.
bool dwTraceEnable(bool on);
size_t dwTraceCopyPort(emu::BeckerEvent* out, size_t max, uint32_t* lost);
size_t dwTraceCopyNet(emu::DwNetEvent* out, size_t max, uint32_t* lost);
void dwTraceClear();
bool dwTraceActive();                       // on: the port ring is attached
constexpr uint32_t kDwTracePort = 2048, kDwTraceNet = 256;

// --- debug_server.cpp -------------------------------------------------------
// The debug HTTP API (docs/debug-api.md), TTGO-VGA32-COCO's routes on ESP-IDF's httpd, port
// 80, core 0. With it off there is no task, no socket and no buffer; emuTask pays one atomic
// load a frame.
// debugBegin: once, from sysTask, after dwBegin and before emuTask: records the setting
// (network.cfg's debug=, used only with Network On). debugTick: sysTask, about once a second:
// starts the server when it is on and WiFi is Connected, stops it when it is off or WiFi is
// not; one line on Serial for each. A stop drops an API pause, so a lost connection never
// leaves the machine paused. debugSetEnabled: from the menu (inputTask): saves debug= first
// (false, and nothing changes, if that failed), then starts or stops the server at once. Start
// and stop are under one mutex, from either task, and a stop waits for the request in flight.
// debugFollowSaved: after a save that may have changed debug= by itself (networkConfigSave's
// Off): the setting as saved now, and the server started or stopped to match. inputTask.
void debugBegin(bool network, bool savedOn);
void debugTick();
bool debugSetEnabled(bool on);
void debugFollowSaved();
bool debugEnabled();
void debugStatusText(char* out, size_t n);  // "Off", "On (Network Off)", "On (no WiFi)", "On (failed)" or "http://a.b.c.d"
// emuTask, between frames and in the pause loop: runs a request waiting for core 1, the server
// on or not (one atomic load when there is none).
void debugCore1Service();
// Core 0, a server handler or the F3 menu's Debug screen (Task 54): fn(ctx) on core 1 at its
// next frame boundary or pause tick (so it also runs with the machine paused or the menu open).
// False if another request holds the slot (try again), or if core 1 had not taken it within
// timeoutMs, and then it never runs; once taken it is waited for. Never returns while fn may
// still run.
bool debugRunOnCore1(DbgSlot::Fn fn, void* ctx, uint32_t timeoutMs);

// --- rom_loader.cpp ---------------------------------------------------------
constexpr const char* kSdMountPath = "/sdcard";     // FAT volume, for stdio paths
constexpr const char* kRomDir = "/coco/roms/";      // relative to the volume
constexpr const char* kDiskDir = "/coco/disks/";    // relative to the volume: new blank disks

// cartName: the file in the cartridge slot (disk11.rom, the DriveWire HDB-DOS, or a ROM pak's
// name). pak: a ROM pak's image (Task 55, emu/cart_pak.h), pakSize bytes of PSRAM, mirrored,
// of a file of pakFile bytes; null, and disk then is the slot's ROM, when there is none.
struct RomSet {
    uint8_t* coco3 = nullptr;
    uint8_t* disk = nullptr;
    const char* cartName = "";
    uint8_t* pak = nullptr;
    uint32_t pakSize = 0, pakFile = 0;
    emu::PakKind pakKind = emu::PakKind::None;
};
// Missing and BadSize are loadOne's; loadRoms gives Missing for "report lists the problems".
enum class RomError { Ok, NoCard, Missing, BadSize, NoMemory };

// Mounts the card through FabGL on this board's pins. Call from core 0: the SPI
// interrupt lands on the calling core. Later calls return the first result, so
// the disk service can call this too.
bool sdMount();
// On failure roms holds nothing. NoCard: no card, or one that won't mount. Missing: every
// required ROM (halt::requiredRoms) that is missing or the wrong size is in *report, not
// just the first (a card with no /coco/roms/ is that too). NoMemory: *noMemName and
// *noMemSize say which file. On success release the buffers with freeRoms().
// cartRom: the DriveWire boot's HDB-DOS (dwRomFile), null for Disk BASIC. If it is missing,
// not 8 KB or doesn't fit in memory, a line on Serial and disk11.rom, never an error.
// pakPath (Task 55): a ROM pak on the card (machine.cfg's cart=, a path from the root), null
// or "" for none. It takes the slot ahead of cartRom and disk11.rom, neither of which is then
// loaded; missing, empty, over 128 KB or out of memory is a line on Serial and the choice
// without it, never an error. freeRoms() keeps the pak: the machine holds it for good.
RomError loadRoms(RomSet&, halt::RomReport* report, const char** noMemName, size_t* noMemSize,
                  const char* cartRom = nullptr, const char* pakPath = nullptr);
// The cartridge ROM loaded this boot ("" before loadRoms succeeds).
const char* cartRomLoaded();
// From core 0, any time: the size of /coco/roms/<name> (-1 if no card or no such file), and
// whether the HDB-DOS variant (dwRomFile) is there at 8 KB.
long romFileSize(const char* name);
bool dwRomPresent(bool timeout);
void freeRoms(RomSet&);
// Shows msg on VGA and on Serial and never returns. Only safe before emuTask and
// before VGA output start: it brings up FabGL's text controller, which takes the
// I2S peripheral and would clash with a running VGA driver.
[[noreturn]] void fatalHalt(const char* msg);

// --- boot_halt.cpp (Task 57) -------------------------------------------------
// The no-card and missing-ROM screens (halt_logic.h): the icons and the coloured lines on VGA,
// every line on Serial at once and again every 5 s; never returns. The same rules as
// fatalHalt (before emuTask and vgaBegin), whose plain line it falls back to when there is
// no room for it.
[[noreturn]] void bootHalt(const halt::Screen&);

// --- cart_config.cpp (Task 55) -----------------------------------------------
// /sdcard/coco/machine.cfg's cart= (cart_config.h). Load: once, from sysTask, with the card
// mounted and before loadRoms; "" for no file, no line or a file that can't be read.
void cartConfigLoad();
// cart= as the file has it now, "" for none: the boot's value, then each save's. The string
// stays where it is (the menu keeps the pointer).
const char* cartSaved();
// From inputTask (the menu), blocking it on the card: cart= set to path ("" removes it), the
// file's other lines kept. False on any failure (a file there that can't be read is not
// replaced), and cartSaved() then is as it was.
bool cartSave(const char* path);
// The pak this boot tried (the boot's cart=, "" for none), and whether it is in the slot.
const char* cartBoot();
bool cartBootOk();
void cartSetBootOk(bool ok);    // from sysTask, once loadRoms has said

// --- vga_out.cpp ------------------------------------------------------------
// Overlay text cells: 40 x 20, each 16 x 24 VGA pixels. A cell is an ASCII code,
// bit 7 for inverse; 0 lets the picture through.
constexpr int kVgaOverlayCols = 40, kVgaOverlayRows = 20, kVgaOverlayCellLines = 12;

// Call from core 0, once, after the last fatalHalt can happen and after a frame has
// been published: a zeroed LineState would render as text. No way back from here
// to fatalHalt: errors after this have to go on the overlay or on Serial.
void vgaBegin();
// rows: kVgaOverlayCols * kVgaOverlayRows bytes in internal RAM, read during the
// VGA interrupt until overlay is off. Stays yours; changing it can only tear.
void vgaSetOverlay(const uint8_t* rows, bool on);
// The pixel overlay: kVgaPixelWidth x kVgaPixelHeight pixels of one byte, each the device
// pixel of its colour (vgaRawMap()[rrggbb]), line y at fb + y * kVgaPixelRowBytes, pixel x
// at byte x ^ 2 (the I2S FIFO's half-word order, as menu_canvas.h lays it out): a line is
// copied to the output as it is. While on it is the whole picture: no render,
// and the cell overlay is not drawn. fb is read during the VGA interrupt until it is
// off, so it must stay allocated; drawing into it while on can only tear.
// src/platform/menu_canvas.h draws into it.
constexpr int kVgaPixelWidth = 640, kVgaPixelHeight = 240, kVgaPixelRowBytes = kVgaPixelWidth;
void vgaSetPixelOverlay(const uint8_t* fb, bool on);
// From vgaBegin: a buffer of that size in PSRAM, black (vgaRawMap()[0], not zero: the
// sync bits are in the byte), never freed; nullptr if the allocation failed.
uint8_t* vgaPixelBuffer();
// The device pixel of each RRGGBB colour, 64 entries; valid after vgaBegin.
const uint8_t* vgaRawMap();
// The debug API's screenshot, from a core 0 task with the machine paused (renderLine reads
// live memory). vgaRenderFrame renders the front frame's 240 lines into out (640*240 bytes,
// raw device pixels) with a line buffer and render scratch of its own, never the
// interrupt's; false if the pixel layout is not known (no 64 distinct colour indexes) or
// its buffer (920 bytes, PSRAM first, taken at the first shot) can't be had.
// vgaRenderLine: the same, one line (the fallback path). vgaShotDone: after the shot's last
// line, from the same task: frees that buffer if it had to come from internal RAM (kept in PSRAM).
// The menu and the text overlays are not in it. vgaRawToIndex: a raw pixel's colour bits,
// 0..63; vgaPngPalette: the RGB of each such index.
bool vgaRenderFrame(uint8_t* out);
bool vgaRenderLine(int line, uint8_t* out640);
void vgaShotDone();
void vgaPngPalette(uint8_t rgb[64][3]);
uint8_t vgaRawToIndex(uint8_t raw);
// Colours of the given monitor; the picture may tear for a frame. RGB at start.
void vgaSetMonitor(emu::MonitorType monitor);
// For /api/video, any core-0 task: the monitor of the last vgaSetMonitor, and a copy of the
// 64 device pixels renderLine draws with (torn if a monitor change rewrites them meanwhile).
emu::MonitorType vgaMonitor();
void vgaLut(uint8_t out[64]);
#ifdef VGA_STATS
// sysTask, once a second: prints the counters to Serial and clears them, after storing them
// as the last completed second.
void vgaPrintStats();
// That second, from another core-0 task (seqlock; never the interrupt's path). False if none
// has completed yet, or the writer kept it busy for 8 ticks.
bool vgaStatsSnapshot(DbgVgaStats* out);
// Task 56c, diagnostic. The experiment switch, from a core-0 task (POST /api/video?exp=N): 0
// normal, 1 each line's bytes copied to internal RAM and rendered from there, 2 interrupt
// levels 2-3 masked around the render, 3 the line's bytes touched and a solid line drawn.
// False for N > 3, or for 1 when the internal heap has no room for its buffer (about 1.3 KB,
// taken at the first 1 and kept).
bool vgaSetExperiment(uint32_t exp);
uint32_t vgaExperiment();
// Core 1 writes it, 1 just before runFrame and 0 just after; the VGA callback reads it at entry.
extern volatile uint32_t g_core1Busy;
#endif

// --- perf.cpp ---------------------------------------------------------------
struct PerfStats {
    uint32_t frameUs;           // wall time per frame, wait included
    uint32_t emuUsPerFrame;     // time inside runFrame()
    uint32_t idlePct;           // share of wall time spent waiting for the schedule
    float    emuMhz;            // emulated CPU cycles per microsecond of wall time
    uint32_t frames;            // since boot
};
extern PerfStats g_perf;        // written by core 1: read it through perfSnapshot()

// Core 1, once per frame. Averages over about a second, then publishes.
void perfFrame(uint32_t emuUs, uint32_t waitUs, uint32_t cpuCycles);
PerfStats perfSnapshot();
void perfPrint();               // one line to Serial; not from core 1; absent with -DNO_PERF_LOG
// The overlay's top row: MHz, wall and emulation us per frame, idle %. Both from
// core 0, as the formatting must stay off core 1. T18 calls the toggle on F11.
void perfToggleOverlay();
void perfOverlayUpdate();       // about once a second; does nothing while it is off
// inputTask. While suspended the toggle only changes the state: see menuOpen.
bool perfOverlayOn();
void perfOverlaySuspend(bool suspended);
#ifdef VGA_STATS
// Core 1, per frame: the ring around runFrame() and whether the backlog cap was hit.
void perfNoteFill(size_t fill);
void perfNoteBacklogCap();
// From before any load it should see: spins core 0's idle task to count its time.
void perfStartIdleCount();
void perfPrintStats();          // one line to Serial per call, and the fill range
#endif
