#include "creds_store.h"
#include "pico/stdlib.h"
#include "pico/flash.h"
#include "hardware/flash.h"
#include <string.h>
#include <stdint.h>
#include <stdio.h>

#ifndef CREDS_FLASH_OFFSET
// Last 64 KB block of flash (same location as v0.1, so saved settings survive the upgrade).
#define CREDS_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - 64 * 1024)
#endif

#define CREDS_MAGIC 0x43525749u

struct Blob {
    uint32_t magic;
    uint32_t crc;
    DeviceCreds creds;
};

// flash_range_program() requires a whole number of 256-byte pages.
static constexpr size_t PROGRAM_SIZE =
    ((sizeof(Blob) + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE) * FLASH_PAGE_SIZE;
static_assert(PROGRAM_SIZE <= FLASH_SECTOR_SIZE, "settings must fit in one flash sector");
static_assert(CREDS_FLASH_OFFSET % FLASH_SECTOR_SIZE == 0, "settings offset must be sector aligned");

static uint32_t crc32(const void *data, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    const uint8_t *p = (const uint8_t *)data;
    while (len--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
    return ~c;
}

bool creds_load(DeviceCreds &out) {
    Blob b;
    memcpy(&b, (const void *)(XIP_BASE + CREDS_FLASH_OFFSET), sizeof(b));
    if (b.magic != CREDS_MAGIC) return false;
    if (crc32(&b.creds, sizeof(DeviceCreds)) != b.crc) return false;
    out = b.creds;
    // Guarantee termination even if flash holds something odd.
    out.ssid[sizeof(out.ssid) - 1] = 0;
    out.wifi_pass[sizeof(out.wifi_pass) - 1] = 0;
    out.mqtt_host[sizeof(out.mqtt_host) - 1] = 0;
    out.mqtt_user[sizeof(out.mqtt_user) - 1] = 0;
    out.mqtt_pass[sizeof(out.mqtt_pass) - 1] = 0;
    out.mqtt_topic[sizeof(out.mqtt_topic) - 1] = 0;
    out.hostname[sizeof(out.hostname) - 1] = 0;
    return out.valid;
}

struct FlashOp {
    const uint8_t *data;   // nullptr = erase only
};

static void flash_op(void *param) {
    const FlashOp *op = (const FlashOp *)param;
    flash_range_erase(CREDS_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    if (op->data) flash_range_program(CREDS_FLASH_OFFSET, op->data, PROGRAM_SIZE);
}

// flash_safe_execute() disables interrupts and, if core 1 is running and was
// set up with flash_safe_execute_core_init(), parks it while flash is busy.
static bool run_flash_op(const FlashOp &op) {
    int rc = flash_safe_execute(flash_op, (void *)&op, 1000);
    if (rc != PICO_OK) {
        printf("[CREDS] flash write failed (rc=%d). If core 1 is in use, call "
               "flash_safe_execute_core_init() on it.\n", rc);
        return false;
    }
    return true;
}

bool creds_save(const DeviceCreds &in) {
    static uint8_t page_buf[PROGRAM_SIZE] __attribute__((aligned(4)));
    memset(page_buf, 0xFF, sizeof(page_buf));

    Blob b;
    memset(&b, 0, sizeof(b));   // zero padding bytes so the CRC is deterministic
    b.magic = CREDS_MAGIC;
    b.creds = in;
    b.creds.valid = true;
    b.creds.dirty = false;
    b.crc = crc32(&b.creds, sizeof(DeviceCreds));
    memcpy(page_buf, &b, sizeof(b));

    FlashOp op{page_buf};
    return run_flash_op(op);
}

bool creds_clear() {
    FlashOp op{nullptr};
    return run_flash_op(op);
}
