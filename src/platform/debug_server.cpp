// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/debug_server.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The debug HTTP API, on ESP-IDF's esp_http_server.
// ============================================================================

// The debug HTTP API (Task 45): TTGO-VGA32-COCO's routes and JSON field names, so its MCP
// bridge works unchanged, written anew on ESP-IDF's esp_http_server (no Arduino WiFi class
// here, so no Arduino WebServer). The pure part (parsing, JSON, the slot, the pause holders)
// is debug_logic.h, under host tests.
//
// One httpd task on core 0 below dwTask's priority, one socket with LRU purge (a new client
// replaces a stale one; the owner's call, for the internal RAM). Off is
// nothing: no task, no socket, no buffer. The buffers (the query, a form body of up to 4 KB as
// hex, the replies) are one block in PSRAM taken at start and freed at stop: httpd runs one
// request at a time, so they are the running handler's.
//
// Anything that touches the machine runs on core 1 through one DbgSlot, serviced by emuTask
// between frames and in its pause loop, so it answers with the machine paused or the menu
// open (TTGO answers 504 there). Status, pause, reset and machine only read or set atomics.
#include <Arduino.h>
#include <atomic>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "freertos/semphr.h"
#include "emu/render.h"
#include "platform/menu_debug.h"
#include "platform/platform.h"
#include "platform/png_indexed.h"
#include "platform/build_target.h"
#include "platform/version.h"

using namespace emu;

namespace {

constexpr uint32_t kStack = 4096;               // srv_stack_free in /api/status reports the margin
constexpr UBaseType_t kPriority = 0;            // below dwTask's 1
constexpr BaseType_t kCore = 0;
constexpr uint16_t kMaxSockets = 1;
// Clients that wait to be accepted while the one socket is busy (or its LRU purge is under
// way): a bigger listen queue costs no RAM until it is used (Task 45 final review, M1).
constexpr int kBacklog = 3;
// 45b's 12 routes, 45d's screenshot, key, disk and bus (6), 45e's becker, 56a's video and 70's log, with room.
constexpr uint16_t kMaxUriHandlers = 24;
constexpr uint32_t kCore1TimeoutMs = 1000;      // then 504, as TTGO's
// A reset's reply waits for it to be done, a hard reset's paced RAM clear included (2 MB,
// about 0.6 s running, 0.8 s paused); a soft one may wait behind a clear under way.
constexpr uint32_t kResetWaitMs = 2000;
constexpr uint32_t kPauseWaitMs = 500;
constexpr uint32_t kMachineType = 4;            // TTGO's number for the CoCo 3
constexpr const char* kMachineName = "CoCo 3";
constexpr uint32_t kApiVersion = 1;
constexpr int kFloppies = kMenuHardDisk0;      // drives 0-1 here, as the menu has them
constexpr int kHardDisks = kMenuDrives - kMenuHardDisk0;
constexpr uint32_t kKeyToggleWaitMs = 500;
constexpr uint32_t kHidToggle = 0xFF;            // TTGO's DBG_KEY_TOGGLE, what toggle=1 replies as hid
// The screenshot goes out in pieces this big with a yield between them: one large write lets
// lwIP queue more internal-RAM pbufs than the heap can spare (TTGO's finding). 1460 (one
// segment): on the board a 4096 B piece took the internal heap's low-water to 6076 B.
constexpr size_t kShotChunk = 1460;
constexpr uint16_t kShotW = 640, kShotH = 240;
constexpr uint32_t kShotLimitMs = 30000;        // the whole stream, then it is cut
constexpr int kShotTimeouts = 2;                // httpd's 5 s send timeout, retried this often in a row

constexpr size_t kQueryMax = HTTPD_MAX_URI_LEN;
constexpr size_t kBodyMax = 2 * kDbgMaxXfer + 512;     // data= as hex, and the other fields
constexpr size_t kValMax = 2 * kDbgMaxXfer;
constexpr size_t kOutMax = 2 * kDbgMaxXfer + 256;      // /api/mem's reply, the largest

struct Work {
    char query[kQueryMax + 1];
    char body[kBodyMax + 1];        // also network.cfg for /api/nvram (kNetCfgMax + 1)
    char val[kValMax + 1];          // a decoded value; the hex of a read
    uint8_t data[kDbgMaxXfer];
    char out[kOutMax];
#ifdef VGA_STATS
    DbgVgaStats vga;                // /api/video's copy of the last completed second
#endif
};
static_assert(kBodyMax >= kNetCfgMax, "nvram reads the file into body");
static_assert(kOutMax >= kShotChunk && kValMax >= kShotW, "the screenshot's send buffer and row");

SemaphoreHandle_t s_lock;           // start and stop, s_server, s_work, s_url
bool s_network;
bool s_startFailed;                 // logged once; tried again after an off or a WiFi drop
std::atomic<bool> s_enabled{false};
std::atomic<bool> s_running{false}; // the server is up: emuTask services the slot
httpd_handle_t s_server;
Work* s_work;
char s_url[32];
DbgSlot s_slot;

struct Lock {
    Lock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { if (s_lock) xSemaphoreGive(s_lock); }
};

// --- replies ----------------------------------------------------------------------------

#ifdef VGA_STATS
// The status the running handler sent, for its Serial line (hLogged); nullptr for none yet.
const char* s_reqStatus;
#define NOTE_STATUS(s) (s_reqStatus = (s))
#else
#define NOTE_STATUS(s) ((void)0)
#endif

esp_err_t sendJson(httpd_req_t* req, const char* status, const char* body, size_t len)
{
    NOTE_STATUS(status);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, HTTPD_TYPE_JSON);
    return httpd_resp_send(req, body, ssize_t(len));
}

esp_err_t sendErr(httpd_req_t* req, const char* status, const char* msg)
{
    char b[128];
    DbgJson j(b, sizeof b);
    j.open('{').key("error").s(msg).close('}');
    return sendJson(req, status, b, j.size());
}

constexpr const char* kHttp503 = "503 Service Unavailable";
constexpr const char* kHttp504 = "504 Gateway Timeout";

esp_err_t sendOut(httpd_req_t* req, const DbgJson& j)
{
    if (!j.ok()) return sendErr(req, HTTPD_500, "reply too big");
    return sendJson(req, HTTPD_200, j.c_str(), j.size());
}

esp_err_t sendTimeout(httpd_req_t* req) { return sendErr(req, kHttp504, "rpc timeout"); }

// The server is to stop (turned off, or WiFi gone): httpd_stop waits for this handler, so a
// stream or a body read ends at the next piece instead of holding it up.
bool serverWanted()
{
    return s_enabled.load(std::memory_order_relaxed) && wifiState() == WifiState::Connected;
}

// The query string and the form body into s_work, as *a. False once it has sent a 400.
bool readArgs(httpd_req_t* req, DbgArgs* a)
{
    Work& w = *s_work;
    a->body = a->query = nullptr;
    const size_t ql = httpd_req_get_url_query_len(req);
    if (ql) {
        if (ql > kQueryMax || httpd_req_get_url_query_str(req, w.query, sizeof w.query) != ESP_OK) {
            sendErr(req, HTTPD_400, "query too long");
            return false;
        }
        a->query = w.query;
    }
    const size_t len = req->content_len;
    if (len) {
        if (len > kBodyMax) {
            sendErr(req, HTTPD_400, "body too big");
            return false;
        }
        size_t got = 0;
        for (int timeouts = 0; got < len;) {
            const int r = httpd_req_recv(req, w.body + got, len - got);
            // httpd's recv waits 5 s: retried, but not once a stop waits for this handler.
            if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3 && serverWanted()) continue;
            if (r <= 0) {
                sendErr(req, HTTPD_400, "body cut short");
                return false;
            }
            got += size_t(r);
        }
        w.body[got] = 0;
        a->body = w.body;
    }
    return true;
}

