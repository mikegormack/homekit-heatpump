#include "StatusDisplay.h"

#include <stdio.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/task.h>
#include <qrcodegen.h>

static const char *TAG = "StatusDisplay";

static constexpr uint32_t REFRESH_MS = 500;

bool StatusDisplay::init(i2c_master_bus_handle_t bus, uint8_t addr)
{
    m_mutex = xSemaphoreCreateMutex();
    // The OLED is optional (the board has no connector for one): only drive it if it answers
    if (i2c_master_probe(bus, addr, 50) != ESP_OK)
    {
        ESP_LOGI(TAG, "No OLED at 0x%02X, running without a display", addr);
        return false;
    }
    m_disp = std::make_unique<SSD1306I2C>(addr, bus, GEOMETRY_128_64);
    if (!m_disp->init())
    {
        ESP_LOGE(TAG, "OLED init failed");
        m_disp.reset();
        return false;
    }
    m_disp->setContrast(255);
    m_disp->flipScreenVertically();
    m_disp->clear();
    m_disp->setFont(ArialMT_Plain_16);
    m_disp->setTextAlignment(TEXT_ALIGN_CENTER);
    m_disp->drawString(64, 14, "IR Heat Pump");
    m_disp->setFont(ArialMT_Plain_10);
    m_disp->drawString(64, 38, "starting...");
    m_disp->display();
    m_wake_us = esp_timer_get_time();
    return true;
}

void StatusDisplay::start(StatusFn fn)
{
    m_status_fn = fn;
    if (m_disp)
        xTaskCreate(task, "display", 4096, this, 2, nullptr);
}

void StatusDisplay::setProvQr(std::unique_ptr<uint8_t[]> qr)
{
    if (!m_disp)
        return;
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    m_prov_qr = std::move(qr);
    xSemaphoreGive(m_mutex);
    wake();
}

void StatusDisplay::setHapSetup(const std::string &uri, const std::string &code)
{
    if (!m_disp)
        return;
    auto tmp = std::make_unique<uint8_t[]>(qrcodegen_BUFFER_LEN_MAX);
    auto out = std::make_unique<uint8_t[]>(qrcodegen_BUFFER_LEN_MAX);
    bool ok  = !uri.empty() && qrcodegen_encodeText(uri.c_str(), tmp.get(), out.get(), qrcodegen_Ecc_MEDIUM,
                                                    qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                                                    qrcodegen_Mask_AUTO, true);
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    m_hap_qr   = ok ? std::move(out) : nullptr;
    m_hap_code = code;
    xSemaphoreGive(m_mutex);
}

void StatusDisplay::showMessage(const char *line1, const char *line2, uint32_t ms)
{
    if (!m_disp)
        return;
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    m_msg1         = line1 ? line1 : "";
    m_msg2         = line2 ? line2 : "";
    m_msg_until_us = esp_timer_get_time() + (int64_t)ms * 1000;
    xSemaphoreGive(m_mutex);
    wake();
}

void StatusDisplay::setHold(ResetButton::Hold h)
{
    m_hold = h;
    wake();
}

void StatusDisplay::wake()
{
    m_wake_us = esp_timer_get_time();
}

void StatusDisplay::peekStatus()
{
    m_peek_until_us = esp_timer_get_time() + (int64_t)PEEK_STATUS_MS * 1000;
    wake();
}

void StatusDisplay::drawQr(const uint8_t *qr, int x, int y, int box)
{
    // Stretch to fill the box (nearest neighbour), as the original screens did
    int size = qrcodegen_getSize(qr);
    for (int py = 0; py < box; py++)
        for (int px = 0; px < box; px++)
            if (qrcodegen_getModule(qr, px * size / box, py * size / box))
                m_disp->setPixel(x + px, y + py);
}

