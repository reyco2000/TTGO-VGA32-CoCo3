// license:BSD-3-Clause
// copyright-holders:Reinaldo Torres
// ============================================================================
//  COCO3  TTGO-VGA32
//  src/platform/wifi_sta.cpp
//  Written by Reinaldo Torres & Claude Code Opus 5.5
// ----------------------------------------------------------------------------
//  The WiFi station, on plain ESP-IDF.
// ============================================================================

// The WiFi station, with Network On and an SSID in network.cfg. Plain ESP-IDF: Arduino's
// WiFi class is built with this firmware's -DCONFIG_ESP32_WIFI_TASK_PINNED_TO_CORE_1 and
// the default buffers, which do not fit (platformio.ini, docs/perf.md "WiFi (Task 43a)").
//
// wifiBegin runs once on sysTask, before emuTask and vgaBegin: esp_wifi_init and
// esp_wifi_start may write flash (PHY calibration data), which turns the flash cache off,
// and the VGA interrupt reading PSRAM with the cache off crashed the board (docs/gime.md).
//
// esp_wifi_start returns before the WiFi task has enabled the PHY. On a board with no
// calibration in NVS yet, that enable calibrates and stores the result in flash: if it
// happens after vgaBegin the VGA interrupt crashes ("Cache disabled but cached memory
// region accessed", seen on the first Network On boot of 316f6fb). So start waits for
// WIFI_EVENT_STA_START (the PHY is up then) for up to kStartWaitMs before it returns to
// sysTask; on a timeout WiFi is stopped and deinitialised, still before the VGA, and the
// boot goes on with WiFi off. esp_wifi_connect comes only after STA_START.
//
// Since Task 43b's second fix round the VGA callback skips PSRAM while the cache is off
// (vga_out.cpp), so a flash write the driver still does after the VGA (the first connect on
// a fresh board stores PHY calibration / NVS data) costs blank lines, not a crash. The rules
// here stay: fewer flash writes, fewer blank lines.
//
// THE RULE after vgaBegin (the menu's WiFi screen, wifiTick): never esp_wifi_stop,
// esp_wifi_start, esp_wifi_init, esp_wifi_deinit or esp_wifi_set_mode, and never turn
// power save on. Each can disable and re-enable the PHY, which may calibrate it again and
// write flash. What is allowed: esp_wifi_set_config (storage RAM: no flash) and
// esp_wifi_connect to connect; esp_wifi_disconnect, with the retries turned off
// (WifiLink::stop), to disconnect; esp_wifi_scan_start/stop and the scan list calls.
//
// With Network On the driver is started even with no SSID in network.cfg, so the menu's
// WiFi screen can scan and connect (Task 43b).
//
// Everything is on core 0: the WiFi task (cfg.wifi_task_core_id), lwIP's (sdkconfig), the
// default event loop's (task_pin.cpp's --wrap), sysTask, inputTask (the menu). The event
// handlers only update the state under a mutex (s_lock); sysTask's wifiTick does the logging
// and the reconnects. A second mutex (s_api) is held across each decision and the driver
// call it leads to (a retry and its esp_wifi_connect; a menu stop and its disconnect), so a
// retry cannot rejoin after a menu Disconnect or Forget: inputTask outranks sysTask and
// could otherwise run between the two. Always s_api first, then s_lock, never the other way;
// the event handlers take s_lock only.
#include <Arduino.h>
#include <cstring>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/semphr.h"
#include "platform/platform.h"

