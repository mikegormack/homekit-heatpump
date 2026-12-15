#pragma once

#include <stddef.h>
#include <stdint.h>

// Brand-independent heat pump state. Each IR protocol maps this to and from its own frame format.

enum class AcMode : uint8_t
{
    Auto = 0,
    Heat = 1,
    Cool = 2,
    Dry  = 3,
    Fan  = 4,
};

enum class AcBrand : uint8_t
{
    Toshiba = 0,
    Daikin  = 1,
};

static constexpr uint8_t AC_FAN_AUTO = 0; // fan speeds 1..AC_FAN_MAX, 0 = auto
static constexpr uint8_t AC_FAN_MAX  = 5;

struct AcState
{
    bool    power = false;
    AcMode  mode  = AcMode::Heat;
    uint8_t temp  = 21; // set point, whole degrees C
    uint8_t fan   = AC_FAN_AUTO;
    bool    swing = false;

    bool operator==(const AcState &o) const
    {
        return power == o.power && mode == o.mode && temp == o.temp && fan == o.fan && swing == o.swing;
    }
    bool operator!=(const AcState &o) const { return !(*this == o); }
};

// One IR mark (carrier on) followed by one space (carrier off), both in microseconds.
struct IrPulse
{
    uint16_t mark;
    uint16_t space;
};

const char *acModeName(AcMode mode);
const char *acBrandName(AcBrand brand);

// 16-bit packed form used by the event log: power(15) mode(14..12) temp(11..6) fan(5..3) swing(0)
uint16_t acStatePack(const AcState &s);
AcState  acStateUnpack(uint16_t v);
