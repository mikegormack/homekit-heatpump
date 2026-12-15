#include "AcProtocol.h"
#include "DaikinProtocol.h"
#include "ToshibaProtocol.h"

#include <string.h>

const char *acModeName(AcMode mode)
{
    switch (mode)
    {
        case AcMode::Auto: return "Auto";
        case AcMode::Heat: return "Heat";
        case AcMode::Cool: return "Cool";
        case AcMode::Dry:  return "Dry";
        case AcMode::Fan:  return "Fan";
    }
    return "?";
}

const char *acBrandName(AcBrand brand)
{
    return brand == AcBrand::Daikin ? "Daikin" : "Toshiba";
}

uint16_t acStatePack(const AcState &s)
{
    return (uint16_t)((s.power ? 1u : 0u) << 15 | ((unsigned)s.mode & 0x7) << 12 | (s.temp & 0x3F) << 6 |
                      (s.fan & 0x7) << 3 | (s.swing ? 1u : 0u));
}

AcState acStateUnpack(uint16_t v)
{
    AcState s;
    s.power = (v >> 15) & 1;
    s.mode  = (AcMode)((v >> 12) & 0x7);
    s.temp  = (v >> 6) & 0x3F;
    s.fan   = (v >> 3) & 0x7;
    s.swing = v & 1;
    return s;
}

AcProtocol *AcProtocol::create(AcBrand brand)
{
    if (brand == AcBrand::Daikin)
        return new DaikinProtocol();
    return new ToshibaProtocol();
}

namespace ir
{

bool matchUs(uint32_t measured, uint32_t expected)
{
    uint32_t tol = expected * 30 / 100 + 150;
    uint32_t lo  = expected > tol ? expected - tol : 0;
    return measured >= lo && measured <= expected + tol;
}

void appendFrame(std::vector<IrPulse> &out, const Timing &t, const uint8_t *data, size_t len, bool msb_first,
                 uint16_t gap)
{
    out.push_back({t.hdr_mark, t.hdr_space});
    for (size_t i = 0; i < len; i++)
    {
        for (int b = 0; b < 8; b++)
        {
            int  bit = msb_first ? 7 - b : b;
            bool one = (data[i] >> bit) & 1;
            out.push_back({t.bit_mark, one ? t.one_space : t.zero_space});
        }
    }
    out.push_back({t.bit_mark, gap});
}

size_t decodeFrame(const IrPulse *p, size_t n, size_t start, const Timing &t, uint8_t *data, size_t max_len,
                   bool msb_first, size_t *nbytes)
{
    *nbytes = 0;
    size_t i = start;
    while (i < n && !(matchUs(p[i].mark, t.hdr_mark) && matchUs(p[i].space, t.hdr_space)))
        i++;
    if (i >= n)
        return 0;
    i++;

    const uint32_t split     = ((uint32_t)t.zero_space + t.one_space) / 2;
    const uint32_t gap_limit = (uint32_t)t.one_space * 5 / 2; // anything longer is the footer gap

    memset(data, 0, max_len);
    size_t bits = 0;
    while (i < n && bits < max_len * 8)
    {
        if (!matchUs(p[i].mark, t.bit_mark))
            break;
        if (p[i].space > gap_limit)
            break; // footer mark
        if (p[i].space > split)
        {
            size_t byte = bits / 8;
            int    b    = bits % 8;
            data[byte] |= (uint8_t)(1u << (msb_first ? 7 - b : b));
        }
        bits++;
        i++;
    }
    *nbytes = bits / 8;
    // Skip the footer pulse if present
    if (i < n && matchUs(p[i].mark, t.bit_mark) && p[i].space > gap_limit)
        i++;
    return i;
}

} // namespace ir