namespace {

WifiLink s_link;
SemaphoreHandle_t s_lock;
// Under s_lock: the SSID the driver has (for the log and the menu; the password is never
// kept here), and a scan's end.
char s_ssid[kWifiSsidMax + 1];
// Scans started (a scan_start that returned OK) and SCAN_DONE events seen: the current scan
// has ended when they are equal. A cancelled scan's own SCAN_DONE, coming late, is the one
// it was owed and does not end the next scan early.
uint32_t s_scansStarted, s_scansDone;
SemaphoreHandle_t s_api;
bool s_driver;                      // started at boot; written before inputTask exists
// The most scan records taken from the driver (~80 bytes each, PSRAM): it lists them
// strongest first, so the weakest are the ones lost past this.
constexpr uint16_t kScanRecordsMax = 32;
// WIFI_EVENT_STA_START: given once by the handler, taken by startDriver.
SemaphoreHandle_t s_staStart;
constexpr uint32_t kStartWaitMs = 5000;

// Network Off, or wifiBegin not reached: no lock yet, and nothing changes the link.
struct Lock {
    Lock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { if (s_lock) xSemaphoreGive(s_lock); }
};
struct Api {
    Api() { if (s_api) xSemaphoreTake(s_api, portMAX_DELAY); }
    ~Api() { if (s_api) xSemaphoreGive(s_api); }
};

void onEvent(void*, esp_event_base_t base, int32_t id, void* data)
{
    const uint32_t now = millis();
    Lock lock;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_staStart) xSemaphoreGive(s_staStart);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_link.disconnected(static_cast<wifi_event_sta_disconnected_t*>(data)->reason, now);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        s_scansDone++;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        // addr is in network order: its bytes in memory are a.b.c.d.
        const auto* e = static_cast<ip_event_got_ip_t*>(data);
        s_link.gotIp(reinterpret_cast<const uint8_t*>(&e->ip_info.ip.addr), now);
    }
}

bool ok(esp_err_t e, const char* what)
{
    if (e == ESP_OK) return true;
    Serial.printf("wifi: %s failed: %s, WiFi off\n", what, esp_err_to_name(e));
    return false;
}

void printHeap(const char* when)
{
    constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    Serial.printf("wifi: heap %s: internal free=%u low-water=%u largest=%u\n", when,
                  unsigned(heap_caps_get_free_size(caps)), unsigned(heap_caps_get_minimum_free_size(caps)),
                  unsigned(heap_caps_get_largest_free_block(caps)));
}

void printTaskCore(const char* name)
{
    const TaskHandle_t t = xTaskGetHandle(name);
    if (t) Serial.printf("wifi: task '%s' affinity core %d\n", name, int(xTaskGetAffinity(t)));
    else Serial.printf("wifi: task '%s' not found\n", name);
}

// Every step in order; false at the first that fails. Past esp_wifi_init the driver is
// deinitialised again (still before the VGA), so its ~56 KB go back to the heap; netif and
// the event loop stay, unused. Nothing calls the driver again, and the boot goes on.
bool startDriver(const NetWifi& cfg);

bool start(const NetWifi& cfg)
{
    printHeap("before");
    if (!ok(esp_netif_init(), "esp_netif_init")) return false;
    // Already there is fine: nothing else here makes it, but it costs nothing to allow.
    const esp_err_t loop = esp_event_loop_create_default();
    if (loop != ESP_ERR_INVALID_STATE && !ok(loop, "esp_event_loop_create_default")) return false;
    if (!esp_netif_create_default_wifi_sta()) {
        Serial.println("wifi: esp_netif_create_default_wifi_sta failed, WiFi off");
        return false;
    }
    s_staStart = xSemaphoreCreateBinary();
    if (!s_staStart) {
        Serial.println("wifi: no memory for the start semaphore, WiFi off");
        return false;
    }
    if (!ok(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_START, onEvent, nullptr, nullptr),
            "register STA_START") ||
        !ok(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, onEvent, nullptr, nullptr),
            "register WIFI_EVENT") ||
        !ok(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, onEvent, nullptr, nullptr),
            "register SCAN_DONE") ||
        !ok(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr, nullptr),
            "register IP_EVENT"))
        return false;

    // The lean set the board took (progress.md, 2026-11-05): the defaults ask for more
    // internal RAM than there is (ESP_ERR_NO_MEM). Core 0: the build flag makes it 1.
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.static_rx_buf_num = 4;
    init.dynamic_rx_buf_num = 16;
    init.tx_buf_type = 0;
    init.static_tx_buf_num = 4;
    init.ampdu_rx_enable = 0;
    init.ampdu_tx_enable = 0;
    init.nvs_enable = 0;
    init.wifi_task_core_id = 0;
    if (!ok(esp_wifi_init(&init), "esp_wifi_init")) return false;
    printHeap("after esp_wifi_init");
    if (startDriver(cfg)) return true;
    ok(esp_wifi_deinit(), "esp_wifi_deinit");
    printHeap("after esp_wifi_deinit");
    return false;
}

