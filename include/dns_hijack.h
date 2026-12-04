#pragma once
// Captive-portal DNS responder (setup mode). Internal.
#include "lwip/ip4_addr.h"

// Both take the lwIP lock; call from main-loop context.
bool dns_hijack_start(ip4_addr_t ap_ip);
void dns_hijack_stop();
