// license:BSD-3-Clause
// copyright-holders:reyco
#include <Arduino.h>
#include "emu/coco3.h"

extern emu::Coco3 g_machine;

// Volatile so the linker keeps the machine and the IRAM interpreter until the
// emulation task exists. Nothing runs yet: RAM is not attached.
static emu::Coco3* volatile g_machineRef = &g_machine;

void setup()
{
    Serial.begin(115200);
    Serial.println("coco3 boot");
}

void loop()
{
    delay(1000);
    if (g_machineRef->frameCount == UINT64_MAX) g_machineRef->runFrame();
}
