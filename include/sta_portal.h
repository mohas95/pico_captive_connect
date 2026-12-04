#pragma once
// Station-mode configuration web page (MQTT settings, re-provision). Internal.

// Start the STA-mode web server on port 80 (all interfaces, so it keeps
// working if DHCP hands out a different address after a reconnect).
bool sta_http_start(void);
