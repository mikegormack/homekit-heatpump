#include "ToshibaProtocol.h"

namespace
{
const ir::Timing TIMING = {4400, 4300, 580, 1600, 490};
const uint16_t   GAP    = 7400;

enum : uint8_t
{
    T_AUTO = 0,
    T_COOL = 1,
    T_DRY  = 2,
    T_HEAT = 3,
    T_FAN  = 4,
    T_OFF  = 7,
};

uint8_t xorSum(const uint8_t *b, size_t len)
{
    uint8_t x = 0;
    for (size_t i = 0; i < len; i++)
        x ^= b[i];
    return x;
}

uint8_t toToshibaMode(AcMode m)
{
    switch (m)
    {
        case AcMode::Auto: return T_AUTO;
        case AcMode::Cool: return T_COOL;
        case AcMode::Dry:  return T_DRY;
        case AcMode::Heat: return T_HEAT;
        case AcMode::Fan:  return T_FAN;
    }
    return T_AUTO;
}
} // namespace

void ToshibaProtocol::buildState(const AcState &s, uint8_t b[STATE_LEN])
{
    uint8_t temp = s.temp < 17 ? 17 : (s.temp > 30 ? 30 : s.temp);
    uint8_t fan  = s.fan == AC_FAN_AUTO ? 0 : (uint8_t)((s.fan > AC_FAN_MAX ? AC_FAN_MAX : s.fan) + 1);
    uint8_t mode = s.power ? toToshibaMode(s.mode) : (uint8_t)T_OFF;

    b[0] = 0xF2;
    b[1] = 0x0D;
    b[2] = 0x03;
    b[3] = 0xFC;
    b[4] = 0x01;
    b[5] = (uint8_t)((temp - 17) << 4);
    b[6] = (uint8_t)(fan << 5 | mode);
    b[7] = 0x00;
    b[8] = xorSum(b, STATE_LEN - 1);
}

void ToshibaProtocol::buildSwing(bool on, uint8_t b[SWING_LEN])
{
    b[0] = 0xF2;
    b[1] = 0x0D;
    b[2] = 0x01;
    b[3] = 0xFE;
    b[4] = 0x21;
    b[5] = on ? 0x01 : 0x02;
    b[6] = xorSum(b, SWING_LEN - 1);
}

void ToshibaProtocol::encode(const AcState &now, const AcState &prev, std::vector<IrPulse> &out) const
{
    uint8_t st[STATE_LEN];
    buildState(now, st);
    // The remote sends every message twice
    ir::appendFrame(out, TIMING, st, STATE_LEN, true, GAP);
    ir::appendFrame(out, TIMING, st, STATE_LEN, true, GAP);

    if (now.swing != prev.swing)
    {
        uint8_t sw[SWING_LEN];
        buildSwing(now.swing, sw);
        ir::appendFrame(out, TIMING, sw, SWING_LEN, true, GAP);
        ir::appendFrame(out, TIMING, sw, SWING_LEN, true, GAP);
    }
}

bool ToshibaProtocol::parseState(const uint8_t *b, size_t len, AcState &state)
{
    if (len < 5 || b[0] != 0xF2 || b[1] != 0x0D || (uint8_t)~b[2] != b[3])
        return false;
    if (xorSum(b, len - 1) != b[len - 1])
        return false;

    if (len == SWING_LEN && b[2] == 0x01 && b[4] == 0x21)
    {
        if (b[5] == 0x01)
            state.swing = true;
        else if (b[5] == 0x02)
            state.swing = false;
        return true;
    }

    if (len != STATE_LEN || b[2] != 0x03)
        return false;

    uint8_t mode = b[6] & 0x07;
    uint8_t fan  = b[6] >> 5;
    if (mode == T_OFF)
    {
        state.power = false;
    }
    else
    {
        state.power = true;
        switch (mode)
        {
            case T_AUTO: state.mode = AcMode::Auto; break;
            case T_COOL: state.mode = AcMode::Cool; break;
            case T_DRY:  state.mode = AcMode::Dry; break;
            case T_HEAT: state.mode = AcMode::Heat; break;
            case T_FAN:  state.mode = AcMode::Fan; break;
            default:     return false;
        }
    }
    state.temp = (uint8_t)((b[5] >> 4) + 17);
    state.fan  = fan <= 1 ? AC_FAN_AUTO : (uint8_t)(fan - 1 > AC_FAN_MAX ? AC_FAN_MAX : fan - 1);
    return true;
}

bool ToshibaProtocol::decode(const IrPulse *p, size_t n, AcState &state) const
{
    // Repeats and the swing message are only ~7 ms apart, so one capture holds several frames.
    bool   ok    = false;
    size_t start = 0;
    while (start < n)
    {
        uint8_t buf[16];
        size_t  len  = 0;
        size_t  next = ir::decodeFrame(p, n, start, TIMING, buf, sizeof(buf), true, &len);
        if (!next)
            break;
        if (len > 0)
        {
            m_last_bytes.assign(buf, buf + len);
            ok |= parseState(buf, len, state);
        }
        start = next;
    }
    return ok;
}
