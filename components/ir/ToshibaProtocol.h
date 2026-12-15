#pragma once

#include "AcProtocol.h"

// Toshiba heat pump IR protocol (WH-TA / WC-L remotes), 72-bit state frame sent twice, MSB first.
//
// State frame (9 bytes):
//   [0] 0xF2  [1] 0x0D  [2] 0x03  [3] 0xFC   fixed header (byte 1/3 are inverses of 0/2)
//   [4] 0x01
//   [5] bits 7-4: temp - 17 (17..30 C)
//   [6] bits 2-0: mode (0 auto, 1 cool, 2 dry, 3 heat, 4 fan, 7 off)
//       bits 7-5: fan (0 auto, 2..6 = speed 1..5)
//   [7] 0x00
//   [8] XOR of bytes 0..7
//
// Swing frame (7 bytes), sent on its own when swing changes:
//   F2 0D 01 FE 21 [swing: 1 on, 2 off] [XOR]
class ToshibaProtocol : public AcProtocol
{
public:
    static constexpr size_t STATE_LEN = 9;
    static constexpr size_t SWING_LEN = 7;

    AcBrand     brand() const override { return AcBrand::Toshiba; }
    const char *name() const override { return "Toshiba"; }
    uint8_t     minTemp() const override { return 17; }
    uint8_t     maxTemp() const override { return 30; }

    void encode(const AcState &now, const AcState &prev, std::vector<IrPulse> &out) const override;
    bool decode(const IrPulse *p, size_t n, AcState &state) const override;

    static void buildState(const AcState &s, uint8_t out[STATE_LEN]);
    static void buildSwing(bool on, uint8_t out[SWING_LEN]);
    static bool parseState(const uint8_t *b, size_t len, AcState &state);
};