// The station's config for w, given to the driver (storage RAM: no flash write).
esp_err_t setConfig(const NetWifi& w)
{
    wifi_config_t wc = {};
    memcpy(wc.sta.ssid, w.ssid, strlen(w.ssid));                    // 32 bytes, no NUL needed
    memcpy(wc.sta.password, w.password, strlen(w.password));
    // Arduino's WiFi.begin takes WPA2 at the least, as TTGO-VGA32-COCO does through it.
    wc.sta.threshold.authmode = w.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    const esp_err_t set = esp_wifi_set_config(WIFI_IF_STA, &wc);
    for (volatile uint8_t* p = reinterpret_cast<uint8_t*>(&wc); p < reinterpret_cast<uint8_t*>(&wc) + sizeof wc; p++)
        *p = 0;     // the driver has its copy
    return set;
}

// After esp_wifi_init: configure, start. False at the first step that fails. cfg's SSID
// empty: started with no network to join (the menu can scan and pick one).
bool startDriver(const NetWifi& cfg)
{
    if (!ok(esp_wifi_set_storage(WIFI_STORAGE_RAM), "esp_wifi_set_storage") ||
        !ok(esp_wifi_set_mode(WIFI_MODE_STA), "esp_wifi_set_mode"))
        return false;
    if (cfg.ssid[0] && !ok(setConfig(cfg), "esp_wifi_set_config")) return false;

    if (!ok(esp_wifi_start(), "esp_wifi_start")) {
        esp_wifi_stop();    // whatever it got as far as, before the deinit
        return false;
    }
    // The PHY is enabled (and on a first boot calibrated, into flash) by the WiFi task
    // after esp_wifi_start returns: wait for it here, before the VGA starts.
    const uint32_t t0 = millis();
    if (xSemaphoreTake(s_staStart, pdMS_TO_TICKS(kStartWaitMs)) != pdTRUE) {
        Serial.printf("wifi: no STA_START in %u ms, WiFi off\n", unsigned(kStartWaitMs));
        esp_wifi_stop();
        return false;
    }
    Serial.printf("wifi: STA_START after %u ms\n", unsigned(millis() - t0));
    // Latency for DriveWire: TTGO-VGA32-COCO does setSleep(false).
    ok(esp_wifi_set_ps(WIFI_PS_NONE), "esp_wifi_set_ps");
    printHeap("after esp_wifi_start");
    printTaskCore("wifi");
    printTaskCore("tiT");
    printTaskCore("sys_evt");
    return true;
}

} // namespace

