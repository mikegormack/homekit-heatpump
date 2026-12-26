#pragma once

#include <driver/i2c_master.h>

#include "Bme280Calc.h"
#include "ClimateSensor.h"

// BME280 (temperature and humidity) or BMP280 (temperature only) on the I2C bus; pressure is not measured. It measures
// once a second by itself, which keeps self-heating negligible, so read() is a single short transfer.
class Bme280Sensor : public ClimateSensor
{
public:
    explicit Bme280Sensor(i2c_master_bus_handle_t bus) : m_bus(bus) {}
    ~Bme280Sensor() override;

    bool        init() override; // looks at 0x76 then 0x77; false if there is no sensor
    bool        read(float &temp_c, float &rh_pct) override;
    const char *name() const override { return m_has_hum ? "BME280" : "BMP280"; }
    bool        hasHumidity() const override { return m_has_hum; }

private:
    i2c_master_bus_handle_t m_bus;
    i2c_master_dev_handle_t m_dev = nullptr;
    Bme280Calib             m_calib;
    bool                    m_has_hum = true; // false for a BMP280
    bool                    m_ok = true; // last read worked, so a fault is logged once

    bool open(uint8_t addr);
    bool configure();
    bool readRegs(uint8_t reg, uint8_t *buf, size_t len);
    bool writeReg(uint8_t reg, uint8_t val);
    bool fault(const char *why);
};
