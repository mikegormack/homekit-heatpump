#pragma once

#include <atomic>
#include <functional>
#include <stdint.h>

#include <driver/gpio.h>

#include "ResetButton.h"

// Green status LED (D6). With no OLED fitted it is the only local sign of what the controller is doing.
//
//   Provisioning   slow blink (0.5 s on / 0.5 s off)   WiFi not set up, BLE provisioning running
//   NoWifi         one blip every 2 s                   WiFi set up but not connected
//   Unpaired       fast blink (0.15 s)                  on WiFi, HomeKit pairing window open
//   PairingClosed  two blips every 2 s                  unpaired and the pairing window timed out (short press)
//   UnitOffline    three blips every 2 s                S21 connection and the unit isn't replying
//   Normal         off, short flash on each change      everything running
//
// While the button is held: solid on once releasing would reset WiFi (5 s), flicker once it would factory reset
// (10 s). HomeKit identify blinks fast for 3 s.
class StatusLed
{
public:
    enum class State : uint8_t
    {
        Normal,
        Provisioning,
        NoWifi,
        Unpaired,
        PairingClosed,
        UnitOffline,
    };
    using StateFn = std::function<State()>;

    bool init(gpio_num_t pin);
    void start(StateFn fn);

    void setHold(ResetButton::Hold h) { m_hold = h; }
    void flash();    // brief blip, shown only in Normal
    void identify(); // HomeKit identify: 3 s of fast blinking

private:
    gpio_num_t                     m_pin = GPIO_NUM_NC;
    StateFn                        m_state_fn;
    std::atomic<ResetButton::Hold> m_hold{ResetButton::Hold::None};
    std::atomic<int64_t>           m_flash_until_us{0};
    std::atomic<int64_t>           m_identify_until_us{0};

    static void task(void *arg);
};
