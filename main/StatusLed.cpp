#include "StatusLed.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char *TAG = "StatusLed";

static constexpr uint32_t TICK_MS        = 20;
static constexpr uint32_t STATE_EVERY    = 250 / TICK_MS; // re-read the state every 250 ms
static constexpr int64_t  FLASH_US       = 60 * 1000;
static constexpr int64_t  IDENTIFY_US    = 3000 * 1000;

namespace
{
// A pattern is alternating on / off times in ms, starting with on, repeated. Zero-terminated.
constexpr uint16_t P_OFF[]       = {0};
constexpr uint16_t P_ON[]        = {1000, 0};
constexpr uint16_t P_PROV[]      = {500, 500, 0};
constexpr uint16_t P_NOWIFI[]    = {100, 1900, 0};
constexpr uint16_t P_UNPAIRED[]  = {150, 150, 0};
constexpr uint16_t P_CLOSED[]    = {100, 150, 100, 1650, 0};
constexpr uint16_t P_OFFLINE[]   = {100, 150, 100, 150, 100, 1400, 0};
constexpr uint16_t P_FLICKER[]   = {50, 50, 0};
constexpr uint16_t P_IDENTIFY[]  = {100, 100, 0};

const uint16_t *patternFor(StatusLed::State s)
{
    switch (s)
    {
        case StatusLed::State::Provisioning:  return P_PROV;
        case StatusLed::State::NoWifi:        return P_NOWIFI;
        case StatusLed::State::Unpaired:      return P_UNPAIRED;
        case StatusLed::State::PairingClosed: return P_CLOSED;
        case StatusLed::State::UnitOffline:   return P_OFFLINE;
        case StatusLed::State::Normal:
        default:                              return P_OFF;
    }
}

// LED level at time t (ms) into the pattern
bool levelAt(const uint16_t *p, uint32_t t)
{
    if (!p[0])
        return false;
    if (!p[1])
        return true; // on only
    uint32_t total = 0;
    for (const uint16_t *q = p; *q; q++)
        total += *q;
    t %= total;
    bool on = true;
    for (const uint16_t *q = p; *q; q++, on = !on)
    {
        if (t < *q)
            return on;
        t -= *q;
    }
    return false;
}
} // namespace

bool StatusLed::init(gpio_num_t pin)
{
    m_pin             = pin;
    gpio_config_t cfg = {};
    cfg.pin_bit_mask  = 1ULL << pin;
    cfg.mode          = GPIO_MODE_OUTPUT;
    cfg.pull_up_en    = GPIO_PULLUP_DISABLE;
    cfg.pull_down_en  = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type     = GPIO_INTR_DISABLE;
    if (gpio_config(&cfg) != ESP_OK)
    {
        ESP_LOGE(TAG, "GPIO%d config failed", pin);
        m_pin = GPIO_NUM_NC;
        return false;
    }
    gpio_set_level(pin, 1); // on while booting
    return true;
}

void StatusLed::start(StateFn fn)
{
    m_state_fn = fn;
    if (m_pin != GPIO_NUM_NC)
        xTaskCreate(task, "status_led", 2560, this, 2, nullptr);
}

void StatusLed::flash()
{
    m_flash_until_us = esp_timer_get_time() + FLASH_US;
}

void StatusLed::identify()
{
    m_identify_until_us = esp_timer_get_time() + IDENTIFY_US;
}

void StatusLed::task(void *arg)
{
    StatusLed      *self      = static_cast<StatusLed *>(arg);
    State           state     = State::Normal;
    const uint16_t *pattern   = nullptr;
    int64_t         start_us  = 0;
    uint32_t        tick      = 0;
    bool            level     = true;

    while (true)
    {
        int64_t now = esp_timer_get_time();
        if (tick++ % STATE_EVERY == 0 && self->m_state_fn)
            state = self->m_state_fn();

        // Highest priority first: button hold, identify, then the controller state
        const uint16_t   *want = patternFor(state);
        ResetButton::Hold hold = self->m_hold;
        if (hold == ResetButton::Hold::FactoryReset)
            want = P_FLICKER;
        else if (hold == ResetButton::Hold::WifiReset)
            want = P_ON;
        else if (now < self->m_identify_until_us)
            want = P_IDENTIFY;

        if (want != pattern)
        {
            pattern  = want; // restart the new pattern from its first "on"
            start_us = now;
        }
        bool on = levelAt(pattern, (uint32_t)((now - start_us) / 1000));
        if (pattern == P_OFF && now < self->m_flash_until_us)
            on = true;
        if (on != level)
        {
            gpio_set_level(self->m_pin, on);
            level = on;
        }
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
    }
}
