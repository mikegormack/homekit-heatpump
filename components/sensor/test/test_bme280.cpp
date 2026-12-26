// Host test for the BME280 maths:
//   g++ -std=c++17 -I.. test_bme280.cpp -o test && ./test
#include <math.h>
#include <stdio.h>

#include "Bme280Calc.h"

static int s_fail = 0;

static void check(const char *what, double got, double want, double tol)
{
    bool ok = fabs(got - want) <= tol;
    if (!ok)
        s_fail++;
    printf("%s %-34s got %.3f want %.3f\n", ok ? "ok  " : "FAIL", what, got, want);
}

// The datasheet's floating point humidity formula (section 8.1), as an independent reference
static double humFloat(const Bme280Calib &c, double t_fine, double adc_h)
{
    double v = t_fine - 76800.0;
    v = (adc_h - (c.h4 * 64.0 + c.h5 / 16384.0 * v)) *
        (c.h2 / 65536.0 * (1.0 + c.h6 / 67108864.0 * v * (1.0 + c.h3 / 67108864.0 * v)));
    v = v * (1.0 - c.h1 * v / 524288.0);
    return v > 100 ? 100 : v < 0 ? 0 : v;
}

int main()
{
    // Temperature example from Bosch's datasheet: T1 27504, T2 26435, T3 -1000, adc 519888 -> 25.08 C
    uint8_t tp[Bme280Calib::TP_LEN] = {0x70, 0x6B, 0x43, 0x67, 0x18, 0xFC};
    tp[25]                          = 75; // H1
    // H2 = 362, H3 = 0, H4 = 313 (0x139), H5 = 50 (0x032), H6 = 30: typical values
    uint8_t     h[Bme280Calib::H_LEN] = {0x6A, 0x01, 0x00, 0x13, 0x29, 0x03, 0x1E};
    Bme280Calib c;
    c.parse(tp, h);
    check("T1", c.t1, 27504, 0);
    check("T2", c.t2, 26435, 0);
    check("T3", c.t3, -1000, 0);
    check("H2", c.h2, 362, 0);
    check("H4", c.h4, 313, 0);
    check("H5", c.h5, 50, 0);

    int32_t tf = c.tFine(519888);
    check("t_fine", tf, 128422, 0);
    check("temperature", Bme280Calib::tempC(tf), 25.08, 0.001);
    for (int adc = 20000; adc <= 44000; adc += 4000)
    {
        char name[40];
        snprintf(name, sizeof(name), "humidity adc %d", adc);
        check(name, c.humidityPct(tf, adc), humFloat(c, tf, adc), 0.1);
    }

    // Negative H4 / H5 / H6 keep their sign: H4 = -2 (0xFFE), H5 = -100 (0xF9C)
    uint8_t hn[Bme280Calib::H_LEN] = {0x6A, 0x01, 0x00, 0xFF, 0xCE, 0xF9, 0xE2};
    c.parse(tp, hn);
    check("negative H4", c.h4, -2, 0);
    check("negative H5", c.h5, -100, 0);
    check("negative H6", c.h6, -30, 0);
    check("humidity, negative H4/H5/H6", c.humidityPct(tf, 9000), humFloat(c, tf, 9000), 0.1);

    // Below freezing
    check("negative temperature", Bme280Calib::tempC(c.tFine(400000)), -12.6, 1.0);

    printf(s_fail ? "%d FAILED\n" : "all passed\n", s_fail);
    return s_fail != 0;
}
