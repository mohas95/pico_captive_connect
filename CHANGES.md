# Changelog

All notable changes to this project are documented here.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project uses [Semantic Versioning](https://semver.org/) (`vMAJOR.MINOR.PATCH`).
While the version is `0.x`, minor releases may include breaking changes; they are listed under **Changed** with an upgrade note.

## [v0.2.0] — 2026-12-04

Stability release. Fixes the random crashes, MQTT publish failures and Wi-Fi reconnection problems seen when the library is used in real projects.

### Fixed
- **Random crashes / memory corruption:** lwIP was called from the main loop without the lock that `pico_cyw43_arch_lwip_threadsafe_background` requires. Every lwIP call from main-loop code is now wrapped in `cyw43_arch_lwip_begin()` / `cyw43_arch_lwip_end()`.
- **Race on lwIP timers:** `net_task()` called `sys_check_timeouts()`, which the SDK already runs in the background. Removed.
- **Crash after an MQTT disconnect (use-after-free):** the MQTT client was freed while still connected, and from inside lwIP's own callback, after which lwIP kept using the freed memory. The client is now allocated once and reused for every reconnect. It is never freed.
- **"Constantly fails to send":**
  - After a short Wi-Fi drop, publishes went into a dead TCP connection until `ERR_MEM`. The MQTT session is now closed as soon as Wi-Fi is lost and reopened when it returns.
  - The keep-alive interval is now 30 s, so a broker that goes silent is detected within about 45 s.
  - Every device without a hostname used the MQTT client ID `pico-client`, so the broker kept disconnecting devices that shared it. The default ID is now unique per board (`pico-XXXXXX`).
  - lwIP's default 256-byte MQTT output buffer meant messages over ~250 bytes could never be sent. Raised to 1024 bytes, with a clear error if a message is still too large.
- **Wi-Fi did not reconnect:**
  - `CYW43_LINK_FAIL` was not treated as "down", so the device could sit disconnected forever.
  - Link status now checks the station interface (`cyw43_tcpip_link_status`) instead of whichever interface happened to be first in lwIP's list.
  - Recovery no longer reboots into setup mode after 30 s. The device rejoins in place with backoff (2 s → 60 s). A reboot happens only as a last resort after 10 minutes, and that is configurable.
- **Router slower to boot than the Pico:** the device now makes 3 join attempts, and retries when the network isn't visible yet, before falling back to setup mode.
- **Flash writes:**
  - `flash_range_program()` was given a length that wasn't a multiple of 256 bytes. It is now padded.
  - Writes now use `flash_safe_execute()`.
  - Writes are no longer done from inside lwIP callbacks (interrupt context). The web pages request a save, and `net_task()` performs it from the main loop.
- **`sleep_ms()` inside lwIP callbacks** (the STA page's save and re-provision handlers) has been removed.
- **Web portal:**
  - Form data that arrived in a separate TCP packet from the headers (common on iOS and Chrome) was silently lost while the page still said "Saved".
  - Requests are now reassembled using `Content-Length`.
  - Idle connections are closed after 10 s, and connections are released on error, so phones probing for the captive portal can no longer use up lwIP's TCP connection pool.
  - Saved values shown in the form are HTML-escaped.
  - Form fields are URL-decoded before being truncated.
- **Captive-portal DNS:**
  - Replies were malformed when the query included extra records (EDNS, sent by most modern phones).
  - Non-A queries (e.g. AAAA) were answered with an A record.
  - Chained packet buffers were not handled.
- **Debug builds:** lwIP TCP debug output was enabled and printed from interrupt context, slowing networking enough to cause timeouts. All lwIP debug output is now off by default.
- **Setup-mode retry:** the periodic reboot to retry saved Wi-Fi no longer happens while someone is connected to the setup network.
- **WPA/WPA2 mixed-mode and open networks:** both can now be joined. Authentication was hard-coded to WPA2-AES.
- **STA web server:** now listens on all addresses, so it keeps working if DHCP assigns a new IP after a reconnect.

### Added
- Non-blocking `net_init()`: it returns immediately, and joining happens in `net_task()`. The watchdog can now be enabled before or after `net_init()`.
- Automatic MQTT connect and reconnect with exponential backoff (2 s → 60 s). Calling `mqtt_try_connect()` is no longer needed.
- Automatic re-subscription: topics registered with `subscribe_mqtt()` are re-subscribed every time the session comes back. Multiple subscriptions (default 8), each with its own callback, and MQTT wildcards `+` and `#`.
- Incoming MQTT messages are queued and delivered from `net_task()` in main-loop context, so callbacks can safely call `publish_mqtt()`, `printf()`, etc.
- `publish_mqtt_ex()` with QoS (0/1) and retain flag.
- `net_in_setup_mode()`.
- The device hostname is sent to the router via DHCP, so it shows up by name in the router's client list.
- Captive-portal redirect: unknown URLs (phones' connectivity checks) get a 302 redirect to the setup page, which triggers the "Sign in to network" prompt.
- The STA configuration page shows Wi-Fi network, MQTT status and library version. The MQTT password is kept if the field is left blank, and there is a "Clear saved password" option.
- Compile-time settings (`PCC_*` macros in `include/pcc_config.h`) for the AP name/password, Wi-Fi auth and power mode, retry timings, MQTT limits, and more.
- CMake option `PICO_CAPTIVE_CONNECT_DEFAULT_LWIPOPTS` (default `ON`). Set it `OFF` to use your project's own `lwipopts.h`.
- Version macros `PICO_CAPTIVE_CONNECT_VERSION_*` in `pico_captive_connect.h`.
- Host-side unit tests (`tests/host`; the command is in the README) for the HTTP request handling, form decoding, DNS replies and topic matching.

### Changed
- **Upgrade note — headers:** `pico_captive_connect.h` is the only header applications need. The library's own headers stay in `include/`, and four new ones were added there (`http_server.h`, `pcc_config.h`, `pcc_util.h`, `net_internal.h`). `include/lwipopts.h` was removed (see the next note).
- **Upgrade note — lwIP config:** the default `lwipopts.h` moved to `config/lwipopts.h`. It stays out of `include/` so that a project with its own `lwipopts.h` can set `PICO_CAPTIVE_CONNECT_DEFAULT_LWIPOPTS` to `OFF` before `add_subdirectory()` and avoid two files with the same name on the include path.
- The library is now a CMake `INTERFACE` library, like the Pico SDK's own libraries, so it is compiled with exactly the same lwIP settings as your application. When used via `add_subdirectory()`, it no longer re-imports or re-initialises the Pico SDK.
- `subscribe_mqtt()` can be called before the broker is connected and returns `true` once the subscription is registered.
- "Re-Provision Wi-Fi" now keeps the MQTT settings and hostname. Previously it erased everything. Saving Wi-Fi settings in setup mode also keeps existing MQTT settings.
- Default hostname is `pico-XXXXXX` (last 6 hex digits of the board ID) instead of `pico-device`.
- `creds_save()` lost its `mark_dirty` parameter, and `creds_load()` no longer writes to flash. These are internal functions. Settings saved by v0.1 are still read correctly.
- The example `main.cpp` uses an 8 s watchdog. The previous 30 s value is silently clamped by the hardware (to about 8.3 s on RP2040).

## [v0.1.0]

Initial version: setup access point with DHCP, DNS redirect and Wi-Fi setup page; station mode with an MQTT configuration page; settings stored in flash; MQTT connect, publish and subscribe.

[v0.2.0]: https://github.com/mohas95/pico_captive_connect/compare/v0.1.0...v0.2.0
[v0.1.0]: https://github.com/mohas95/pico_captive_connect/releases/tag/v0.1.0
