// Host test for the IR protocol encoders/decoders (no ESP-IDF needed).
//   g++ -std=c++17 -I.. ../AcProtocol.cpp ../ToshibaProtocol.cpp ../DaikinProtocol.cpp test_protocols.cpp -o test
#include <cstdio>
#include <cstring>
#include <vector>

#include "AcProtocol.h"
#include "DaikinProtocol.h"
#include "ToshibaProtocol.h"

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

// Model an IR receiver: marks stretched, spaces shortened. Split at gaps > 12 ms like the RMT idle threshold.
static std::vector<std::vector<IrPulse>> capture(const std::vector<IrPulse> &tx, int jitter)
{
    std::vector<std::vector<IrPulse>> out(1);
    for (auto p : tx)
    {
        int     sp = (int)p.space - jitter;
        IrPulse r  = {(uint16_t)((int)p.mark + jitter), (uint16_t)(sp > 1 ? sp : 1)};
        if (p.space > 12000)
        {
            r.space = 0xFFFF;
            out.back().push_back(r);
            out.emplace_back();
        }
        else
            out.back().push_back(r);
    }
    if (out.back().empty())
        out.pop_back();
    else
        out.back().back().space = 0xFFFF;
    return out;
}

static bool roundTrip(AcProtocol &proto, const AcState &s, const AcState &prev, int jitter, AcState &got)
{
    std::vector<IrPulse> tx;
    proto.encode(s, prev, tx);
    got       = prev;
    bool any  = false;
    for (auto &burst : capture(tx, jitter))
        any |= proto.decode(burst.data(), burst.size(), got);
    return any;
}

static void testAll(AcProtocol &proto)
{
    const AcMode modes[] = {AcMode::Auto, AcMode::Heat, AcMode::Cool, AcMode::Dry, AcMode::Fan};
    int          n       = 0;
    for (int power = 0; power <= 1; power++)
        for (AcMode m : modes)
            for (uint8_t t = proto.minTemp(); t <= proto.maxTemp(); t++)
                for (uint8_t fan = 0; fan <= AC_FAN_MAX; fan++)
                    for (int swing = 0; swing <= 1; swing++)
                        for (int jitter : {-120, 0, 150})
                        {
                            AcState s{(bool)power, m, t, fan, (bool)swing};
                            AcState prev = s;
                            prev.swing   = !s.swing; // force Toshiba to send the swing frame too
                            AcState got;
                            bool    ok = roundTrip(proto, s, prev, jitter, got);
                            // An "off" Toshiba frame carries no mode; it keeps the previous one.
                            if (!s.power && proto.brand() == AcBrand::Toshiba)
                                got.mode = s.mode;
                            if (!ok || got != s)
                            {
                                if (g_fail < 10)
                                    printf("FAIL %s p=%d m=%s t=%d f=%d sw=%d j=%d -> ok=%d p=%d m=%s t=%d f=%d sw=%d\n",
                                           proto.name(), power, acModeName(m), t, fan, swing, jitter, ok, got.power,
                                           acModeName(got.mode), got.temp, got.fan, got.swing);
                                g_fail++;
                            }
                            n++;
                        }
    printf("%s: %d round trips\n", proto.name(), n);
}

int main()
{
    ToshibaProtocol tosh;
    DaikinProtocol  daik;

    // Toshiba reset frame from the reference implementation: F2 0D 03 FC 01 00 00 00 01
    {
        uint8_t b[ToshibaProtocol::STATE_LEN];
        ToshibaProtocol::buildState(AcState{true, AcMode::Auto, 17, AC_FAN_AUTO, false}, b);
        const uint8_t exp[] = {0xF2, 0x0D, 0x03, 0xFC, 0x01, 0x00, 0x00, 0x00, 0x01};
        CHECK(memcmp(b, exp, sizeof(exp)) == 0);
    }

    // Daikin reference section 3 (heat, 15 C, quiet fan) from IRremoteESP8266's tests
    {
        const uint8_t ref[] = {0x11, 0xDA, 0x27, 0x00, 0x00, 0x49, 0x1E, 0x00, 0xB0, 0x00,
                               0x00, 0x06, 0x60, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x4F};
        AcState       s;
        CHECK(DaikinProtocol::parseState(ref, sizeof(ref), s));
        CHECK(s.power && s.mode == AcMode::Heat && s.temp == 15 && s.fan == AC_FAN_AUTO && !s.swing);

        uint8_t b[DaikinProtocol::STATE_LEN];
        DaikinProtocol::buildState(s, b);
        // Same frame except fan nibble: auto (0xA) instead of quiet (0xB), so checksum is 0x4F - 0x10
        CHECK(b[8] == 0xA0 && b[18] == 0x3F);
        b[8] = 0xB0;
        b[18] = 0x4F;
        CHECK(memcmp(b, ref, sizeof(ref)) == 0);
    }

    // Corrupted checksum is rejected
    {
        uint8_t b[DaikinProtocol::STATE_LEN];
        DaikinProtocol::buildState(AcState{}, b);
        b[18] ^= 1;
        AcState s;
        CHECK(!DaikinProtocol::parseState(b, sizeof(b), s));
        uint8_t t[ToshibaProtocol::STATE_LEN];
        ToshibaProtocol::buildState(AcState{}, t);
        t[8] ^= 1;
        CHECK(!ToshibaProtocol::parseState(t, sizeof(t), s));
    }

    // A Daikin frame isn't mistaken for Toshiba and the other way round
    {
        std::vector<IrPulse> tx;
        AcState              s{true, AcMode::Cool, 24, 3, false}, got;
        daik.encode(s, s, tx);
        bool any = false;
        for (auto &b : capture(tx, 0))
            any |= tosh.decode(b.data(), b.size(), got);
        CHECK(!any);
        tx.clear();
        tosh.encode(s, s, tx);
        any = false;
        for (auto &b : capture(tx, 0))
            any |= daik.decode(b.data(), b.size(), got);
        CHECK(!any);
    }

    testAll(tosh);
    testAll(daik);

    // Pack/unpack used by the event log
    {
        AcState s{true, AcMode::Dry, 31, 4, true};
        CHECK(acStateUnpack(acStatePack(s)) == s);
    }

    printf(g_fail ? "%d FAILURES\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
