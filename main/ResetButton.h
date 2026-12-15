#pragma once

#include <functional>
#include <stdint.h>

#include <driver/gpio.h>

// Single setup button (active low). Short press, or hold for WiFi / factory reset.
// The action for a hold is chosen on release, so the display can show what will happen.
class ResetButton
{
public:
    static constexpr uint32_t WIFI_RESET_MS    = 5000;
    static constexpr uint32_t FACTORY_RESET_MS = 10000;

    enum class Hold : uint8_t
    {
        None,
        WifiReset,
        FactoryReset,
    };

    std::function<void()>     on_short_press;
    std::function<void()>     on_wifi_reset;
    std::function<void()>     on_factory_reset;
    std::function<void(Hold)> on_hold_change; // while held: what releasing now would do

    void start(gpio_num_t pin);

    bool     isPressed() const { return m_pressed; }
    uint32_t heldMs() const { return m_held_ms; }

private:
    gpio_num_t        m_pin     = GPIO_NUM_NC;
    volatile bool     m_pressed = false;
    volatile uint32_t m_held_ms = 0;

    static void task(void *arg);
};
