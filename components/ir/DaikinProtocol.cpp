#include "DaikinProtocol.h"

namespace
{
const ir::Timing TIMING      = {3650, 1623, 428, 1280, 428};
const uint16_t   GAP         = 29000;
const int        LEADER_BITS = 5;

enum : uint8_t
{
    D_AUTO = 0,
    D_DRY  = 2,
    D_COOL = 3,
    D_HEAT = 4,
    D_FAN  = 6,
};

const uint8_t FAN_AUTO  = 0xA;
const uint8_t FAN_QUIET = 0xB;

uint8_t sum8(const uint8_t *b, size_t len)
{
    unsigned s = 0;
    for (size_t i = 0; i < len; i++)
        s += b[i];
    return (uint8_t)s;
}

uint8_t toDaikinMode(AcMode m)
{
    switch (m)
    {
        case AcMode::Auto: return D_AUTO;
        case AcMode::Dry:  return D_DRY;
        case AcMode::Cool: return D_COOL;
        case AcMode::Heat: return D_HEAT;
        case AcMode::Fan:  return D_FAN;
    }
    return D_AUTO;
}
} // namespace

void DaikinProtocol::buildState(const AcState &s, uint8_t b[STATE_LEN])
{
    uint8_t temp = s.temp < 10 ? 10 : (s.temp > 32 ? 32 : s.temp);
    uint8_t fan  = s.fan == AC_FAN_AUTO ? FAN_AUTO : (uint8_t)((s.fan > AC_FAN_MAX ? AC_FAN_MAX : s.fan) + 2);

    for (size_t i = 0; i < STATE_LEN; i++)
        b[i] = 0;
    b[0]  = 0x11;
    b[1]  = 0xDA;
    b[2]  = 0x27;
    b[5]  = (uint8_t)(toDaikinMode(s.mode) << 4 | 0x08 | (s.power ? 0x01 : 0x00));
    b[6]  = (uint8_t)(temp << 1);
    b[8]  = (uint8_t)(fan << 4 | (s.swing ? 0x0F : 0x00));
    b[11] = 0x06; // on timer 0x600 (unused), low nibble of off timer
    b[12] = 0x60; // off timer 0x600 (unused)
    b[15] = 0xC0;
    b[18] = sum8(b, STATE_LEN - 1);
}

void DaikinProtocol::encode(const AcState &now, const AcState &prev, std::vector<IrPulse> &out) const
{
    (void)prev;

    // Leader: 5 zero bits, footer mark, then a gap
    for (int i = 0; i < LEADER_BITS; i++)
        out.push_back({TIMING.bit_mark, TIMING.zero_space});
    out.push_back({TIMING.bit_mark, (uint16_t)(TIMING.zero_space + GAP)});

    uint8_t sec1[SEC1_LEN] = {0x11, 0xDA, 0x27, 0x00, 0xC5, 0x00, 0x00, 0x00};
    sec1[SEC1_LEN - 1]     = sum8(sec1, SEC1_LEN - 1);
    uint8_t sec2[SEC2_LEN] = {0x11, 0xDA, 0x27, 0x00, 0x42, 0x00, 0x00, 0x00};
    sec2[SEC2_LEN - 1]     = sum8(sec2, SEC2_LEN - 1);
    uint8_t st[STATE_LEN];
    buildState(now, st);

    ir::appendFrame(out, TIMING, sec1, SEC1_LEN, false, GAP);
    ir::appendFrame(out, TIMING, sec2, SEC2_LEN, false, GAP);
    ir::appendFrame(out, TIMING, st, STATE_LEN, false, GAP);
}

bool DaikinProtocol::parseState(const uint8_t *b, size_t len, AcState &state)
{
    if (len != STATE_LEN || b[0] != 0x11 || b[1] != 0xDA || b[2] != 0x27 || b[4] != 0x00)
        return false;
    if (sum8(b, STATE_LEN - 1) != b[STATE_LEN - 1])
        return false;

    switch ((b[5] >> 4) & 0x07)
    {
        case D_AUTO: state.mode = AcMode::Auto; break;
        case D_DRY:  state.mode = AcMode::Dry; break;
        case D_COOL: state.mode = AcMode::Cool; break;
        case D_HEAT: state.mode = AcMode::Heat; break;
        case D_FAN:  state.mode = AcMode::Fan; break;
        default:     return false;
    }
    state.power = b[5] & 0x01;

    uint8_t temp = (b[6] >> 1) & 0x3F;
    // Fan and dry modes carry placeholder temps; keep the previous set point then
    if (temp >= 10 && temp <= 32)
        state.temp = temp;

    uint8_t fan = b[8] >> 4;
    if (fan == FAN_AUTO || fan == FAN_QUIET)
        state.fan = AC_FAN_AUTO;
    else if (fan >= 3 && fan <= 7)
        state.fan = (uint8_t)(fan - 2);
    state.swing = (b[8] & 0x0F) == 0x0F;
    return true;
}

bool DaikinProtocol::decode(const IrPulse *p, size_t n, AcState &state) const
{
    // A capture can hold one or more sections; only section 3 carries the state.
    size_t start = 0;
    while (start < n)
    {
        uint8_t buf[24];
        size_t  len  = 0;
        size_t  next = ir::decodeFrame(p, n, start, TIMING, buf, sizeof(buf), false, &len);
        if (!next)
            return false;
        if (len == STATE_LEN)
        {
            m_last_bytes.assign(buf, buf + len);
            return parseState(buf, len, state);
        }
        if (len > 0)
            m_last_bytes.assign(buf, buf + len);
        start = next;
    }
    return false;
}
