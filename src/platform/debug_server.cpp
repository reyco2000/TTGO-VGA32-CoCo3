// license:BSD-3-Clause
// copyright-holders:reyco
// The debug HTTP API (Task 45): TTGO-VGA32-COCO's routes and JSON field names, so its MCP
// bridge works unchanged, written anew on ESP-IDF's esp_http_server (no Arduino WiFi class
// here, so no Arduino WebServer). The pure part (parsing, JSON, the slot, the pause holders)
// is debug_logic.h, under host tests.
//
// One httpd task on core 0 below dwTask's priority, at most 2 sockets with LRU purge. Off is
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
#include "freertos/semphr.h"
#include "platform/platform.h"
#include "platform/version.h"

using namespace emu;

namespace {

constexpr uint32_t kStack = 4096;               // srv_stack_free in /api/status reports the margin
constexpr UBaseType_t kPriority = 0;            // below dwTask's 1
constexpr BaseType_t kCore = 0;
constexpr uint16_t kMaxSockets = 2;
// 45b's 12 routes, 45d's screenshot, key, disk and bus (6) and 45e's becker, with room.
constexpr uint16_t kMaxUriHandlers = 24;
constexpr uint32_t kCore1TimeoutMs = 1000;      // then 504, as TTGO's
constexpr uint32_t kPauseWaitMs = 500;
constexpr uint32_t kMachineType = 4;            // TTGO's number for the CoCo 3
constexpr const char* kMachineName = "CoCo 3";
constexpr uint32_t kApiVersion = 1;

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
};
static_assert(kBodyMax >= kNetCfgMax, "nvram reads the file into body");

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

esp_err_t sendJson(httpd_req_t* req, const char* status, const char* body, size_t len)
{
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

constexpr const char* kHttp504 = "504 Gateway Timeout";

esp_err_t sendOut(httpd_req_t* req, const DbgJson& j)
{
    if (!j.ok()) return sendErr(req, HTTPD_500, "reply too big");
    return sendJson(req, HTTPD_200, j.c_str(), j.size());
}

esp_err_t sendTimeout(httpd_req_t* req) { return sendErr(req, kHttp504, "rpc timeout"); }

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
            if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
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

// A reset asked for here, done: emuTask takes it at its next frame or pause tick, so a request
// after this reply sees the machine reset, paused or not. False if it was not taken in time.
bool requestReset(int kind)
{
    menuRequestReset(g_resetRequest, kind);
    const uint32_t t0 = millis();
    while (emuResetPending()) {
        if (millis() - t0 >= kCore1TimeoutMs) return false;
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
    j.key("paused").b(paused).key("firmware").s(FIRMWARE_VERSION).key("api").u(kApiVersion);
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
    j.close('}');
    return sendOut(req, j);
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

struct RegCtx {
    DbgRegWrite w;
    bool write = false, refused = false, hd6309 = false;
    Regs6809 r{};
    uint64_t cycles = 0;
};

void regsOnCore1(void* p)
{
    RegCtx& c = *static_cast<RegCtx*>(p);
    c.hd6309 = g_machine.cpu.model() == CpuModel::HD6309;
    if (c.write) {
        if (c.w.has6309() && !c.hd6309) {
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
};

void memOnCore1(void* p)
{
    MemCtx& c = *static_cast<MemCtx*>(p);
    const uint32_t limit = c.phys ? g_machine.mem.blockCount() * 8192 : 0x10000;
    c.inRange = dbgMemRange(c.addr, c.len, limit);
    if (!c.inRange) return;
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
    char b[96];
    DbgJson j(b, sizeof b);
    j.open('{').key("addr").u(addr).key("written").u(uint32_t(n)).key("pc_set").b(c.setPc);
    j.key("resumed").b(resume).close('}');
    return sendOut(req, j);
}

esp_err_t hReset(httpd_req_t* req)
{
    DbgArgs a;
    if (!readArgs(req, &a)) return ESP_OK;
    const bool hard = a.flag("hard");
    // In place, paused or not (emuTask's pause loop takes it too), as TTGO's.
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

// Unknown routes and wrong methods: TTGO's WebServer answers both with 404.
esp_err_t hNotFound(httpd_req_t* req, httpd_err_code_t)
{
    sendErr(req, HTTPD_404, "not found");
    return ESP_OK;
}

struct Route {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*fn)(httpd_req_t*);
};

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
    Serial.printf("debug: %s\n", s_url);
}

bool start()
{
    s_work = static_cast<Work*>(heap_caps_malloc(sizeof(Work), MALLOC_CAP_SPIRAM));
    if (!s_work) {
        Serial.printf("debug: no memory for the server (%u bytes PSRAM): not started\n", unsigned(sizeof(Work)));
        return false;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.task_priority = kPriority;
    cfg.stack_size = kStack;
    cfg.core_id = kCore;
    cfg.max_open_sockets = kMaxSockets;
    cfg.max_uri_handlers = kMaxUriHandlers;
    cfg.backlog_conn = kMaxSockets;
    cfg.lru_purge_enable = true;
    s_running.store(true, std::memory_order_relaxed);
    const esp_err_t e = httpd_start(&s_server, &cfg);
    if (e != ESP_OK) {
        s_running.store(false, std::memory_order_relaxed);
        s_server = nullptr;
        heap_caps_free(s_work);
        s_work = nullptr;
        Serial.printf("debug: server start failed: %s\n", esp_err_to_name(e));
        return false;
    }
    for (const Route& r : kRoutes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = r.method;
        u.handler = r.fn;
        const esp_err_t er = httpd_register_uri_handler(s_server, &u);
        if (er != ESP_OK) Serial.printf("debug: route %s not registered: %s\n", r.uri, esp_err_to_name(er));
    }
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, hNotFound);
    httpd_register_err_handler(s_server, HTTPD_405_METHOD_NOT_ALLOWED, hNotFound);
    s_url[0] = 0;
    logUrl();
    return true;
}

void stop(const char* why)
{
    httpd_stop(s_server);           // waits for the request in flight; its slot call has ended
    s_server = nullptr;
    s_running.store(false, std::memory_order_relaxed);
    // Request bodies (a POST of anything) and the last nvram read passed through it.
    for (volatile uint8_t* p = reinterpret_cast<uint8_t*>(s_work); p < reinterpret_cast<uint8_t*>(s_work + 1); p++) *p = 0;
    heap_caps_free(s_work);
    s_work = nullptr;
    s_url[0] = 0;
    // No client is left to resume it.
    const bool held = pauseHeld(PauseOwner::Api);
    if (held) apiResume();
    Serial.printf("debug: stopped (%s)%s\n", why, held ? ", API pause dropped" : "");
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
    if (savedOn && !network) Serial.println("debug: on in network.cfg, but network off: not started");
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
    Lock lock;
    s_enabled.store(on, std::memory_order_relaxed);
    s_startFailed = false;
    apply();
    return true;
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

void debugCore1Service()
{
    if (s_running.load(std::memory_order_relaxed)) s_slot.service();
}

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
