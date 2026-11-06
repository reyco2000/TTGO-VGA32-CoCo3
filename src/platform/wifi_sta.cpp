// license:BSD-3-Clause
// copyright-holders:reyco
// The WiFi station, with Network On and an SSID in network.cfg. Plain ESP-IDF: Arduino's
// WiFi class is built with this firmware's -DCONFIG_ESP32_WIFI_TASK_PINNED_TO_CORE_1 and
// the default buffers, which do not fit (platformio.ini, docs/perf.md "WiFi (Task 43a)").
//
// wifiBegin runs once on sysTask, before emuTask and vgaBegin: esp_wifi_init and
// esp_wifi_start may write flash (PHY calibration data), which turns the flash cache off,
// and the VGA interrupt reading PSRAM with the cache off crashed the board (docs/gime.md).
// After that nothing here writes flash: storage is RAM and NVS is off.
//
// Everything is on core 0: the WiFi task (cfg.wifi_task_core_id), lwIP's (sdkconfig), the
// default event loop's (task_pin.cpp's --wrap), sysTask. The event handlers only update
// the state under a mutex; sysTask's wifiTick does the logging and the reconnects.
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
char s_ssid[kWifiSsidMax + 1];      // for the log; the password is never kept here

// Network Off, or wifiBegin not reached: no lock yet, and nothing changes the link.
struct Lock {
    Lock() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { if (s_lock) xSemaphoreGive(s_lock); }
};

void onEvent(void*, esp_event_base_t base, int32_t id, void* data)
{
    const uint32_t now = millis();
    Lock lock;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_link.disconnected(static_cast<wifi_event_sta_disconnected_t*>(data)->reason, now);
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
    if (!ok(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, onEvent, nullptr, nullptr),
            "register WIFI_EVENT") ||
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

// After esp_wifi_init: configure, start. False at the first step that fails.
bool startDriver(const NetWifi& cfg)
{
    if (!ok(esp_wifi_set_storage(WIFI_STORAGE_RAM), "esp_wifi_set_storage") ||
        !ok(esp_wifi_set_mode(WIFI_MODE_STA), "esp_wifi_set_mode"))
        return false;

    wifi_config_t wc = {};
    memcpy(wc.sta.ssid, cfg.ssid, strlen(cfg.ssid));                // 32 bytes, no NUL needed
    memcpy(wc.sta.password, cfg.password, strlen(cfg.password));
    // Arduino's WiFi.begin takes WPA2 at the least, as TTGO-VGA32-COCO does through it.
    wc.sta.threshold.authmode = cfg.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    const esp_err_t set = esp_wifi_set_config(WIFI_IF_STA, &wc);
    memset(&wc, 0, sizeof wc);      // the driver has its copy
    if (!ok(set, "esp_wifi_set_config")) return false;

    if (!ok(esp_wifi_start(), "esp_wifi_start")) {
        esp_wifi_stop();    // whatever it got as far as, before the deinit
        return false;
    }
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
    if (cfg != WifiCfg::Ok) {
        s_link.noConfig(cfg != WifiCfg::None);
        Serial.println(cfg == WifiCfg::None ? "wifi: no ssid in network.cfg, WiFi off" : "wifi: bad network.cfg, WiFi off");
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) {
        s_link.startFailed();
        Serial.println("wifi: no memory for its lock, WiFi off");
        return;
    }
    strcpy(s_ssid, wifi.ssid);
    if (!start(wifi)) {
        Lock lock;
        s_link.startFailed();
        return;
    }
    Serial.printf("wifi: connecting to \"%s\"\n", s_ssid);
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
    {
        Lock lock;
        retry = s_link.retryDue(now);
        if (retry) s_link.connecting();
        report = s_link.heapReportDue(now);
        link = s_link;
    }
    changed = link.changes() != s_logged;
    s_logged = link.changes();
    if (changed) {
        char ip[16];
        switch (link.state()) {
        case WifiState::Connected:
            link.ip(ip, sizeof ip);
            Serial.printf("wifi: connected to \"%s\", ip %s\n", s_ssid, ip);
            break;
        case WifiState::Failed:
            if (link.retrying())
                Serial.printf("wifi: disconnected, reason %u, retry in %u s\n", unsigned(link.reason()),
                              unsigned(link.lastRetryDelayMs() / 1000));
            break;
        case WifiState::Connecting:
            if (retry) Serial.printf("wifi: reconnecting to \"%s\"\n", s_ssid);
            break;
        default:
            break;
        }
    }
    if (retry) {
        const esp_err_t e = esp_wifi_connect();
        if (e != ESP_OK) {
            Serial.printf("wifi: esp_wifi_connect: %s\n", esp_err_to_name(e));
            Lock lock;
            s_link.disconnected(0, now);
        }
    }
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
