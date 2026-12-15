// Host test for the Daikin S21 codec (no ESP-IDF needed).
//   g++ -std=c++17 -I.. -I../../ir ../S21Codec.cpp test_s21.cpp -o test
#include <cstdio>
#include <cstring>

#include "S21Codec.h"

static int g_fail = 0;
#define CHECK(c)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(c))                                                                                                      \
        {                                                                                                              \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);                                                       \
            g_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

static bool same4(const uint8_t *a, const char *b)
{
    return memcmp(a, b, 4) == 0;
}

static void testFraming()
{
    // F1 poll from the protocol notes: 02 46 31 77 03
    uint8_t       f[s21::MAX_FRAME];
    const uint8_t f1[] = {'F', '1'};
    size_t        n    = s21::buildFrame(f1, 2, f);
    const uint8_t want[] = {0x02, 0x46, 0x31, 0x77, 0x03};
    CHECK(n == 5 && memcmp(f, want, 5) == 0);

    const uint8_t *body = nullptr;
    size_t         len  = 0;
    CHECK(s21::parseFrame(f, n, &body, &len) && len == 2 && body[0] == 'F' && body[1] == '1');

    // A sum of 0x03 (ETX) is sent as 0x05 (ENQ): "F1" = 0x77, "FF" = 0x8C, total 0x103
    const uint8_t etx_body[] = {'F', '1', 'F', 'F'};
    CHECK(s21::checksum(etx_body, 4) == 0x05);
    n = s21::buildFrame(etx_body, 4, f);
    for (size_t i = 1; i + 1 < n; i++)
        CHECK(f[i] != s21::ETX);
    CHECK(s21::parseFrame(f, n, &body, &len) && len == 4);
    // The other control values move too
    const uint8_t ack_body[] = {0x03, 0x03}; // sums to ACK
    CHECK(s21::checksum(ack_body, 2) == 0x08);

    // Bad checksum, missing ETX, missing STX, too short
    n = s21::buildFrame(f1, 2, f);
    f[3] ^= 1;
    CHECK(!s21::parseFrame(f, n, &body, &len));
    n = s21::buildFrame(f1, 2, f);
    CHECK(!s21::parseFrame(f, n - 1, &body, &len));
    CHECK(!s21::parseFrame(f + 1, n - 1, &body, &len));
    const uint8_t tiny[] = {0x02, 0x46, 0x46, 0x03};
    CHECK(!s21::parseFrame(tiny, 4, &body, &len));

    // Too long to build
    uint8_t big[s21::MAX_BODY + 1] = {};
    CHECK(s21::buildFrame(big, sizeof(big), f) == 0);
}

static void testD1G1()
{
    uint8_t p[4];
    AcState s;

    s = {true, AcMode::Heat, 21, AC_FAN_AUTO, false};
    s21::encodeD1(s, p);
    CHECK(same4(p, "14FA")); // on, heat, 18 + 6 * 0.5 = 21, fan auto

    s = {false, AcMode::Cool, 25, 3, false};
    s21::encodeD1(s, p);
    CHECK(same4(p, "03N5")); // off, cool, '@' + 2 * (25 - 18) = 'N', fan 3

    s = {true, AcMode::Dry, 26, 5, false};
    s21::encodeD1(s, p);
    CHECK(same4(p, "12@7")); // dry sends the '@' placeholder

    s = {true, AcMode::Fan, 26, 1, false};
    s21::encodeD1(s, p);
    CHECK(same4(p, "16@3"));

    s = {true, AcMode::Auto, 22, AC_FAN_AUTO, false};
    s21::encodeD1(s, p);
    CHECK(same4(p, "10HA"));

    // Decoding
    AcState d = {false, AcMode::Cool, 24, 2, true};
    CHECK(s21::decodeG1((const uint8_t *)"14FA", d));
    CHECK(d.power && d.mode == AcMode::Heat && d.temp == 21 && d.fan == AC_FAN_AUTO && d.swing); // swing untouched

    CHECK(s21::decodeG1((const uint8_t *)"17HB", d)); // auto (heating), quiet fan reads as auto
    CHECK(d.mode == AcMode::Auto && d.temp == 22 && d.fan == AC_FAN_AUTO);
    CHECK(s21::decodeG1((const uint8_t *)"10H4", d));
    CHECK(d.mode == AcMode::Auto && d.fan == 2);

    CHECK(s21::decodeG1((const uint8_t *)"13G7", d)); // 21.5 rounds up
    CHECK(d.mode == AcMode::Cool && d.temp == 22 && d.fan == 5);

    d.temp = 23;
    CHECK(s21::decodeG1((const uint8_t *)"06@5", d)); // fan mode keeps our set point
    CHECK(!d.power && d.mode == AcMode::Fan && d.temp == 23 && d.fan == 3);
    const uint8_t dry_sarara[] = {'1', '2', 0x80, 'A'};
    CHECK(s21::decodeG1(dry_sarara, d));
    CHECK(d.mode == AcMode::Dry && d.temp == 23);

    CHECK(!s21::decodeG1((const uint8_t *)"15@A", d)); // mode 5 unknown
    CHECK(!s21::decodeG1((const uint8_t *)"x4@A", d));

    // Round trips
    int trips = 0;
    for (int pw = 0; pw < 2; pw++)
        for (int m = 0; m < 5; m++)
            for (int t = 10; t <= 32; t++)
                for (int f = 0; f <= AC_FAN_MAX; f++)
                {
                    AcState in = {pw == 1, (AcMode)m, (uint8_t)t, (uint8_t)f, false};
                    s21::encodeD1(in, p);
                    // Dry and fan don't carry the set point, so decoding keeps the one already there
                    bool    carried = in.mode != AcMode::Dry && in.mode != AcMode::Fan;
                    AcState out     = {!in.power, AcMode::Heat, carried ? (uint8_t)0 : (uint8_t)t, 0, false};
                    bool    ok      = s21::decodeG1(p, out);
                    CHECK(ok && out == in);
                    trips++;
                }
    printf("D1/G1: %d round trips\n", trips);
}