// A number argument: true with *v (left at its default when absent), false once a 400 is sent.
bool argU32(httpd_req_t* req, const DbgArgs& a, const char* key, uint32_t* v, uint32_t max)
{
    uint32_t n = *v;
    const DbgArg r = a.u32(key, &n);
    if (r == DbgArg::Bad || (r == DbgArg::Ok && n > max)) {
        char msg[40];
        snprintf(msg, sizeof msg, "bad %s", key);
        sendErr(req, HTTPD_400, msg);
        return false;
    }
    *v = n;
    return true;
}

// --- pause ------------------------------------------------------------------------------

bool waitPaused(bool paused, uint32_t ms)
{
    const uint32_t t0 = millis();
    while (g_paused.load(std::memory_order_acquire) != paused) {
        if (millis() - t0 >= ms) return false;
        vTaskDelay(1);
    }
    return true;
}

// The API's pause, kept apart from the menu's (pauseHold). Silent while held, as the menu is.
void apiPause()
{
    pauseHold(PauseOwner::Api, true);
    waitPaused(true, kPauseWaitMs);
    audioMute(true);
}

void apiResume()
{
    pauseHold(PauseOwner::Api, false);
    if (pauseHeld(PauseOwner::Menu)) return;    // the menu keeps it paused, and silent
    audioMute(false);
    waitPaused(false, kPauseWaitMs);
}

// A reset asked for here, done: emuTask takes it at its next frame or pause tick and, for a
// hard one, clears the RAM paced in its slack or pause loop; emuResetPending stays true until
// that is over. So a request after this reply sees the machine reset, its RAM clear, paused or
// not. False if it was not done in time.
bool requestReset(int kind)
{
    menuRequestReset(g_resetRequest, kind);
    const uint32_t t0 = millis();
    while (emuResetPending()) {
        if (millis() - t0 >= kResetWaitMs) return false;
        vTaskDelay(1);
    }
    return true;
}

// --- machine ----------------------------------------------------------------------------

const char* cpuName(bool hd6309) { return hd6309 ? "6309" : "6809"; }

void machineJson(DbgJson& j, uint32_t blocks, bool hd6309)
{
    j.key("machine_type").u(kMachineType).key("machine").s(kMachineName).key("cpu").s(cpuName(hd6309));
    j.key("coco3_ram_kb").u(blocks * 8);
}

// --- DriveWire summary -------------------------------------------------------------------

// What /api/bus and /api/status's bus_* fields both say, read once, so the two agree.
struct BusSummary {
    bool on;                // the Becker port is fitted this boot (TTGO's mode 1, External)
    const char* modeName;   // TTGO's dw_bus_mode_str: "Off" or "External"
    char link[48];          // TTGO's dw_bus_link_str: "Off" when off, else the client's state
    const char* cartRom;    // the cartridge ROM loaded at boot (HDB-DOS, or disk11.rom), "none" if none
    DwStats k;
};

void busSummary(BusSummary* b)
{
    b->on = dwState() != DwState::Off;
    b->modeName = b->on ? "External" : "Off";
    dwStatusText(b->link, sizeof b->link);
    const char* const cart = cartRomLoaded();
    b->cartRom = cart && cart[0] ? cart : "none";
    dwStats(&b->k);
}

// --- handlers ---------------------------------------------------------------------------

