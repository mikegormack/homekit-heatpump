#pragma once

#include "AcProtocol.h"

// Daikin ARC remote protocol (ARC433 / ARC470 / ARC480 family), 280 bits, LSB first.
//
// Sent as a 5-bit leader, then three sections separated by ~29 ms gaps:
//   section 1 (8 bytes)  11 DA 27 00 C5 00 00 [sum]
//   section 2 (8 bytes)  11 DA 27 00 42 [clock] [clock] [sum]
//   section 3 (19 bytes) the state:
//     [0..4]  11 DA 27 00 00
//     [5]     bit 0 power, bit 3 always 1, bits 6-4 mode (0 auto, 2 dry, 3 cool, 4 heat, 6 fan)
//     [6]     temp << 1 (10..32 C)
//     [8]     bits 3-0 vertical swing (0xF on), bits 7-4 fan (0xA auto, 0xB quiet, 3..7 = speed 1..5)
//     [11..12] on/off timers, 0x600 each = unused
//     [15]    0xC0
//     [18]    sum of bytes 0..17
// Each section's last byte is the low 8 bits of the sum of the bytes before it.
class DaikinProtocol : public AcProtocol
{
public:
    static constexpr size_t SEC1_LEN  = 8;
    static constexpr size_t SEC2_LEN  = 8;
    static constexpr size_t STATE_LEN = 19;

    AcBrand     brand() const override { return AcBrand::Daikin; }
    const char *name() const override { return "Daikin"; }
    uint8_t     minTemp() const override { return 10; }
    uint8_t     maxTemp() const override { return 32; }

    void encode(const AcState &now, const AcState &prev, std::vector<IrPulse> &out) const override;
    bool decode(const IrPulse *p, size_t n, AcState &state) const override;

    static void buildState(const AcState &s, uint8_t out[STATE_LEN]);
    static bool parseState(const uint8_t *b, size_t len, AcState &state);
};
