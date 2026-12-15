#pragma once

#include <functional>
#include <memory>
#include <string>

#include <driver/i2c_master.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <AcState.h>
#include <SSD1306I2C.h>

#include "ResetButton.h"

// OLED pages, chosen automatically:
//   button held      -> what releasing will reset
//   message          -> short notices ("Sent", "From remote", ...)
//   WiFi not set up  -> BLE provisioning QR (ESP BLE Provisioning app)
//   not paired       -> HomeKit setup QR + code (short press shows status for a while)
//   otherwise        -> status: mode, set point, room temp / humidity, IP
class StatusDisplay
{
public:
    struct Status
    {
        AcState state;
        bool    has_temp = false;
        float   temp_c   = 0;
        bool    has_hum  = false;
        float   rh_pct   = 0;
        bool    wifi_connected = false;
        char    ip[16]   = "";
        bool    paired   = false;
        bool    pairing_timed_out = false;
        bool    mock_sensor = false;
    };
    using StatusFn = std::function<Status()>;

    static constexpr uint32_t DIM_AFTER_MS    = 60000;
    static constexpr uint32_t PEEK_STATUS_MS  = 30000; // short press while unpaired

    bool init(i2c_master_bus_handle_t bus, uint8_t addr);
    void start(StatusFn fn);

    void setProvQr(std::unique_ptr<uint8_t[]> qr); // nullptr clears
    void setHapSetup(const std::string &uri, const std::string &code);
    void showMessage(const char *line1, const char *line2 = "", uint32_t ms = 2000);
    void setHold(ResetButton::Hold h);
    void wake();       // full brightness, restart the dim timer
    void peekStatus(); // show the status page even while unpaired

private:
    std::unique_ptr<SSD1306I2C> m_disp;
    SemaphoreHandle_t           m_mutex = nullptr;
    StatusFn                    m_status_fn;

    std::unique_ptr<uint8_t[]> m_prov_qr;
    std::unique_ptr<uint8_t[]> m_hap_qr;
    std::string                m_hap_code;
    std::string                m_msg1, m_msg2;
    int64_t                    m_msg_until_us  = 0;
    int64_t                    m_peek_until_us = 0;
    int64_t                    m_wake_us       = 0;
    bool                       m_dimmed        = false;
    ResetButton::Hold          m_hold          = ResetButton::Hold::None;

    void        drawQr(const uint8_t *qr, int x, int y, int box);
    void        drawStatus(const Status &s);
    static void task(void *arg);
};
