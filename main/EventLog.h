#pragma once

#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// `ch` holds the source (HeatPump::Source): 0 system, 1 HomeKit, 2 web, 3 remote (IR), 4 unit (S21),
// 0xFF device events
enum class LogEvt : uint8_t {
    CMD_SEND       = 0x01,  // state sent to the unit (IR or S21); value = acStatePack()
    STATE_SYNC     = 0x02,  // state picked up from the remote or the unit; value = acStatePack()
    BRAND_CHANGE   = 0x03,  // value = AcBrand
    WIFI_RESET     = 0x04,
    FACTORY_RESET  = 0x05,
    PAIRING_RESET  = 0x06,
    LINK_LOST      = 0x07,  // S21: the unit stopped replying (or never did since boot)
    LINK_OK        = 0x08,  // S21: the unit is replying again
    LINK_CHANGE    = 0x09,  // connection setting changed; value = HeatPump::Link
    BOOT           = 0x0A,  // value = esp_reset_reason_t
    CRASH          = 0x0B,  // value = esp_reset_reason_t
    OTA_COMPLETE   = 0x0C,  // value = major*10000 + minor*100 + patch
};

class EventLog
{
public:
    static constexpr int MAX_ENTRIES = 256;

    struct Entry {
        uint32_t ts;    // unix timestamp
        uint8_t  type;  // LogEvt cast
        uint8_t  ch;    // source, see LogEvt
        uint16_t value;
    };
    static_assert(sizeof(Entry) == 8, "Entry must be 8 bytes");

    EventLog();
    ~EventLog();

    void load();  // call once after nvs_flash_init(); safe to call again
    void add(uint8_t ch, LogEvt type, uint16_t value = 0);
    void clear();

    int  toJson(char *buf, int len);       // serialize all entries as JSON array; returns bytes written

private:
    struct Store {
        uint16_t head;
        uint16_t count;
        Entry    entries[MAX_ENTRIES];
    };

    Store             m_store;
    SemaphoreHandle_t m_mutex;

    void save();
};
