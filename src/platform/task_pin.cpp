// license:BSD-3-Clause
// copyright-holders:reyco
// Core 1 is emulation only, but FabGL's Mouse::begin and Keyboard::enableVirtualKeys use
// plain xTaskCreate, which leaves a task free to run on either core: it would run on
// core 1 whenever emuTask waits for its frame, and be starved there by it. FreeRTOS here
// has no way to change a task's core afterwards, so the linker sends every creation
// through this function (--wrap in platformio.ini). task.h's xTaskCreate is an inline
// that calls xTaskCreatePinnedToCore, which is how library code reaches it. Tasks that
// asked for a core keep it.
#include <Arduino.h>
#include "platform/platform.h"

namespace {
constexpr int kMaxListed = 8;
TaskHandle_t s_forced[kMaxListed];
int s_forcedCount;
} // namespace

extern "C" BaseType_t __real_xTaskCreatePinnedToCore(TaskFunction_t, const char*, uint32_t, void*, UBaseType_t,
                                                     TaskHandle_t*, BaseType_t);

extern "C" BaseType_t __wrap_xTaskCreatePinnedToCore(TaskFunction_t code, const char* name, uint32_t stack, void* arg,
                                                     UBaseType_t priority, TaskHandle_t* handle, BaseType_t core)
{
    const bool forced = core == tskNO_AFFINITY;
    TaskHandle_t created = nullptr;
    const BaseType_t r = __real_xTaskCreatePinnedToCore(code, name, stack, arg, priority, &created, forced ? 0 : core);
    if (handle) *handle = created;
    if (forced && r == pdPASS) {
        if (s_forcedCount < kMaxListed) s_forced[s_forcedCount] = created;
        s_forcedCount++;
    }
    return r;
}

void taskPinReport()
{
    Serial.printf("tasks asked for no core: %d\n", s_forcedCount);
    for (int i = 0; i < s_forcedCount && i < kMaxListed; i++)
        Serial.printf("  task %p '%s' affinity core %d\n", s_forced[i], pcTaskGetTaskName(s_forced[i]),
                      int(xTaskGetAffinity(s_forced[i])));
}
