#include "Bme280Sensor.h"

#include <math.h>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char *TAG = "Bme280";

static constexpr uint8_t ADDRS[]       = {0x76, 0x77}; // JP1 as made, JP1 bridged 2-3
static constexpr int     I2C_TIMEOUT   = 50;           // ms
static constexpr uint8_t REG_CALIB_TP  = 0x88;
static constexpr uint8_t REG_ID        = 0xD0;
static constexpr uint8_t REG_RESET     = 0xE0;
static constexpr uint8_t REG_CALIB_H   = 0xE1;
static constexpr uint8_t REG_CTRL_HUM  = 0xF2; // then status F3, ctrl_meas F4, config F5, (F6), data F7..FE
static constexpr uint8_t REG_CTRL_MEAS = 0xF4;
static constexpr uint8_t REG_CONFIG    = 0xF5;

static constexpr uint8_t ID_BME280     = 0x60;
static constexpr uint8_t ID_BMP280[]   = {0x58, 0x57, 0x56}; // the last two are early samples
static constexpr uint8_t RESET_CMD     = 0xB6;
static constexpr uint8_t CTRL_HUM_VAL  = 0x01; // humidity x1
static constexpr uint8_t CTRL_MEAS_VAL = 0x23; // temperature x1, pressure off, normal mode
static constexpr uint8_t CONFIG_VAL    = 0xA0; // 1 s between measurements, filter off

static constexpr int32_t ADC_T_NONE = 0x80000; // register values before the first measurement
static constexpr int32_t ADC_H_NONE = 0x8000;

Bme280Sensor::~Bme280Sensor()
{
    if (m_dev)
        i2c_master_bus_rm_device(m_dev);
}

bool Bme280Sensor::readRegs(uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(m_dev, &reg, 1, buf, len, I2C_TIMEOUT) == ESP_OK;
}

bool Bme280Sensor::writeReg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(m_dev, buf, sizeof(buf), I2C_TIMEOUT) == ESP_OK;
}

bool Bme280Sensor::init()
{
    if (!m_bus)
        return false;
    for (uint8_t addr : ADDRS)
    {
        if (i2c_master_probe(m_bus, addr, I2C_TIMEOUT) != ESP_OK)
            continue;
        if (open(addr))
        {
            ESP_LOGI(TAG, "%s found at 0x%02x%s", name(), addr, m_has_hum ? "" : " (no humidity)");
            return true;
        }
        if (m_dev)
            i2c_master_bus_rm_device(m_dev);
        m_dev = nullptr;
    }
    return false;
}

bool Bme280Sensor::open(uint8_t addr)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length     = I2C_ADDR_BIT_LEN_7;
    cfg.device_address      = addr;
    cfg.scl_speed_hz        = 100000; // the sensor is on a cable
    if (i2c_master_bus_add_device(m_bus, &cfg, &m_dev) != ESP_OK)
    {
        m_dev = nullptr;
        return false;
    }

    uint8_t id = 0;
    if (!readRegs(REG_ID, &id, 1))
        return false;
    bool bmp = false;
    for (uint8_t b : ID_BMP280)
        bmp |= id == b;
    if (id != ID_BME280 && !bmp)
    {
        ESP_LOGE(TAG, "Device at 0x%02x is not a BME280 or BMP280 (ID 0x%02x)", addr, id);
        return false;
    }
    m_has_hum = !bmp;

    if (!writeReg(REG_RESET, RESET_CMD))
        return false;
    vTaskDelay(pdMS_TO_TICKS(20)); // start-up copies the calibration data into its registers

    uint8_t tp[Bme280Calib::TP_LEN], h[Bme280Calib::H_LEN] = {};
    if (!readRegs(REG_CALIB_TP, tp, sizeof(tp)) || (m_has_hum && !readRegs(REG_CALIB_H, h, sizeof(h))))
    {
        ESP_LOGE(TAG, "Reading the calibration data failed");
        return false;
    }
    m_calib.parse(tp, h);

    if (!configure())
    {
        ESP_LOGE(TAG, "Configuration failed");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(30)); // first measurement
    return true;
}

// The order matters: config may be ignored once measuring, and ctrl_hum only applies after a ctrl_meas write
bool Bme280Sensor::configure()
{
    return writeReg(REG_CONFIG, CONFIG_VAL) && (!m_has_hum || writeReg(REG_CTRL_HUM, CTRL_HUM_VAL)) &&
           writeReg(REG_CTRL_MEAS, CTRL_MEAS_VAL);
}

bool Bme280Sensor::fault(const char *why)
{
    if (m_ok)
        ESP_LOGW(TAG, "No reading: %s", why);
    m_ok = false;
    return false;
}

bool Bme280Sensor::read(float &temp_c, float &rh_pct)
{
    if (!m_dev)
        return false;

    uint8_t r[13]; // 0xF2..0xFE: settings and data in one go (a BMP280 has nothing at F2, FD and FE)
    if (!readRegs(REG_CTRL_HUM, r, sizeof(r)))
        return fault("not responding (check the sensor cable)");

    // The sensor forgets its settings if it lost power (cable unplugged): set it up again for the next read
    if ((m_has_hum && r[0] != CTRL_HUM_VAL) || r[2] != CTRL_MEAS_VAL)
    {
        configure();
        return fault("sensor was reset, setting it up again");
    }

    int32_t adc_t = (int32_t)r[8] << 12 | (int32_t)r[9] << 4 | r[10] >> 4;
    int32_t adc_h = (int32_t)r[11] << 8 | r[12];
    if (adc_t == ADC_T_NONE || (m_has_hum && adc_h == ADC_H_NONE))
        return fault("no measurement yet");

    int32_t t_fine = m_calib.tFine(adc_t);
    temp_c         = Bme280Calib::tempC(t_fine);
    rh_pct         = m_has_hum ? m_calib.humidityPct(t_fine, adc_h) : NAN;
    if (!m_ok)
        ESP_LOGI(TAG, "Readings are back");
    m_ok = true;
    return true;
}