void StatusDisplay::drawStatus(const Status &s)
{
    char buf[32];
    m_disp->setColor(WHITE);

    // Top line: mode and fan, WiFi on the right
    m_disp->setFont(ArialMT_Plain_10);
    m_disp->setTextAlignment(TEXT_ALIGN_LEFT);
    if (s.state.power)
    {
        if (s.state.fan == AC_FAN_AUTO)
            snprintf(buf, sizeof(buf), "%s  fan auto%s", acModeName(s.state.mode), s.state.swing ? "  swing" : "");
        else
            snprintf(buf, sizeof(buf), "%s  fan %d%s", acModeName(s.state.mode), s.state.fan,
                     s.state.swing ? "  swing" : "");
        m_disp->drawString(0, 0, buf);
    }
    else
    {
        m_disp->drawString(0, 0, "Standby");
    }
    m_disp->setTextAlignment(TEXT_ALIGN_RIGHT);
    m_disp->drawString(128, 0, s.wifi_connected ? "" : "no WiFi");

    // Set point (large) on the left
    m_disp->setTextAlignment(TEXT_ALIGN_LEFT);
    m_disp->setFont(ArialMT_Plain_24);
    if (s.state.power)
        snprintf(buf, sizeof(buf), "%d\xC2\xB0", s.state.temp);
    else
        snprintf(buf, sizeof(buf), "OFF");
    m_disp->drawString(0, 16, buf);
    m_disp->setFont(ArialMT_Plain_10);
    m_disp->drawString(0, 41, s.state.power ? "set" : "");

    // Room conditions on the right
    m_disp->setTextAlignment(TEXT_ALIGN_RIGHT);
    m_disp->setFont(ArialMT_Plain_16);
    if (s.has_temp)
        snprintf(buf, sizeof(buf), "%.1f\xC2\xB0", s.temp_c);
    else
        snprintf(buf, sizeof(buf), "--\xC2\xB0");
    m_disp->drawString(128, 14, buf);
    m_disp->setFont(ArialMT_Plain_10);
    if (s.has_hum)
        snprintf(buf, sizeof(buf), "%s%.0f%% RH", s.mock_sensor ? "sim " : "", s.rh_pct);
    else
        snprintf(buf, sizeof(buf), "-- %% RH");
    m_disp->drawString(128, 33, buf);

    // Bottom line: IP or pairing state
    m_disp->drawHorizontalLine(0, 51, 128);
    m_disp->setTextAlignment(TEXT_ALIGN_CENTER);
    if (!s.wifi_connected)
        m_disp->drawString(64, 53, "WiFi connecting...");
    else if (!s.paired)
        m_disp->drawString(64, 53, s.pairing_timed_out ? "Pairing closed: press btn" : "HomeKit not paired");
    else
        m_disp->drawString(64, 53, s.ip);
}

void StatusDisplay::task(void *arg)
{
    StatusDisplay *self = static_cast<StatusDisplay *>(arg);
    SSD1306I2C    &d    = *self->m_disp;

    while (true)
    {
        vTaskDelay(pdMS_TO_TICKS(REFRESH_MS));
        Status  s   = self->m_status_fn ? self->m_status_fn() : Status{};
        int64_t now = esp_timer_get_time();

        bool dim = now - self->m_wake_us > (int64_t)DIM_AFTER_MS * 1000;
        if (dim != self->m_dimmed)
        {
            self->m_dimmed = dim;
            d.setContrast(dim ? 1 : 255);
        }

        xSemaphoreTake(self->m_mutex, portMAX_DELAY);
        d.clear();
        d.setColor(WHITE);

        if (self->m_hold != ResetButton::Hold::None)
        {
            d.setFont(ArialMT_Plain_16);
            d.setTextAlignment(TEXT_ALIGN_CENTER);
            bool factory = self->m_hold == ResetButton::Hold::FactoryReset;
            d.drawString(64, 6, factory ? "Factory reset" : "WiFi reset");
            d.setFont(ArialMT_Plain_10);
            d.drawString(64, 30, "Release to confirm");
            d.drawString(64, 44, factory ? "" : "Keep holding: factory reset");
        }
        else if (now < self->m_msg_until_us)
        {
            d.setTextAlignment(TEXT_ALIGN_CENTER);
            d.setFont(ArialMT_Plain_16);
            d.drawString(64, 14, self->m_msg1);
            d.setFont(ArialMT_Plain_10);
            d.drawString(64, 38, self->m_msg2);
        }
        else if (self->m_prov_qr && !s.wifi_connected)
        {
            // Title in the yellow band (rows 0-15), QR in the blue band (rows 16-63)
            self->drawQr(self->m_prov_qr.get(), 0, 16, 48);
            d.setFont(ArialMT_Plain_10);
            d.setTextAlignment(TEXT_ALIGN_CENTER);
            d.drawString(64, 1, "WiFi setup");
            d.setTextAlignment(TEXT_ALIGN_LEFT);
            d.drawString(54, 20, "Scan with");
            d.drawString(54, 34, "ESP BLE");
            d.drawString(54, 48, "Prov app");
        }
        else if (s.wifi_connected && !s.paired && self->m_hap_qr && now >= self->m_peek_until_us)
        {
            self->drawQr(self->m_hap_qr.get(), 0, 0, 64);
            d.setFont(ArialMT_Plain_10);
            d.setTextAlignment(TEXT_ALIGN_LEFT);
            d.drawString(68, 2, "HomeKit");
            if (s.pairing_timed_out)
            {
                d.drawString(68, 18, "Pairing off.");
                d.drawString(68, 30, "Press button");
                d.drawString(68, 42, "to reopen");
            }
            else
            {
                d.drawString(68, 18, "Scan in");
                d.drawString(68, 30, "Home app");
                d.drawString(68, 46, self->m_hap_code);
            }
        }
        else
        {
            self->drawStatus(s);
        }
        xSemaphoreGive(self->m_mutex);
        d.display();
    }
}
