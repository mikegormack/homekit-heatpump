#include "ResetButton.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char *TAG = "ResetButton";

static constexpr uint32_t POLL_MS     = 20;
static constexpr uint32_t DEBOUNCE_MS = 60;

void ResetButton::start(gpio_num_t pin)
{
    m_pin = pin;
    gpio_config_t cfg = {};
    cfg.pin_bit_mask  = 1ULL << pin;
    cfg.mode          = GPIO_MODE_INPUT;
    cfg.pull_up_en    = GPIO_PULLUP_ENABLE;
    cfg.pull_down_en  = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type     = GPIO_INTR_DISABLE;
    gpio_config(&cfg);
    xTaskCreate(task, "reset_btn", 3072, this, 3, nullptr);
    ESP_LOGI(TAG, "Button on GPIO%d", pin);
}

void ResetButton::task(void *arg)
{
    ResetButton *self = static_cast<ResetButton *>(arg);
    uint32_t     down = 0;
    Hold         hold = Hold::None;

    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        bool pressed = gpio_get_level(self->m_pin) == 0;

        if (pressed)
        {
            down += POLL_MS;
            if (down >= DEBOUNCE_MS)
            {
                self->m_pressed = true;
                self->m_held_ms = down;
            }
            Hold h = down >= FACTORY_RESET_MS ? Hold::FactoryReset
                     : down >= WIFI_RESET_MS  ? Hold::WifiReset
                                              : Hold::None;
            if (h != hold)
            {
                hold = h;
                if (self->on_hold_change)
                    self->on_hold_change(h);
            }
            continue;
        }

        if (down >= DEBOUNCE_MS)
        {
            ESP_LOGI(TAG, "Released after %lu ms", (unsigned long)down);
            if (hold == Hold::FactoryReset && self->on_factory_reset)
                self->on_factory_reset();
            else if (hold == Hold::WifiReset && self->on_wifi_reset)
                self->on_wifi_reset();
            else if (hold == Hold::None && self->on_short_press)
                self->on_short_press();
            if (hold != Hold::None && self->on_hold_change)
                self->on_hold_change(Hold::None);
        }
        down            = 0;
        hold            = Hold::None;
        self->m_pressed = false;
        self->m_held_ms = 0;
    }
}
