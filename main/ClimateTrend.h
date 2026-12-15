#pragma once
#include <stdint.h>
#include <functional>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_timer.h>

// Periodic room temperature / humidity log with the heat pump state at each sample, kept in NVS.
class ClimateTrend
{
public:
    static constexpr int MAX_ENTRIES        = 576;  // 12 days at 30-minute intervals
    static constexpr int DEFAULT_INTERVAL_S = 1800;
    static constexpr int SAVE_EVERY_N       = 4;    // persist to NVS every 2 hours

    struct Sample {
        bool    has_temp;
        float   temp_c;
        bool    has_hum;
        float   rh_pct;
        bool    power;
        uint8_t mode;     // AcMode
        uint8_t setpoint; // C
    };
    using SampleFn = std::function<Sample()>;

    struct __attribute__((packed)) Entry {
        uint32_t ts;
        int16_t  temp10;   // 0.1 C, TEMP_NONE = no reading
        uint8_t  rh;       // %, RH_NONE = no reading
        uint8_t  ctl;      // bit 7 power, bits 2-0 mode
        uint8_t  setpoint; // C
        uint8_t  _rsvd;
    };
    static_assert(sizeof(Entry) == 10, "Entry size mismatch");

    static constexpr int16_t TEMP_NONE = INT16_MIN;
    static constexpr uint8_t RH_NONE   = 0xFF;

    ClimateTrend();
    ~ClimateTrend();

    void load();
    void start(SampleFn fn, int interval_s = DEFAULT_INTERVAL_S);
    void stop();

    using EmitFn = std::function<bool(const char *data, int len)>; // return false to stop
    bool streamJson(const EmitFn &emit);
    void clear();

private:
    struct __attribute__((packed)) Store {
        uint16_t head;
        uint16_t count;
        Entry    entries[MAX_ENTRIES];
    };

    Store              m_store;
    SemaphoreHandle_t  m_mutex;
    esp_timer_handle_t m_timer      = nullptr;
    int                m_since_save = 0;
    SampleFn           m_fn;

    void   sample();
    void   save();
    static void timer_cb(void *arg);
};
