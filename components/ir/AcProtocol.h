#pragma once

#include <vector>
#include "AcState.h"

// Encodes heat pump state to IR pulses and decodes captured remote frames back to state.
class AcProtocol
{
public:
    virtual ~AcProtocol() = default;

    virtual AcBrand     brand() const   = 0;
    virtual const char *name() const    = 0;
    virtual uint8_t     minTemp() const = 0;
    virtual uint8_t     maxTemp() const = 0;
    virtual uint32_t    carrierHz() const { return 38000; }

    // Build the pulses for `now`. `prev` is the last state sent, for protocols that send some
    // settings (e.g. Toshiba swing) as separate messages only when they change.
    virtual void encode(const AcState &now, const AcState &prev, std::vector<IrPulse> &out) const = 0;

    // Decode one captured burst. On success, updates the fields carried by the frame in `state`.
    virtual bool decode(const IrPulse *p, size_t n, AcState &state) const = 0;

    // Bytes of the last frame seen by decode(), valid or not, for debugging on the web page.
    const std::vector<uint8_t> &lastBytes() const { return m_last_bytes; }

    static AcProtocol *create(AcBrand brand); // caller owns the result

protected:
    mutable std::vector<uint8_t> m_last_bytes;
};

// Shared pulse helpers
namespace ir
{
// Within 30% + 150 us. IR receiver modules lengthen marks and shorten spaces by ~100 us.
bool matchUs(uint32_t measured, uint32_t expected);

struct Timing
{
    uint16_t hdr_mark, hdr_space, bit_mark, one_space, zero_space;
};

// Append header + bytes + footer mark. `gap` is the space after the footer mark.
void appendFrame(std::vector<IrPulse> &out, const Timing &t, const uint8_t *data, size_t len, bool msb_first,
                 uint16_t gap);

// Find a header at or after `start` and decode bytes until the footer (a long space) or `max_len`
// bytes. Sets `*nbytes` to the whole bytes decoded. Returns the index of the pulse after the footer,
// or 0 if no header was found.
size_t decodeFrame(const IrPulse *p, size_t n, size_t start, const Timing &t, uint8_t *data, size_t max_len,
                   bool msb_first, size_t *nbytes);
} // namespace ir