esp_err_t hStatus(httpd_req_t* req)
{
    uint32_t blocks;
    bool hd6309;
    emuMachineNow(&blocks, &hd6309);
    const bool paused = g_paused.load(std::memory_order_acquire);
    DbgJson j(s_work->out, kOutMax);
    j.open('{');
    machineJson(j, blocks, hd6309);
    j.key("paused").b(paused).key("firmware").s(FIRMWARE_VERSION).key("build").s(BUILD_TARGET_NAME);
    j.key("api").u(kApiVersion);
    // TTGO's bus summary: /api/bus's mode_name, link, cart_rom, to_coco and from_coco.
    BusSummary bus;
    busSummary(&bus);
    j.key("bus_mode").s(bus.modeName).key("bus_link").s(bus.link).key("cart_rom").s(bus.cartRom);
    j.key("bus_to_coco").u(bus.k.cocoRead).key("bus_from_coco").u(bus.k.cocoWrote);
    // int_* counts the IRAM heap too, which only 32-bit accesses can use; int8_* is what
    // malloc can have.
    j.key("int_free").u(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    j.key("int_min").u(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    j.key("int_largest").u(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    constexpr uint32_t k8 = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    j.key("int8_free").u(heap_caps_get_free_size(k8));
    j.key("int8_min").u(heap_caps_get_minimum_free_size(k8));
    j.key("int8_largest").u(heap_caps_get_largest_free_block(k8));
    // Emulated frames a second over perf.cpp's last window; 0 while paused, as no frame runs.
    const PerfStats p = perfSnapshot();
    char fps[16];
    snprintf(fps, sizeof fps, "%.1f", paused || p.frameUs == 0 ? 0.0 : 1e6 / double(p.frameUs));
    j.key("fps").raw(fps);
    // Bytes, the lowest since start. FreeRTOS is in IRAM: this call costs 39 B there (accepted).
    j.key("srv_stack_free").u(uxTaskGetStackHighWaterMark(nullptr));
    // menuActive is inputTask's bool: a read from here is at worst a moment stale.
    j.key("osd_state").u(menuActive() ? 1 : 0);
    // The keyboard stick's setting, and both sticks as the CoCo reads them (inputTask writes
    // them: a read from here may be a moment stale).
    j.key("key_joy").s(keyJoyCode(inputKeyJoystick()));
    j.key("joy").open('{').key("axis").open('[');
    for (int i = 0; i < 4; i++) j.u(g_machine.joy.axis[i]);
    j.close(']').key("buttons").u(g_machine.joy.buttons).close('}');
    // The bitbanger port (Tasks 70 and 71): the settings, the counters core 1 and the pump keep
    // (emu/bitbanger.h; each read once, a moment stale at worst), and the print job's
    // (print_file.cpp; a copy at most a pump wake old).
    const SerialCfg sc = serialConfig();
    const Bitbanger& sb = g_machine.serial;
    const PrintFileStatus pf = printFileStatus();
    j.key("serial").open('{').key("port").s(sc.on ? "on" : "off").key("dest").s(serialDestCode(sc.dest));
    j.key("mode").s(sc.terminal ? "terminal" : "printer").key("baud").u(sc.baud);
    j.key("tx").u(sb.txBytes()).key("rx").u(serialRxBytes()).key("ferr").u(sb.framingErrors());
    j.key("tx_drops").u(sb.txDropped()).key("rx_drops").u(sb.rxDropped());
    j.key("job").b(pf.job).key("file").s(pf.file).key("file_bytes").u(pf.bytes).key("file_drops").u(pf.drops);
    j.key("file_state").s(pf.state).close('}');
    j.close('}');
    return sendOut(req, j);
}

// GET /api/log (Task 70): the last log lines (log.h's ring, 4 KB), plain text, oldest first.
// With the CoCo's bytes on the console (serial.cfg port=on, dest=console or both) they no
// longer reach the console, so this is where they are.
esp_err_t hLog(httpd_req_t* req)
{
    static_assert(kOutMax >= kLogRingSize, "the whole ring fits the reply buffer");
    const size_t n = logRingRead(s_work->out, kOutMax);
    NOTE_STATUS(HTTPD_200);
    httpd_resp_set_status(req, HTTPD_200);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_send(req, s_work->out, ssize_t(n));
}

esp_err_t hPause(httpd_req_t* req)
{
    apiPause();
    char b[32];
    DbgJson j(b, sizeof b);
    j.open('{').key("paused").b(g_paused.load(std::memory_order_acquire)).close('}');
    return sendOut(req, j);
}

esp_err_t hResume(httpd_req_t* req)
{
    apiResume();
    char b[32];
    DbgJson j(b, sizeof b);
    j.open('{').key("paused").b(g_paused.load(std::memory_order_acquire)).close('}');
    return sendOut(req, j);
}

// Core 1: a reset is asked for or a hard reset's RAM clear is under way (emuTask takes a
// request before the slot), so a write now would be undone or zeroed: refused (503).
bool resetInProgress()
{
    return g_machine.clearRemaining() || g_resetRequest.load(std::memory_order_relaxed) != kResetNone;
}

constexpr const char* kResetBusy = "reset in progress";

struct RegCtx {
    DbgRegWrite w;
    bool write = false, refused = false, busy = false, hd6309 = false;
    Regs6809 r{};
    uint64_t cycles = 0;
};

void regsOnCore1(void* p)
{
    RegCtx& c = *static_cast<RegCtx*>(p);
    c.hd6309 = g_machine.cpu.model() == CpuModel::HD6309;
    if (c.write) {
        if (resetInProgress()) {
            c.busy = true;
        } else if (c.w.has6309() && !c.hd6309) {
            c.refused = true;
        } else {
            dbgRegApply(c.w, g_machine.cpu.r);
            if (c.w.mask & kDbgRegMd) g_machine.cpu.syncMode();
        }
    }
    c.r = g_machine.cpu.r;
    c.cycles = emuCpuCycles();
}

esp_err_t regsReply(httpd_req_t* req, RegCtx& c)
{
    if (!debugRunOnCore1(regsOnCore1, &c, kCore1TimeoutMs)) return sendTimeout(req);
    if (c.busy) return sendErr(req, kHttp503, kResetBusy);
    if (c.refused) return sendErr(req, HTTPD_400, "e, f, w, v and md need the 6309");
    DbgJson j(s_work->out, kOutMax);
    dbgRegsJson(c.r, c.hd6309, c.cycles, j);
    return sendOut(req, j);
}

esp_err_t hGetRegisters(httpd_req_t* req)
{
    RegCtx c;
    return regsReply(req, c);
}

esp_err_t hPostRegisters(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    RegCtx c;
    const char* bad = "";
    if (!dbgRegParse(a, &c.w, &bad)) {
        char msg[40];
        snprintf(msg, sizeof msg, "bad %s", bad);
        return sendErr(req, HTTPD_400, msg);
    }
    if (c.w.mask == 0) return sendErr(req, HTTPD_400, "no registers given");
    c.write = true;
    return regsReply(req, c);
}

// One transfer of at most kDbgMaxXfer bytes, checked here on core 1: the RAM size changes only
// at a hard reset, which is this core's too.
struct MemCtx {
    uint32_t addr, len;
    uint8_t* buf;
    bool phys, write;
    bool setPc = false;
    uint16_t pc = 0;
    bool inRange = false;
    bool busy = false;      // a write refused: resetInProgress
};

void memOnCore1(void* p)
{
    MemCtx& c = *static_cast<MemCtx*>(p);
    const uint32_t limit = c.phys ? g_machine.mem.blockCount() * 8192 : 0x10000;
    c.inRange = dbgMemRange(c.addr, c.len, limit);
    if (!c.inRange) return;
    if (c.write && resetInProgress()) {
        c.busy = true;
        return;
    }
    if (c.phys) {
        uint32_t a = c.addr, n = c.len;
        uint8_t* b = c.buf;
        while (n) {
            const uint32_t off = a & 0x1FFF;
            const uint32_t k = n < 0x2000 - off ? n : 0x2000 - off;
            uint8_t* const ram = g_machine.mem.blockPtr(a >> 13) + off;
            if (c.write) memcpy(ram, b, k);
            else memcpy(b, ram, k);
            a += k;
            b += k;
            n -= k;
        }
    } else if (c.write) {
        // Through the MMU and the I/O page, as the CPU would write.
        for (uint32_t i = 0; i < c.len; i++) g_machine.write(uint16_t(c.addr + i), c.buf[i]);
    } else {
        // $FF00 up included: a read there has its side effects, as on TTGO.
        for (uint32_t i = 0; i < c.len; i++) c.buf[i] = g_machine.read(uint16_t(c.addr + i));
    }
    if (c.setPc) g_machine.cpu.r.pc = c.pc;
}

// space= cpu (the default) or phys. False once a 400 is sent.
bool argSpace(httpd_req_t* req, const DbgArgs& a, bool* phys)
{
    char s[8];
    const DbgArg r = a.get("space", s, sizeof s);
    *phys = false;
    if (r == DbgArg::Absent) return true;
    if (r == DbgArg::Ok && strcmp(s, "cpu") == 0) return true;
    if (r == DbgArg::Ok && strcmp(s, "phys") == 0) {
        *phys = true;
        return true;
    }
    sendErr(req, HTTPD_400, "space must be cpu or phys");
    return false;
}

// data= as hex into s_work->data: the byte count, or -1 once a 400 is sent.
int argData(httpd_req_t* req, const DbgArgs& a)
{
    Work& w = *s_work;
    const DbgArg r = a.get("data", w.val, sizeof w.val);
    if (r == DbgArg::Absent || (r == DbgArg::Ok && !w.val[0])) {
        sendErr(req, HTTPD_400, "missing data (hex)");
        return -1;
    }
    const int n = r == DbgArg::Ok ? dbgHexDecode(w.val, w.data, kDbgMaxXfer) : -1;
    if (n <= 0) {
        sendErr(req, HTTPD_400, "bad hex / too long");
        return -1;
    }
    return n;
}

esp_err_t memRun(httpd_req_t* req, MemCtx& c)
{
    if (!debugRunOnCore1(memOnCore1, &c, kCore1TimeoutMs)) {
        sendTimeout(req);
        return ESP_FAIL;
    }
    if (!c.inRange) {
        sendErr(req, HTTPD_400, "range");
        return ESP_FAIL;
    }
    if (c.busy) {
        sendErr(req, kHttp503, kResetBusy);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t hGetMem(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t addr = 0, len = 1;
    bool phys;
    if (!argU32(req, a, "addr", &addr, UINT32_MAX) || !argU32(req, a, "len", &len, UINT32_MAX) ||
        !argSpace(req, a, &phys))
        return ESP_OK;
    if (len == 0 || len > kDbgMaxXfer) return sendErr(req, HTTPD_400, "len out of range (1..4096)");
    Work& w = *s_work;
    MemCtx c{addr, len, w.data, phys, false};
    if (memRun(req, c) != ESP_OK) return ESP_OK;
    dbgHexEncode(w.data, len, w.val, sizeof w.val);
    DbgJson j(w.out, kOutMax);
    j.open('{').key("addr").u(addr).key("len").u(len).key("space").s(phys ? "phys" : "cpu");
    j.key("data").s(w.val).close('}');
    return sendOut(req, j);
}

esp_err_t hPostMem(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t addr = 0;
    bool phys;
    if (!argU32(req, a, "addr", &addr, UINT32_MAX) || !argSpace(req, a, &phys)) return ESP_OK;
    const int n = argData(req, a);
    if (n < 0) return ESP_OK;
    MemCtx c{addr, uint32_t(n), s_work->data, phys, true};
    if (memRun(req, c) != ESP_OK) return ESP_OK;
    char b[64];
    DbgJson j(b, sizeof b);
    j.open('{').key("addr").u(addr).key("written").u(uint32_t(n)).close('}');
    return sendOut(req, j);
}

esp_err_t hInject(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t addr = 0, pc = 0;
    if (!argU32(req, a, "addr", &addr, UINT32_MAX) || !argU32(req, a, "pc", &pc, 0xFFFF)) return ESP_OK;
    const int n = argData(req, a);
    if (n < 0) return ESP_OK;
    MemCtx c{addr, uint32_t(n), s_work->data, false, true};
    c.setPc = a.has("pc");
    c.pc = uint16_t(pc);
    if (memRun(req, c) != ESP_OK) return ESP_OK;
    const bool resume = a.flag("resume");
    if (resume) apiResume();
    // What the machine does now: with the menu open it stays paused (its hold), so not resumed.
    const bool resumed = resume && !g_paused.load(std::memory_order_acquire);
    char b[96];
    DbgJson j(b, sizeof b);
    j.open('{').key("addr").u(addr).key("written").u(uint32_t(n)).key("pc_set").b(c.setPc);
    j.key("resumed").b(resumed).close('}');
    return sendOut(req, j);
}

esp_err_t hReset(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    const bool hard = a.flag("hard");
    // In place, paused or not (emuTask's pause loop takes it too), as TTGO's; a hard reset
    // replies once its RAM is clear.
    if (!requestReset(hard ? kResetHard : kResetSoft)) return sendTimeout(req);
    char b[48];
    DbgJson j(b, sizeof b);
    j.open('{').key("reset").b(true).key("hard").b(hard).close('}');
    return sendOut(req, j);
}

esp_err_t hGetMachine(httpd_req_t* req)
{
    uint32_t blocks;
    bool hd6309;
    emuMachineNow(&blocks, &hd6309);
    char b[128];
    DbgJson j(b, sizeof b);
    j.open('{');
    machineJson(j, blocks, hd6309);
    j.close('}');
    return sendOut(req, j);
}

esp_err_t hPostMachine(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t type = 0;
    const DbgArg t = a.u32("type", &type);
    if (t == DbgArg::Absent) return sendErr(req, HTTPD_400, "missing type (4=CoCo 3)");
    if (t == DbgArg::Bad || type != kMachineType) return sendErr(req, HTTPD_400, "type must be 4 (CoCo 3 only)");
    uint32_t blocks;
    bool hd6309;
    emuMachineNow(&blocks, &hd6309);
    uint32_t cpu = hd6309 ? 6309 : 6809, ram = blocks * 8;
    const DbgArg c = a.u32("cpu", &cpu);
    if (c == DbgArg::Bad || (cpu != 6809 && cpu != 6309)) return sendErr(req, HTTPD_400, "cpu must be 6809 or 6309");
    const DbgArg r = a.u32("ram", &ram);
    if (r == DbgArg::Bad || (ram != 512 && ram != 2048)) return sendErr(req, HTTPD_400, "ram must be 512 or 2048");
    bool want6309 = cpu == 6309;
    uint32_t wantBlocks = ram == 2048 ? kMaxBlockCount : kBlockCount;
    // Only what was given is stored, so a change the menu asked for and not yet applied stays.
    // The reset's release publishes it (menuRequestReset).
    if (c == DbgArg::Ok) g_cpuModel.store(want6309 ? CpuModel::HD6309 : CpuModel::MC6809, std::memory_order_relaxed);
    if (r == DbgArg::Ok) g_ramBlocks.store(wantBlocks, std::memory_order_relaxed);
    const bool change = wantBlocks != blocks || want6309 != hd6309;
    if (change) {
        if (!requestReset(kResetHard)) return sendTimeout(req);
        emuMachineNow(&wantBlocks, &want6309);  // what the hard reset gave, a pending menu change included
    }
    char b[160];
    DbgJson j(b, sizeof b);
    j.open('{');
    j.key("rebooting").b(false);    // a change is a hard reset in place: no reboot (TTGO reboots)
    machineJson(j, wantBlocks, want6309);
    j.close('}');
    return sendOut(req, j);
}

esp_err_t hNvram(httpd_req_t* req)
{
    Work& w = *s_work;
    const int n = sdConfigRead("network.cfg", w.body, kNetCfgMax, nullptr);
    DbgJson j(w.out, kOutMax);
    if (n >= 0) dbgCfgJson(n > 0 ? w.body : nullptr, j);
    // The password was there, whole or in part (a failed read may have filled some): every path.
    for (volatile char* p = w.body; p < w.body + kNetCfgMax + 1; p++) *p = 0;
    if (n < 0) return sendErr(req, HTTPD_500, "cannot read network.cfg");
    return sendOut(req, j);
}

// --- screenshot -------------------------------------------------------------------------

// The PNG out through httpd_send under our own headers, so it can carry a Content-Length
// (httpd_resp_send_chunk would make it chunked). Buffered into s_work->out.
struct ShotSink {
    httpd_req_t* req;
    DbgSendGuard guard;
    size_t fill = 0;
    bool failed = false;
#ifdef VGA_STATS
    uint32_t int8Low = UINT32_MAX;      // the lowest internal free seen after a piece
#endif
};

// All of p, within the guard's bounds (httpd's own httpd_send_all gives up on any error).
bool sendAll(httpd_req_t* req, DbgSendGuard& g, const char* p, size_t n)
{
    while (n) {
        if (!g.live(millis(), serverWanted())) return false;
        const int r = httpd_send(req, p, n);
        const DbgSendGuard::Act a = g.onSend(r, r == HTTPD_SOCK_ERR_TIMEOUT);
        if (a == DbgSendGuard::Act::Fail) return false;
        if (a == DbgSendGuard::Act::Retry) continue;
        p += r;
        n -= size_t(r);
    }
    return true;
}

bool shotFlush(ShotSink& k)
{
    if (k.failed || !k.fill) return !k.failed;
    k.failed = !sendAll(k.req, k.guard, s_work->out, k.fill);
    k.fill = 0;
#ifdef VGA_STATS
    const uint32_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (f < k.int8Low) k.int8Low = f;
#endif
    vTaskDelay(1);
    return !k.failed;
}

bool shotPut(void* ctx, const uint8_t* p, size_t n)
{
    ShotSink& k = *static_cast<ShotSink*>(ctx);
    while (n && !k.failed) {
        const size_t room = kShotChunk - k.fill;
        const size_t m = n < room ? n : room;
        memcpy(s_work->out + k.fill, p, m);
        k.fill += m;
        p += m;
        n -= m;
        if (k.fill == kShotChunk) shotFlush(k);
    }
    return !k.failed;
}

// One row of raw pixels to PNG indexes, in s_work->val.
bool shotRow(PngIndexed& png, const uint8_t* raw)
{
    uint8_t* const idx = reinterpret_cast<uint8_t*>(s_work->val);
    for (int x = 0; x < kShotW; x++) idx[x] = vgaRawToIndex(raw[x]);
    return png.row(idx);
}

esp_err_t hScreenshot(httpd_req_t* req)
{
    // fb=1 is accepted and is the same picture (there is no other here).
#ifdef VGA_STATS
    static bool logged;
    const uint32_t k8 = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const uint32_t before = heap_caps_get_free_size(k8);
#endif
    // renderLine reads live memory: the machine stays still while the frame is rendered,
    // and only that long when the buffer is there.
    // The render buffer back if it came from internal RAM, on every way out (M8).
    struct ShotDone {
        ~ShotDone() { vgaShotDone(); }
    } shotDone;
    const bool wasHeld = pauseHeld(PauseOwner::Api);
    if (!wasHeld) apiPause();
    if (!g_paused.load(std::memory_order_acquire)) {
        if (!wasHeld) apiResume();
        return sendErr(req, kHttp504, "pause timeout");
    }
    const size_t frameBytes = size_t(kShotW) * kShotH;
    uint8_t* frame = static_cast<uint8_t*>(heap_caps_malloc(frameBytes, MALLOC_CAP_SPIRAM));
    bool ok = true;
    if (frame) {
        ok = vgaRenderFrame(frame);
        vgaShotDone();          // the frame is out: internal RAM back before the long send
        if (!wasHeld) apiResume();
    }
    // Without the buffer (2 MB mode, little PSRAM left) it stays paused and goes row by row.
    uint8_t* const line = frame ? nullptr : reinterpret_cast<uint8_t*>(s_work->body);
    static_assert(kBodyMax + 1 >= kShotW, "the fallback's row buffer");
    if (!frame) ok = vgaRenderLine(0, line);
    if (!ok) {
        heap_caps_free(frame);
        if (!frame && !wasHeld) apiResume();
        return sendErr(req, HTTPD_500, "pixel layout not known");
    }

    uint8_t (*const rgb)[3] = reinterpret_cast<uint8_t (*)[3]>(s_work->data);
    static_assert(sizeof(Work::data) >= 64 * 3, "the palette");
    vgaPngPalette(rgb);
    const size_t size = pngIndexedSize(kShotW, kShotH, 64);
    char hdr[128];
    const int hl = snprintf(hdr, sizeof hdr,
                            "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %u\r\n\r\n", unsigned(size));
    ShotSink sink{req, DbgSendGuard(millis(), kShotLimitMs, kShotTimeouts)};
    PngIndexed png;
    NOTE_STATUS(HTTPD_200);
    bool sent = sendAll(req, sink.guard, hdr, size_t(hl)) && png.begin(kShotW, kShotH, rgb, 64, shotPut, &sink);
    for (int y = 0; sent && y < kShotH; y++) {
        const uint8_t* raw = frame ? frame + size_t(y) * kShotW : line;
        if (!frame && y > 0) sent = vgaRenderLine(y, line);
        sent = sent && shotRow(png, raw);
    }
    sent = sent && png.end() && shotFlush(sink);
    heap_caps_free(frame);
    if (!frame && !wasHeld) apiResume();
#ifdef VGA_STATS
    if (!logged) {
        logged = true;
        logPrintf("debug: screenshot %s, %u bytes%s: int8 free before %u, during %u (lowest), after %u, low-water %u\n",
                      sent ? "sent" : "cut short", unsigned(size), frame ? "" : " (row by row)", unsigned(before),
                      unsigned(sink.int8Low), unsigned(heap_caps_get_free_size(k8)),
                      unsigned(heap_caps_get_minimum_free_size(k8)));
    }
#endif
    // Headers are gone: a broken stream can only be closed.
    return sent ? ESP_OK : ESP_FAIL;
}

// --- keys -------------------------------------------------------------------------------

esp_err_t hKey(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    const bool toggle = a.flag("toggle");
    DbgKey k{kVkF3, false};
    uint32_t hid = kHidToggle;
    if (!toggle) {
        hid = 0;
        if (!argU32(req, a, "hid", &hid, 0xFF)) return ESP_OK;
        if (hid == 0) return sendErr(req, HTTPD_400, "hid=<usage> or toggle=1");
        if (!dbgHidToKey(uint8_t(hid), &k)) return sendErr(req, HTTPD_400, "hid not known");
    }
    const bool shift = !toggle && a.flag("shift");
    const bool ctrl = !toggle && a.flag("ctrl");
    const bool menuWas = menuActive();
    // During an API pause the CoCo's keys wait in the queue (dbgInjectWaits), so it can fill.
    if (!inputInjectKey(k.vk, shift || k.shift, ctrl))
        return sendErr(req, "503 Service Unavailable",
                       pauseHeld(PauseOwner::Api) ? "key queue full (paused: the keys go on resume)" : "key queue full");
    // F3 replies once the menu has opened or shut, so the next key goes where it is meant to.
    if (toggle) {
        const uint32_t t0 = millis();
        while (menuActive() == menuWas && millis() - t0 < kKeyToggleWaitMs) vTaskDelay(pdMS_TO_TICKS(5));
    }
    char b[64];
    DbgJson j(b, sizeof b);
    j.open('{').key("ok").b(true).key("hid").u(hid);
    if (toggle) j.key("osd_state").u(menuActive() ? 1 : 0);
    j.close('}');
    return sendOut(req, j);
}

// --- disks ------------------------------------------------------------------------------

esp_err_t hGetDisk(httpd_req_t* req)
{
    Work& w = *s_work;
    char* const path = w.val;
    uint32_t bytes;
    bool ro, dirty;
    DbgJson j(w.out, kOutMax);
    j.open('{').key("drives").open('[');
    for (int d = 0; d < kFloppies; d++) {
        const bool on = diskInfo(d, path, kValMax + 1, &bytes, &ro, &dirty) == DiskQuery::Mounted;
        j.open('{').key("drive").u(uint32_t(d)).key("mounted").b(on);
        if (on) j.key("path").s(path).key("bytes").u(bytes).key("read_only").b(ro).key("dirty").b(dirty);
        j.close('}');
    }
    // MAME's coco3 always has the hard disk interface fitted.
    j.close(']').key("hd_enabled").b(true).key("hard_disks").open('[');
    for (int u = 0; u < kHardDisks; u++) {
        const bool on = vhdInfo(u, path, kValMax + 1, &bytes, &ro, &dirty) == DiskQuery::Mounted;
        char name[4] = {'h', 'd', char('0' + u), 0};
        j.open('{').key("drive").s(name).key("mounted").b(on);
        if (on) j.key("path").s(path).key("bytes").u(bytes).key("read_only").b(ro).key("dirty").b(dirty);
        j.close('}');
    }
    j.close(']').close('}');
    return sendOut(req, j);
}

esp_err_t hPostDisk(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    char op[8], drive[8];
    if (a.get("op", op, sizeof op) != DbgArg::Ok) op[0] = 0;
    const bool mount = strcmp(op, "mount") == 0, eject = strcmp(op, "eject") == 0, flush = strcmp(op, "flush") == 0;
    if (!mount && !eject && !flush) return sendErr(req, HTTPD_400, "op must be mount|eject|flush");
    // As TTGO's h_post_disk: drive= hdN is hard disk N, which is drive number kFloppies + N
    // (TTGO's SV_DISK_MAX_DRIVES + n; 2 and 3 here, with two floppies); otherwise a number
    // (decimal or 0x, dbgParseU32), 0 when absent. 0-1 are the floppies, 2-3 the hard disks;
    // the reply's drive is that number.
    uint32_t n = 0;
    const DbgArg da = a.get("drive", drive, sizeof drive);
    if (da == DbgArg::Bad) return sendErr(req, HTTPD_400, "bad drive");
    if (da == DbgArg::Ok) {
        if (drive[0] == 'h' && drive[1] == 'd') {
            uint32_t u;
            if (!dbgParseU32(drive + 2, &u) || u >= uint32_t(kHardDisks)) return sendErr(req, HTTPD_400, "bad drive");
            n = uint32_t(kFloppies) + u;
        } else if (!dbgParseU32(drive, &n)) {
            return sendErr(req, HTTPD_400, "bad drive");
        }
    }
    if (n >= uint32_t(kFloppies + kHardDisks)) return sendErr(req, HTTPD_400, "bad drive");
    const int hd = n >= uint32_t(kFloppies) ? int(n) - kFloppies : -1;
    const int floppy = hd < 0 ? int(n) : -1;
    Work& w = *s_work;
    if (mount) {
        // The path on the card, as list_disks gives it ("/DISKS/A.DSK"); a leading /sdcard is
        // taken off and a missing / put on.
        char* const raw = w.val;
        if (a.get("path", raw, kValMax + 1) != DbgArg::Ok || !raw[0]) return sendErr(req, HTTPD_400, "mount needs path");
        const char* p = raw;
        const size_t root = strlen(kSdMountPath);
        if (strncmp(p, kSdMountPath, root) == 0 && p[root] == '/') p += root;
        char path[kMenuPathSize + 2];
        if (snprintf(path, sizeof path, "%s%s", p[0] == '/' ? "" : "/", p) >= int(sizeof path))
            return sendErr(req, HTTPD_400, "path too long");
        char err[64];
        const bool ok = hd >= 0 ? vhdMount(hd, path, err, sizeof err) : diskMount(floppy, path, err, sizeof err);
        if (!ok) {
            char msg[96];
            snprintf(msg, sizeof msg, "mount failed: %s", err);
            return sendErr(req, HTTPD_400, msg);
        }
    } else if (eject) {
        if (hd >= 0) vhdUnmount(hd);
        else diskUnmount(floppy);
    } else {
        diskFlushAll();     // all drives: what TTGO's flush of one comes to here
    }
    char b[80];
    DbgJson j(b, sizeof b);
    j.open('{').key("ok").b(true).key("op").s(op).key("drive").u(n).close('}');
    return sendOut(req, j);
}

// --- DriveWire --------------------------------------------------------------------------

// /api/bus's counters, which /api/becker's "counters" repeats.
void dwCountersJson(DbgJson& j, const DwStats& k)
{
    // to_coco/from_coco: through $FF41-$FF42, as TTGO's Becker counters.
    j.key("to_coco").u(k.cocoRead).key("from_coco").u(k.cocoWrote);
    j.key("connects").u(k.connects).key("max_reply_ms").u(k.maxReplyMs);
    // Ours. server_lost: connections lwIP aborted, the server gone (not the trace's "lost").
    j.key("server_lost").u(k.lost);
    j.key("to_server").u(k.toServer).key("from_server").u(k.fromServer);
    j.key("underruns").u(k.underruns).key("tx_dropped").u(k.txDropped);
    j.key("resyncs").u(k.resyncs).key("resync_discarded").u(k.resyncDiscarded);
    // replays: the unanswered request sent again on a new connection (Task 52).
    j.key("replays").u(k.replays).key("replay_overflows").u(k.replayOverflows).key("replay_skipped").u(k.replaySkipped);
    // port_fallbacks: tries from an ephemeral port, the fixed local port busy (Task 53).
    j.key("port_fallbacks").u(k.portFallbacks);
    // port_returns: links closed at an idle moment to reconnect from the fixed port (Task 53b).
    j.key("port_returns").u(k.portReturns);
}

esp_err_t hGetBus(httpd_req_t* req)
{
    const NetDw& cfg = dwConfig();
    BusSummary bus;
    busSummary(&bus);
    DbgJson j(s_work->out, kOutMax);
    j.open('{').key("mode").u(bus.on ? 1 : 0).key("mode_name").s(bus.modeName);
    j.key("host").s(cfg.host).key("port").u(cfg.port).key("rom_timeout").b(cfg.romTimeout);
    j.key("cart_rom").s(bus.cartRom);
    j.key("link").s(bus.link).key("link_up").b(dwState() == DwState::Connected);
    dwCountersJson(j, bus.k);
    j.close('}');
    return sendOut(req, j);
}

// /api/becker: the byte trace (platform.h dwTraceEnable), oldest first, as a chunked stream
// framed here (dbgChunkFrame) and sent through sendAll, so it has the screenshot's bounds.
// The two copies go into one PSRAM block taken for the request: 20 KB.
// One send of a chunk with its framing is at most kShotChunk (one segment), as the screenshot's.
constexpr size_t kBeckerChunk = kShotChunk - kDbgChunkHead - 2;   // data per chunk; s_work->out holds the framing
static_assert(kDbgChunkHead + kBeckerChunk + 2 <= kOutMax, "a chunk and its framing in s_work->out");
constexpr uint32_t kBeckerLimitMs = 30000;

struct ChunkOut {
    httpd_req_t* req;
    DbgSendGuard guard;
    size_t fill = 0;
    bool failed = false;

    char* data() { return s_work->out + kDbgChunkHead; }

    bool flush()
    {
        if (failed || !fill) return !failed;
        size_t n;
        const char* p = dbgChunkFrame(s_work->out, fill, &n);
        failed = !sendAll(req, guard, p, n);
        fill = 0;
        vTaskDelay(1);
        return !failed;
    }

    // Room for an entry of up to `need` bytes, flushing first if there is not.
    char* reserve(size_t need)
    {
        if (kBeckerChunk - fill < need) flush();
        return failed ? nullptr : data() + fill;
    }

    void put(const char* p, size_t n)
    {
        while (n && !failed) {
            char* d = reserve(1);
            if (!d) return;
            const size_t room = kBeckerChunk - fill;
            const size_t m = n < room ? n : room;
            memcpy(d, p, m);
            fill += m;
            p += m;
            n -= m;
        }
    }

    void str(const char* s) { put(s, strlen(s)); }

    bool end() { return flush() && sendAll(req, guard, "0\r\n\r\n", 5); }
};

esp_err_t hGetBecker(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t clear = 0;
    if (!argU32(req, a, "clear", &clear, 1)) return ESP_OK;
    const size_t portBytes = kDwTracePort * sizeof(BeckerEvent);
    uint8_t* const block = static_cast<uint8_t*>(heap_caps_malloc(portBytes + kDwTraceNet * sizeof(DwNetEvent), MALLOC_CAP_SPIRAM));
    if (!block) return sendErr(req, HTTPD_500, "no memory for the copy");
    BeckerEvent* const port = reinterpret_cast<BeckerEvent*>(block);
    DwNetEvent* const net = reinterpret_cast<DwNetEvent*>(block + portBytes);
    static_assert(kDwTracePort * sizeof(BeckerEvent) % alignof(DwNetEvent) == 0, "net copy alignment");
    uint32_t portLost, netLost;
    // The port ring first: every byte the CoCo read in the copy came in a recv that is in
    // the net copy (unless the net ring has lost it). With clear=1, what lands between the
    // copies and the clear is dropped uncounted.
    const size_t np = dwTraceCopyPort(port, kDwTracePort, &portLost);
    const size_t nn = dwTraceCopyNet(net, kDwTraceNet, &netLost);
    if (clear) dwTraceClear();

    DwStats k;
    dwStats(&k);
    DbgJson j(s_work->val, sizeof s_work->val);
    j.open('{').key("link").s(dwStateName(dwState())).key("trace").b(dwTraceActive());
    j.key("counters").open('{');
    dwCountersJson(j, k);
    j.close('}');
    j.key("port").open('{').key("lost").u(portLost).key("events");
    if (!j.ok()) {
        heap_caps_free(block);
        return sendErr(req, HTTPD_500, "reply too big");
    }

    static const char hdr[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n";
    ChunkOut o{req, DbgSendGuard(millis(), kBeckerLimitMs, kShotTimeouts)};
    NOTE_STATUS(HTTPD_200);
    o.failed = !sendAll(req, o.guard, hdr, sizeof hdr - 1);
    o.put(j.c_str(), j.size());
    o.str("[");
    for (size_t i = 0, put = 0; i < np && !o.failed; i++) {
        // The entry first, then its comma with it: one that fails to format leaves nothing.
        char e[kDbgBeckerEventMax + 1];
        e[0] = ',';
        const int n = dbgBeckerEventJson(e + 1, kDbgBeckerEventMax, port[i]);
        if (n <= 0) continue;
        if (put++) o.put(e, size_t(n) + 1);
        else o.put(e + 1, size_t(n));
    }
    char t[48];
    snprintf(t, sizeof t, "]},\"net\":{\"lost\":%u,\"events\":[", unsigned(netLost));
    o.str(t);
    for (size_t i = 0, put = 0; i < nn && !o.failed; i++) {
        // The entry first, then its comma with it: one that fails to format leaves nothing.
        char e[kDbgNetEventMax + 1];
        e[0] = ',';
        const int n = dbgNetEventJson(e + 1, kDbgNetEventMax, net[i]);
        if (n <= 0) continue;
        if (put++) o.put(e, size_t(n) + 1);
        else o.put(e + 1, size_t(n));
    }
    o.str("]}}");
    const bool sent = !o.failed && o.end();
    heap_caps_free(block);
    // Headers are gone: a broken stream can only be closed.
    return sent ? ESP_OK : ESP_FAIL;
}

esp_err_t hPostBus(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t mode = 0;
    const DbgArg m = a.u32("mode", &mode);
    if (m == DbgArg::Absent) return sendErr(req, HTTPD_400, "missing mode (0=Off,1=External)");
    if (m == DbgArg::Bad || mode > 1) return sendErr(req, HTTPD_400, "mode not supported in this build");
    NetDw dw = dwConfig();
    if (a.has("host") && a.get("host", dw.host, sizeof dw.host) != DbgArg::Ok) return sendErr(req, HTTPD_400, "bad host");
    uint32_t port = dw.port;
    if (!argU32(req, a, "port", &port, 0xFFFF)) return ESP_OK;
    if (port == 0) return sendErr(req, HTTPD_400, "bad port");
    dw.port = uint16_t(port);
    if (a.has("rom_to")) {
        uint32_t t = 0;
        if (!argU32(req, a, "rom_to", &t, UINT32_MAX)) return ESP_OK;
        dw.romTimeout = t != 0;
    }
    if (mode == 1 && !dw.host[0]) return sendErr(req, HTTPD_400, "External mode needs host");
    char why[48];
    if (!networkConfigSaveDw(kDwFieldAll, mode == 1, dw, why, sizeof why)) {
        char msg[80];
        snprintf(msg, sizeof msg, "save failed: %s", why);
        return sendErr(req, HTTPD_400, msg);
    }
    // The reply first, then the restart (the setting is read at boot), as TTGO.
    char b[48];
    DbgJson j(b, sizeof b);
    j.open('{').key("rebooting").b(true).key("mode").u(mode).close('}');
    sendOut(req, j);
    vTaskDelay(pdMS_TO_TICKS(200));
    diskFlushAll();
    dwShutdown(1000);
    logPrintln("debug: DriveWire settings saved, restarting");
    logFlush();
    esp_restart();
}

// --- video (Task 56a) ----------------------------------------------------------------------

// The GIME's registers are write-only, and reads at $FF00+ act on the chips: the shadow and the
// palette come from core 1 through the slot, as the Debug screen's Status page has them.
struct VideoCtx {
    DebugState st;
    bool legacy = false;
};

void videoOnCore1(void* p)
{
    VideoCtx& c = *static_cast<VideoCtx*>(p);
    menuStateOnCore1(&c.st);
    c.legacy = g_machine.gime.legacyLatched();
}

esp_err_t hGetVideo(httpd_req_t* req)
{
    VideoCtx c;
    if (!debugRunOnCore1(videoOnCore1, &c, kCore1TimeoutMs)) return sendTimeout(req);
    DbgVideoState v;
    memcpy(v.gime, c.st.gime, sizeof v.gime);
    memcpy(v.palette, c.st.palette, sizeof v.palette);
    v.legacy = c.legacy;
    v.composite = vgaMonitor() == MonitorType::Composite;
    v.artifact = artifactMode();
    vgaLut(v.lut);
    // The front buffer, read with no pause while core 1 may publish the next frame and start
    // writing over it: a torn read (lines of two frames, or a line half rewritten) is accepted,
    // as the picture accepts it.
    const LineState* const frame = g_machine.video.frontLines();
    DbgJson j(s_work->out, kOutMax);
    j.open('{');
    dbgVideoJson(v, frame, j);
    j.key("stats");
#ifdef VGA_STATS
    if (vgaStatsSnapshot(&s_work->vga)) dbgVgaStatsJson(s_work->vga, millis(), j);
    else j.raw("null");
#else
    j.raw("null");
#endif
    j.close('}');
    return sendOut(req, j);
}

#ifdef VGA_STATS
// Task 56c, diagnostic: exp=N sets the VGA callback's experiment switch (vgaSetExperiment).
esp_err_t hPostVideo(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    uint32_t exp = 0;
    const DbgArg r = a.u32("exp", &exp);
    if (r == DbgArg::Absent) return sendErr(req, HTTPD_400, "missing exp (0-3)");
    if (r == DbgArg::Bad || exp > 3) return sendErr(req, HTTPD_400, "bad exp (0-3)");
    if (!vgaSetExperiment(exp)) return sendErr(req, HTTPD_500, "no internal RAM for exp=1");
    logPrintf("debug: VGA experiment %u\n", unsigned(exp));
    char b[32];
    DbgJson j(b, sizeof b);
    j.open('{').key("exp").u(vgaExperiment()).close('}');
    return sendOut(req, j);
}
#endif

// Unknown routes and wrong methods: TTGO's WebServer answers both with 404.
esp_err_t hNotFound(httpd_req_t* req, httpd_err_code_t)
{
    sendErr(req, HTTPD_404, "not found");
#ifdef VGA_STATS
    logPrintf("debug: %s %.96s 404\n", req->method == HTTP_POST ? "POST" : "GET", req->uri);
#endif
    return ESP_OK;
}

struct Route {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*fn)(httpd_req_t*);
};

#ifdef VGA_STATS
// One Serial line a request: method, URI, status, and the handler's time. A slow reply can
// then be told apart from one that never reached httpd (Task 45 final review, M1).
esp_err_t hLogged(httpd_req_t* req)
{
    const Route& r = *static_cast<const Route*>(req->user_ctx);
    s_reqStatus = nullptr;
    const uint32_t t0 = millis();
    const esp_err_t e = r.fn(req);
    const uint32_t ms = millis() - t0;
    // Only the code ("200 OK" is "200"); a stream cut after its headers says so.
    const char* const st = s_reqStatus ? s_reqStatus : "---";
    logPrintf("debug: %s %.96s %.3s%s %u ms\n", r.method == HTTP_POST ? "POST" : "GET", req->uri, st,
                  e == ESP_OK ? "" : " (cut)", unsigned(ms));
    return e;
}
#endif

const Route kRoutes[] = {
    {"/api/status", HTTP_GET, hStatus},
    {"/api/pause", HTTP_POST, hPause},
    {"/api/resume", HTTP_POST, hResume},
    {"/api/registers", HTTP_GET, hGetRegisters},
    {"/api/registers", HTTP_POST, hPostRegisters},
    {"/api/mem", HTTP_GET, hGetMem},
    {"/api/mem", HTTP_POST, hPostMem},
    {"/api/inject", HTTP_POST, hInject},
    {"/api/reset", HTTP_POST, hReset},
    {"/api/machine", HTTP_GET, hGetMachine},
    {"/api/machine", HTTP_POST, hPostMachine},
    {"/api/nvram", HTTP_GET, hNvram},
    {"/api/screenshot.png", HTTP_GET, hScreenshot},
    {"/api/key", HTTP_POST, hKey},
    {"/api/disk", HTTP_GET, hGetDisk},
    {"/api/disk", HTTP_POST, hPostDisk},
    {"/api/bus", HTTP_GET, hGetBus},
    {"/api/bus", HTTP_POST, hPostBus},
    {"/api/becker", HTTP_GET, hGetBecker},
    {"/api/video", HTTP_GET, hGetVideo},
    {"/api/log", HTTP_GET, hLog},
#ifdef VGA_STATS
    {"/api/video", HTTP_POST, hPostVideo},
#endif
};
static_assert(sizeof kRoutes / sizeof kRoutes[0] <= kMaxUriHandlers, "kMaxUriHandlers");

// --- lifecycle (under s_lock) -----------------------------------------------------------

void logUrl()
{
    char ip[16];
    if (!wifiIp(ip, sizeof ip)) return;
    char url[sizeof s_url];
    snprintf(url, sizeof url, "http://%s/", ip);
    if (strcmp(url, s_url) == 0) return;
    strcpy(s_url, url);
    logPrintf("debug: %s\n", s_url);
}

bool start()
{
    s_work = static_cast<Work*>(heap_caps_malloc(sizeof(Work), MALLOC_CAP_SPIRAM));
    if (!s_work) {
        logPrintf("debug: no memory for the server (%u bytes PSRAM): not started\n", unsigned(sizeof(Work)));
        return false;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.task_priority = kPriority;
    cfg.stack_size = kStack;
    cfg.core_id = kCore;
    cfg.max_open_sockets = kMaxSockets;
    cfg.max_uri_handlers = kMaxUriHandlers;
    cfg.backlog_conn = kBacklog;
    cfg.lru_purge_enable = true;
    s_running.store(true, std::memory_order_relaxed);
    const esp_err_t e = httpd_start(&s_server, &cfg);
    if (e != ESP_OK) {
        s_running.store(false, std::memory_order_relaxed);
        s_server = nullptr;
        heap_caps_free(s_work);
        s_work = nullptr;
        logPrintf("debug: server start failed: %s\n", esp_err_to_name(e));
        return false;
    }
    for (const Route& r : kRoutes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = r.method;
#ifdef VGA_STATS
        u.handler = hLogged;
        u.user_ctx = const_cast<Route*>(&r);
#else
        u.handler = r.fn;
#endif
        const esp_err_t er = httpd_register_uri_handler(s_server, &u);
        if (er != ESP_OK) logPrintf("debug: route %s not registered: %s\n", r.uri, esp_err_to_name(er));
    }
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, hNotFound);
    httpd_register_err_handler(s_server, HTTPD_405_METHOD_NOT_ALLOWED, hNotFound);
    s_url[0] = 0;
    logUrl();
    // The Becker trace (/api/becker) lives as long as the server, with the port on.
    if (dwEnabled() && !dwTraceEnable(true)) logPrintln("debug: Becker trace off (no memory)");
    return true;
}

void stop(const char* why)
{
    httpd_stop(s_server);           // waits for the request in flight; its slot call has ended
    s_server = nullptr;
    // Before s_running drops: the trace's free waits for core 1 through the slot.
    if (dwEnabled()) dwTraceEnable(false);
    s_running.store(false, std::memory_order_relaxed);
    // Request bodies (a POST of anything) and the last nvram read passed through it.
    for (volatile uint8_t* p = reinterpret_cast<uint8_t*>(s_work); p < reinterpret_cast<uint8_t*>(s_work + 1); p++) *p = 0;
    heap_caps_free(s_work);
    s_work = nullptr;
    s_url[0] = 0;
    // No client is left to resume it.
    const bool held = pauseHeld(PauseOwner::Api);
    if (held) apiResume();
    logPrintf("debug: stopped (%s)%s\n", why, held ? ", API pause dropped" : "");
}

// Brings the server to what the setting and WiFi say.
void apply()
{
    const bool on = s_enabled.load(std::memory_order_relaxed) && s_network;
    const bool wifi = wifiState() == WifiState::Connected;
    if (on && wifi) {
        if (s_server) logUrl();     // a new address after a reconnect
        else if (!s_startFailed) s_startFailed = !start();
        return;
    }
    s_startFailed = false;
    if (s_server) stop(on ? "WiFi down" : "off");
}

} // namespace

void debugBegin(bool network, bool savedOn)
{
    s_lock = xSemaphoreCreateMutex();
    s_network = network;
    s_enabled.store(savedOn, std::memory_order_relaxed);
    if (savedOn && !network) logPrintln("debug: on in network.cfg, but network off: not started");
}

void debugTick()
{
    if (!s_lock) return;
    Lock lock;
    apply();
}

bool debugSetEnabled(bool on)
{
    if (!networkConfigSaveDebug(on)) return false;
    debugFollowSaved();
    return true;
}

void debugFollowSaved()
{
    Lock lock;
    s_enabled.store(networkDebugSaved(), std::memory_order_relaxed);
    s_startFailed = false;
    apply();
}

bool debugEnabled() { return s_enabled.load(std::memory_order_relaxed); }

void debugStatusText(char* out, size_t n)
{
    if (!s_enabled.load(std::memory_order_relaxed)) {
        snprintf(out, n, "Off");
        return;
    }
    char ip[16];
    if (s_running.load(std::memory_order_relaxed) && wifiIp(ip, sizeof ip)) snprintf(out, n, "http://%s", ip);
    else if (!s_network) snprintf(out, n, "On (Network Off)");
    else if (s_startFailed) snprintf(out, n, "On (failed)");
    else snprintf(out, n, "On (no WiFi)");
}

// The server on or not: the F3 menu's Debug screen asks through the slot too (Task 54).
void debugCore1Service() { s_slot.service(); }

bool debugRunOnCore1(DbgSlot::Fn fn, void* ctx, uint32_t timeoutMs)
{
    if (!s_slot.submit(fn, ctx)) return false;
    const uint32_t t0 = millis();
    while (!s_slot.done()) {
        if (millis() - t0 >= timeoutMs) {
            if (s_slot.cancel()) return false;      // withdrawn before core 1 took it: it never ran
            // Taken: fn runs now and is bounded; once done it has run, and that is a success.
            while (!s_slot.done()) vTaskDelay(1);
            break;
        }
        vTaskDelay(1);
    }
    s_slot.release();
    return true;
}
