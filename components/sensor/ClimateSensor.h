#pragma once

#include <functional>
#include <stdint.h>

// Room temperature / humidity source. Bme280Sensor is the real one; MockClimateSensor stands in when none is fitted.
class ClimateSensor
{
public:
    virtual ~ClimateSensor() = default;

    virtual bool        init() { return true; }
    virtual bool        read(float &temp_c, float &rh_pct) = 0; // rh_pct is NAN if there is no humidity reading
    virtual const char *name() const = 0;
    virtual bool        isMock() const { return false; }
    virtual bool        hasHumidity() const { return true; } // false if it can never read humidity (after init())
};

// Simulated readings: a daily temperature swing that drifts toward the set point while the
// heat pump is running, and humidity that falls as the room warms.
class MockClimateSensor : public ClimateSensor
{
public:
    struct Hvac
    {
        bool  running;  // heat pump on and heating/cooling
        float setpoint; // C
    };
    using HvacFn = std::function<Hvac()>;

    explicit MockClimateSensor(HvacFn hvac = nullptr) : m_hvac(hvac) {}

    bool        read(float &temp_c, float &rh_pct) override;
    const char *name() const override { return "mock"; }
    bool        isMock() const override { return true; }

private:
    HvacFn  m_hvac;
    float   m_room    = 19.0f;
    int64_t m_last_us = 0;
};