static void testSwing()
{
    uint8_t p[4];
    s21::encodeD5(true, nullptr, p);
    CHECK(same4(p, "1?00"));
    s21::encodeD5(false, nullptr, p);
    CHECK(same4(p, "0000"));

    const uint8_t h_only[] = {'2', '?', '9', 0x80}; // horizontal on, humidity '9'
    s21::encodeD5(true, h_only, p);
    CHECK(same4(p, "7?90"));
    s21::encodeD5(false, h_only, p);
    CHECK(same4(p, "2?90"));

    const uint8_t both[] = {'7', '?', '0', 0x80};
    s21::encodeD5(false, both, p);
    CHECK(same4(p, "2?00"));

    bool v = false;
    CHECK(s21::decodeG5(both, v) && v);
    CHECK(s21::decodeG5(h_only, v) && !v);
    CHECK(s21::decodeG5((const uint8_t *)"1?00", v) && v);
    CHECK(s21::decodeG5((const uint8_t *)"0000", v) && !v);
    CHECK(!s21::decodeG5((const uint8_t *)"?000", v));
}

static void testValues()
{
    int v = 0;
    CHECK(s21::decodeReversed((const uint8_t *)"562+", 4, v) && v == 265);
    CHECK(s21::decodeReversed((const uint8_t *)"520-", 4, v) && v == -25);
    CHECK(s21::decodeReversed((const uint8_t *)"970", 3, v) && v == 79);
    CHECK(s21::decodeReversed((const uint8_t *)"001+", 4, v) && v == 100);
    CHECK(!s21::decodeReversed((const uint8_t *)"12a+", 4, v));
    CHECK(!s21::decodeReversed((const uint8_t *)"+", 1, v));

    const uint8_t g8_v0[] = {'0', 0, 0, 0};
    const uint8_t g8_v1[] = {'0', '1', 0, 0};
    const uint8_t g8_v2[] = {'0', '2', 0, 0};
    CHECK(s21::versionFromG8(g8_v0) == 0);
    CHECK(s21::versionFromG8(g8_v1) == 100);
    CHECK(s21::versionFromG8(g8_v2) == 200);
    CHECK(s21::versionFromGY00((const uint8_t *)"0230") == 320);
    CHECK(s21::versionFromGY00((const uint8_t *)"0430") == 340);
    const uint8_t gy_bad[] = {0, 0, 0, 0};
    CHECK(s21::versionFromGY00(gy_bad) == -1);
}

int main()
{
    testFraming();
    testD1G1();
    testSwing();
    testValues();
    if (g_fail)
    {
        printf("%d check(s) failed\n", g_fail);
        return 1;
    }
    printf("S21 codec: all passed\n");
    return 0;
}
