#pragma once

#include <stdint.h>

// BME280 calibration data and the datasheet's integer compensation formulas (section 4.2.3), temperature and
// humidity only. Plain C++, host-tested in test/.
struct Bme280Calib
{
    static constexpr int TP_LEN = 26; // registers 0x88..0xA1
    static constexpr int H_LEN  = 7;  // registers 0xE1..0xE7

    uint16_t t1 = 0;
    int16_t  t2 = 0, t3 = 0;
    uint8_t  h1 = 0, h3 = 0;
    int16_t  h2 = 0, h4 = 0, h5 = 0;
    int8_t   h6 = 0;

    void parse(const uint8_t tp[TP_LEN], const uint8_t h[H_LEN])
    {
        t1 = (uint16_t)(tp[1] << 8 | tp[0]);
        t2 = (int16_t)(tp[3] << 8 | tp[2]);
        t3 = (int16_t)(tp[5] << 8 | tp[4]);
        h1 = tp[25];
        h2 = (int16_t)(h[1] << 8 | h[0]);
        h3 = h[2];
        // H4 and H5 are signed 12-bit values that share the nibbles of 0xE5
        h4 = (int16_t)((int8_t)h[3] * 16 + (h[4] & 0x0F));
        h5 = (int16_t)((int8_t)h[5] * 16 + (h[4] >> 4));
        h6 = (int8_t)h[6];
    }

    // Fine temperature, used by both results below
    int32_t tFine(int32_t adc_t) const
    {
        int32_t v1 = (((adc_t >> 3) - ((int32_t)t1 << 1)) * (int32_t)t2) >> 11;
        int32_t d  = (adc_t >> 4) - (int32_t)t1;
        int32_t v2 = (((d * d) >> 12) * (int32_t)t3) >> 14;
        return v1 + v2;
    }

    static float tempC(int32_t t_fine) { return ((t_fine * 5 + 128) >> 8) / 100.0f; }

    float humidityPct(int32_t t_fine, int32_t adc_h) const
    {
        int32_t v = t_fine - 76800;
        v = ((((adc_h << 14) - ((int32_t)h4 * (1 << 20)) - ((int32_t)h5 * v)) + 16384) >> 15) *
            (((((((v * (int32_t)h6) >> 10) * (((v * (int32_t)h3) >> 11) + 32768)) >> 10) + 2097152) * (int32_t)h2 +
              8192) >>
             14);
        v -= ((((v >> 15) * (v >> 15)) >> 7) * (int32_t)h1) >> 4;
        if (v < 0)
            v = 0;
        if (v > 419430400)
            v = 419430400;
        return (v >> 12) / 1024.0f;
    }
};
