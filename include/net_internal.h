#pragma once
// Internal hooks shared between the core and the web portals.
// The portal handlers run inside lwIP callbacks (Wi-Fi interrupt context), where
// writing flash or sleeping is not allowed. They only *request* actions here;
// net_task() carries them out from the main loop.

#include "creds_store.h"

// Ask net_task() to save these settings to flash and then reboot.
void net_request_save_and_reboot(const DeviceCreds &c);

// Current in-RAM settings (loaded at boot). Read-only.
const DeviceCreds &net_current_creds();

// Small status snapshot for the STA web page.
bool net_status_mqtt_connected();
