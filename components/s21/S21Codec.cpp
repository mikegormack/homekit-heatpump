#include "S21Codec.h"

#include <string.h>

namespace s21
{
namespace
{
uint8_t rawSum(const uint8_t *body, size_t len)
{
    uint8_t s = 0;
    for (size_t i = 0; i < len; i++)
        s = (uint8_t)(s + body[i]);
    return s;
}

bool isDigit(uint8_t c)
{
    return c >= '0' && c <= '9';
}

// Set point character: '@' (0x40) is 18.0 C, each step is 0.5 C
constexpr uint8_t TEMP_BASE    = '@';
constexpr int     TEMP_BASE_C  = 18;
constexpr uint8_t FAN_AUTO_CH  = 'A';
constexpr uint8_t FAN_QUIET_CH = 'B';
} // namespace

uint8_t checksum(const uint8_t *body, size_t len)
{
    uint8_t s = rawSum(body, len);
    if (s == STX || s == ETX || s == ACK || s == NAK)
        s = (uint8_t)(s + 2);
    return s;
}

size_t buildFrame(const uint8_t *body, size_t len, uint8_t *out)
{
    if (len < 2 || len > MAX_BODY)
        return 0;
    out[0] = STX;
    memcpy(out + 1, body, len);
    out[len + 1] = checksum(body, len);
    out[len + 2] = ETX;
    return len + 3;
}

bool parseFrame(const uint8_t *frame, size_t n, const uint8_t **body, size_t *len)
{
    if (n < 5 || n > MAX_FRAME || frame[0] != STX || frame[n - 1] != ETX)
        return false;
    size_t  bl  = n - 3;
    uint8_t got = frame[n - 2];
    // Accept the plain sum too, in case a unit only substitutes ETX
    if (got != checksum(frame + 1, bl) && got != rawSum(frame + 1, bl))
        return false;
    *body = frame + 1;
    *len  = bl;
    return true;
}

void encodeD1(const AcState &s, uint8_t out[4])
{
    out[0] = s.power ? '1' : '0';
    switch (s.mode)
    {
        case AcMode::Auto: out[1] = '0'; break; // '0', '1' and '7' all select auto
        case AcMode::Dry:  out[1] = '2'; break;
        case AcMode::Cool: out[1] = '3'; break;
        case AcMode::Heat: out[1] = '4'; break;
        case AcMode::Fan:  out[1] = '6'; break;
    }
    bool has_temp = s.mode == AcMode::Auto || s.mode == AcMode::Heat || s.mode == AcMode::Cool;
    out[2]        = has_temp ? (uint8_t)(TEMP_BASE + 2 * ((int)s.temp - TEMP_BASE_C)) : TEMP_BASE;
    out[3]        = (s.fan == AC_FAN_AUTO || s.fan > AC_FAN_MAX) ? FAN_AUTO_CH : (uint8_t)('2' + s.fan);
}

bool decodeG1(const uint8_t p[4], AcState &s)
{
    AcMode mode;
    switch (p[1])
    {
        case '0':
        case '1':
        case '7': mode = AcMode::Auto; break; // '0' auto cooling, '7' auto heating
        case '2': mode = AcMode::Dry; break;
        case '3': mode = AcMode::Cool; break;
        case '4': mode = AcMode::Heat; break;
        case '6': mode = AcMode::Fan; break;
        default:  return false;
    }
    if (p[0] < '0' || p[0] > '9')
        return false;

    s.power = (p[0] - '0') & 1;
    s.mode  = mode;
    // Dry and fan carry a placeholder set point (or 0x80 / 0xC0 for the humidity modes); keep ours then
    if ((mode == AcMode::Auto || mode == AcMode::Heat || mode == AcMode::Cool) && p[2] >= '0' && p[2] < 0x80)
    {
        int half = 2 * TEMP_BASE_C + (p[2] - TEMP_BASE); // set point in 0.5 C steps
        if (half > 0)
            s.temp = (uint8_t)((half + 1) / 2); // whole degrees, x.5 rounds up
    }
    if (p[3] >= '3' && p[3] <= '7')
        s.fan = (uint8_t)(p[3] - '2');
    else if (p[3] == FAN_AUTO_CH || p[3] == FAN_QUIET_CH)
        s.fan = AC_FAN_AUTO; // no quiet in AcState yet
    return true;
}

void encodeD5(bool vswing, const uint8_t *last_g5, uint8_t out[4])
{
    bool hswing = last_g5 && last_g5[0] >= '0' && last_g5[0] <= '7' && ((last_g5[0] - '0') & 2);
    out[0]      = (vswing && hswing) ? '7' : vswing ? '1' : hswing ? '2' : '0';
    out[1]      = (vswing || hswing) ? '?' : '0';
    out[2]      = last_g5 ? last_g5[2] : '0'; // humidity setting, unchanged
    out[3]      = '0';
}

bool decodeG5(const uint8_t p[4], bool &vswing)
{
    if (p[0] < '0' || p[0] > '7')
        return false;
    vswing = (p[0] - '0') & 1;
    return true;
}

bool decodeReversed(const uint8_t *p, size_t n, int &value)
{
    int    sign   = 1;
    size_t digits = n;
    if (n && (p[n - 1] == '+' || p[n - 1] == '-'))
    {
        sign   = p[n - 1] == '-' ? -1 : 1;
        digits = n - 1;
    }
    if (!digits)
        return false;
    int v = 0;
    for (size_t i = digits; i-- > 0;)
    {
        if (!isDigit(p[i]))
            return false;
        v = v * 10 + (p[i] - '0');
    }
    value = sign * v;
    return true;
}

int versionFromG8(const uint8_t p[4])
{
    // Reversed string, null padded: "0" = 0, "01" = 1.0, "02" = 2.0
    if (!isDigit(p[0]))
        return -1;
    if (!isDigit(p[1]))
        return (p[0] - '0') * 100;
    return (p[1] - '0') * 100 + (p[0] - '0') * 10;
}

int versionFromGY00(const uint8_t p[4])
{
    // Minor in bytes 0-1 and major in bytes 2-3, each reversed: "0230" = 3.20
    for (int i = 0; i < 4; i++)
        if (!isDigit(p[i]))
            return -1;
    int minor = (p[1] - '0') * 10 + (p[0] - '0');
    int major = (p[3] - '0') * 10 + (p[2] - '0');
    return major * 100 + minor;
}
} // namespace s21