void wifiBegin(bool network, WifiCfg cfg, const NetWifi& wifi)
{
    if (!network) {
        s_link.off();
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    s_api = xSemaphoreCreateMutex();
    if (!s_lock || !s_api) {
        s_link.startFailed();
        Serial.println("wifi: no memory for its lock, WiFi off");
        return;
    }
    // No network to join: the driver is started all the same, for the menu's scan.
    static const NetWifi kNone = {};
    if (!start(cfg == WifiCfg::Ok ? wifi : kNone)) {
        Lock lock;
        s_link.startFailed();
        return;
    }
    s_driver = true;
    if (cfg != WifiCfg::Ok) {
        Lock lock;
        s_link.noConfig(cfg != WifiCfg::None);
        Serial.println(cfg == WifiCfg::None ? "wifi: no ssid in network.cfg, not connecting"
                                            : "wifi: bad network.cfg, not connecting");
        return;
    }
    {
        Lock lock;
        strcpy(s_ssid, wifi.ssid);
    }
    Serial.printf("wifi: connecting to \"%s\"\n", wifi.ssid);
    {
        Lock lock;
        s_link.connecting();
    }
    const esp_err_t e = esp_wifi_connect();
    if (e != ESP_OK) {
        Serial.printf("wifi: esp_wifi_connect: %s\n", esp_err_to_name(e));
        Lock lock;
        s_link.disconnected(0, millis());
    }
}

void wifiTick()
{
    static uint32_t s_logged = 0;
    const uint32_t now = millis();
    bool retry, report, changed;
    WifiLink link;
    char ssid[kWifiSsidMax + 1];
    esp_err_t connectErr = ESP_OK;
    {
        // The retry's decision and its connect under s_api: no menu stop between them.
        // The logging comes after, out of it.
        Api api;
        {
            Lock lock;
            retry = s_link.retryDue(now);
            if (retry) s_link.connecting();
            report = s_link.heapReportDue(now);
        }
        if (retry) {
            connectErr = esp_wifi_connect();
            if (connectErr != ESP_OK) {
                Lock lock;
                s_link.disconnected(0, now);
            }
        }
        Lock lock;
        link = s_link;
        strcpy(ssid, s_ssid);
    }
    changed = link.changes() != s_logged;
    s_logged = link.changes();
    if (changed) {
        char ip[16];
        switch (link.state()) {
        case WifiState::Connected:
            link.ip(ip, sizeof ip);
            Serial.printf("wifi: connected to \"%s\", ip %s\n", ssid, ip);
            break;
        case WifiState::Failed:
            if (link.retrying())
                Serial.printf("wifi: disconnected, reason %u, retry in %u s\n", unsigned(link.reason()),
                              unsigned(link.lastRetryDelayMs() / 1000));
            break;
        case WifiState::Connecting:
            if (retry) Serial.printf("wifi: reconnecting to \"%s\"\n", ssid);
            break;
        case WifiState::Stopped:
            Serial.println("wifi: stopped, no retries");
            break;
        default:
            break;
        }
    }
    if (connectErr != ESP_OK) Serial.printf("wifi: esp_wifi_connect: %s\n", esp_err_to_name(connectErr));
    if (report) printHeap("10 s after connecting");
}

WifiState wifiState()
{
    Lock lock;
    return s_link.state();
}

bool wifiIp(char* out, size_t n)
{
    Lock lock;
    return s_link.ip(out, n);
}

void wifiStatusText(char* out, size_t n)
{
    Lock lock;
    s_link.text(out, n);
}

void wifiPanel(WifiPanel* out)
{
    Lock lock;
    s_link.stateText(out->state, sizeof out->state);
    strcpy(out->ssid, s_ssid);
    s_link.ip(out->ip, sizeof out->ip);
}

bool wifiDriverUp() { return s_driver; }

bool wifiScanStart()
{
    if (!s_driver) return false;
    Api api;
    bool leave = false;
    {
        Lock lock;
        // A connection being tried makes the scan fail (ESP_ERR_WIFI_STATE): stopped, as
        // TTGO-VGA32-COCO does; the user is about to pick a network anyway.
        const WifiState st = s_link.state();
        if (st == WifiState::Connecting || (st == WifiState::Failed && s_link.retrying())) {
            s_link.stop(millis());
            leave = true;
        }
    }
    if (leave) esp_wifi_disconnect();
    printHeap("before scan");
    esp_err_t e = ESP_FAIL;
    // The driver may still be leaving: up to half a second of tries.
    for (int i = 0; i < 10; i++) {
        e = esp_wifi_scan_start(nullptr, false);
        if (e != ESP_ERR_WIFI_STATE) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (e != ESP_OK) {
        Serial.printf("wifi: esp_wifi_scan_start: %s\n", esp_err_to_name(e));
        return false;
    }
    {
        Lock lock;
        s_scansStarted++;
    }
    Serial.println("wifi: scanning");
    return true;
}

bool wifiScanDone()
{
    Lock lock;
    return s_scansStarted != 0 && s_scansDone == s_scansStarted;
}

int wifiScanTake(WifiNet* out, int max)
{
    if (!s_driver) return -1;
    Api api;
    uint16_t found = 0;
    if (esp_wifi_scan_get_ap_num(&found) != ESP_OK) {
        esp_wifi_clear_ap_list();
        return -1;
    }
    uint16_t n = found < kScanRecordsMax ? found : kScanRecordsMax;
    auto* rec = static_cast<wifi_ap_record_t*>(
        n ? heap_caps_malloc(n * sizeof(wifi_ap_record_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr);
    if (n && !rec) {
        Serial.println("wifi: no memory for the scan records");
        esp_wifi_clear_ap_list();
        return -1;
    }
    // Low-water now: the driver's own list was at its largest while it scanned.
    printHeap("scan done");
    // This frees the driver's list; the clear frees what was past the n taken.
    const esp_err_t e = n ? esp_wifi_scan_get_ap_records(&n, rec) : ESP_OK;
    esp_wifi_clear_ap_list();
    int count = 0;
    if (e == ESP_OK)
        for (uint16_t i = 0; i < n; i++)
            wifiNetAdd(out, count, max, rec[i].ssid, sizeof rec[i].ssid, rec[i].rssi, rec[i].authmode != WIFI_AUTH_OPEN);
    heap_caps_free(rec);
    if (e != ESP_OK) {
        Serial.printf("wifi: esp_wifi_scan_get_ap_records: %s\n", esp_err_to_name(e));
        return -1;
    }
    Serial.printf("wifi: scan found %u, listed %d\n", unsigned(found), count);
    return count;
}

void wifiScanCancel()
{
    if (!s_driver) return;
    Api api;
    esp_wifi_scan_stop();
    // The stopped scan's SCAN_DONE comes through the event loop: wait for it a little, so
    // the next scan's count starts even. One that does not come in 200 ms is given up on.
    for (int i = 0; i < 20; i++) {
        {
            Lock lock;
            if (s_scansDone == s_scansStarted) break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    esp_wifi_clear_ap_list();
    Lock lock;
    s_scansDone = s_scansStarted;
}

bool wifiConnectTo(const NetWifi& w)
{
    if (!s_driver) return false;
    Api api;
    {
        Lock lock;
        s_link.stop(millis());      // a connection there now: its leave event is not a failure
    }
    esp_wifi_disconnect();
    const esp_err_t set = setConfig(w);
    if (set != ESP_OK) {
        // Only this connect failed: the driver is still up, Stopped.
        Serial.printf("wifi: esp_wifi_set_config: %s, not connecting\n", esp_err_to_name(set));
        return false;
    }
    {
        Lock lock;
        strcpy(s_ssid, w.ssid);
        s_link.userConnect();
    }
    Serial.printf("wifi: connecting to \"%s\" (menu)\n", w.ssid);
    const esp_err_t e = esp_wifi_connect();
    if (e != ESP_OK) {
        Serial.printf("wifi: esp_wifi_connect: %s\n", esp_err_to_name(e));
        Lock lock;
        s_link.disconnected(0, millis());
    }
    return true;
}

void wifiDisconnect()
{
    if (!s_driver) return;
    Api api;
    {
        Lock lock;
        s_link.stop(millis());
    }
    esp_wifi_disconnect();
    Serial.println("wifi: disconnected from the menu");
}

void wifiForgetDriver()
{
    if (!s_driver) return;
    Api api;
    {
        Lock lock;
        s_link.stop(millis());
        s_ssid[0] = 0;
    }
    esp_wifi_disconnect();
    // The driver's copy of the old SSID and password goes too (storage RAM: no flash).
    wifi_config_t wc = {};
    const esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (e != ESP_OK) Serial.printf("wifi: esp_wifi_set_config (forget): %s\n", esp_err_to_name(e));
    Serial.println("wifi: network forgotten, disconnected");
}
