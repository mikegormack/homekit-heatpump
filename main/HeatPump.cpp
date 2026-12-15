#include "HeatPump.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <esp_log.h>
#include <nvs.h>
#include <sdkconfig.h>

#include <S21Codec.h>

static const char *TAG    = "HeatPump";
static const char *NVS_NS = "hpump";

// Bits of the task notification value
static constexpr uint32_t NOTIFY_SEND = 1;

static constexpr int     S21_RETRIES      = 3; // attempts per D1 / D5 write
static constexpr int     S21_MISSES_LOST  = 3; // failed polls in a row before the unit counts as gone
static constexpr uint8_t S21_NAKS_GIVE_UP = 3; // NAKs before a sensor poll is dropped until the next boot

namespace
{
struct SensorPoll
{
    const char *cmd, *reply;
};
// One sensor per poll cycle, in turn
const SensorPoll SENSORS[] = {
    {"RH", "SH"}, // inside temperature, 0.1 C
    {"Ra", "Sa"}, // outside temperature, 0.1 C
    {"Re", "Se"}, // inside humidity, %
    {"Rd", "Sd"}, // compressor frequency, Hz
};
constexpr int SENSOR_COUNT = sizeof(SENSORS) / sizeof(SENSORS[0]);

std::string toHex(const uint8_t *p, size_t n)
{
    std::string s;
    char        b[4];
    for (size_t i = 0; i < n; i++)
    {
        snprintf(b, sizeof(b), i ? " %02X" : "%02X", p[i]);
        s += b;
    }
    return s;
}
} // namespace

void HeatPump::init(EventLog *log)
{
    m_log   = log;
    m_mutex = xSemaphoreCreateMutex();
    load();
    m_link = m_saved_link;
    // S21 is Daikin's port, so the Daikin limits apply whatever the IR brand setting says
    m_proto.reset(AcProtocol::create(m_link == Link::S21 ? AcBrand::Daikin : m_brand));
    clamp(m_state);
    m_sent = m_state;
    ESP_LOGI(TAG, "%s link, brand %s, state: %s %s %dC fan %d swing %d", linkName(m_link), acBrandName(m_brand),
             m_state.power ? "on" : "off", acModeName(m_state.mode), m_state.temp, m_state.fan, m_state.swing);
}

void HeatPump::startIr(IrTransceiver *ir)
{
    m_ir = ir;
    if (m_ir)
        m_ir->setRxHandler([this](const IrPulse *p, size_t n) { onIrBurst(p, n); });
    xTaskCreate(task, "heatpump", 4096, this, 4, &m_task);
}

void HeatPump::startS21(S21Port *port)
{
    m_s21 = port;
    xTaskCreate(task, "heatpump", 4096, this, 4, &m_task);
}

void HeatPump::load()
{
#ifdef CONFIG_HEATPUMP_DEFAULT_DAIKIN
    m_brand = AcBrand::Daikin;
#else
    m_brand = AcBrand::Toshiba;
#endif
#ifdef CONFIG_HEATPUMP_DEFAULT_S21
    m_saved_link = Link::S21;
#else
    m_saved_link = Link::Ir;
#endif
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return;
    uint8_t  brand  = 0;
    uint8_t  link   = 0;
    uint16_t packed = 0;
    if (nvs_get_u8(h, "brand", &brand) == ESP_OK && brand <= (uint8_t)AcBrand::Daikin)
        m_brand = (AcBrand)brand;
    if (nvs_get_u8(h, "link", &link) == ESP_OK && link <= (uint8_t)Link::S21)
        m_saved_link = (Link)link;
    if (nvs_get_u16(h, "state", &packed) == ESP_OK)
        m_state = acStateUnpack(packed);
    nvs_close(h);
}

void HeatPump::save()
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    nvs_set_u8(h, "brand", (uint8_t)m_brand);
    nvs_set_u16(h, "state", acStatePack(m_state));
    nvs_commit(h);
    nvs_close(h);
}

void HeatPump::clamp(AcState &s) const
{
    uint8_t lo = m_proto->minTemp(), hi = m_proto->maxTemp();
    if (s.temp < lo)
        s.temp = lo;
    if (s.temp > hi)
        s.temp = hi;
    if (s.fan > AC_FAN_MAX)
        s.fan = AC_FAN_MAX;
}

bool HeatPump::setLink(Link link)
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    bool changed = link != m_saved_link;
    if (changed)
    {
        m_saved_link = link;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK)
        {
            nvs_set_u8(h, "link", (uint8_t)link);
            nvs_commit(h);
            nvs_close(h);
        }
    }
    xSemaphoreGive(m_mutex);
    if (changed)
    {
        if (m_log)
            m_log->add(0xFF, LogEvt::LINK_CHANGE, (uint16_t)link);
        ESP_LOGI(TAG, "Connection set to %s (applies after a reboot)", linkName(link));
    }
    return changed;
}

bool HeatPump::setBrand(AcBrand brand)
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    bool changed = brand != m_brand;
    if (changed)
    {
        m_brand = brand;
        if (m_link == Link::Ir)
        {
            m_proto.reset(AcProtocol::create(brand));
            clamp(m_state);
        }
        save();
        if (m_log)
            m_log->add(0xFF, LogEvt::BRAND_CHANGE, (uint16_t)brand);
        ESP_LOGI(TAG, "Brand set to %s", acBrandName(brand));
    }
    xSemaphoreGive(m_mutex);
    return changed;
}

AcState HeatPump::state()
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    AcState s = m_state;
    xSemaphoreGive(m_mutex);
    return s;
}

HeatPump::RxInfo HeatPump::lastRx()
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    RxInfo r = m_rx;
    xSemaphoreGive(m_mutex);
    return r;
}

HeatPump::UnitInfo HeatPump::unitInfo()
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    UnitInfo u = m_unit;
    xSemaphoreGive(m_mutex);
    return u;
}

void HeatPump::update(const std::function<void(AcState &)> &fn, Source src)
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    AcState s = m_state;
    fn(s);
    clamp(s);

    bool changed = s != m_state;
    if (changed)
    {
        m_state = s;
        if (src == Source::Remote)
            m_sent = s; // the unit already has it
        else
            m_pending_src = src;
    }
    xSemaphoreGive(m_mutex);

    if (!changed)
        return;
    notify(s, src);
    if (m_task)
        xTaskNotify(m_task, NOTIFY_SEND, eSetBits); // Remote changes only need saving
}

void HeatPump::resend()
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    m_force       = true;
    m_pending_src = Source::System;
    xSemaphoreGive(m_mutex);
    if (m_task)
        xTaskNotify(m_task, NOTIFY_SEND, eSetBits);
}

void HeatPump::notify(const AcState &s, Source src)
{
    for (auto &l : m_listeners)
        l(s, src);
}

void HeatPump::onIrBurst(const IrPulse *p, size_t n)
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    AcState s  = m_state;
    bool    ok = m_proto->decode(p, n, s);

    const std::vector<uint8_t> &bytes = m_proto->lastBytes();
    m_rx.ts                           = (uint32_t)time(nullptr);
    m_rx.decoded                      = ok;
    m_rx.pulses                       = n;
    m_rx.hex                          = toHex(bytes.data(), bytes.size());
    std::string hex                   = m_rx.hex;
    xSemaphoreGive(m_mutex);

    if (!ok)
    {
        ESP_LOGI(TAG, "IR burst not recognised as %s (%u pulses): %s", acBrandName(m_brand), (unsigned)n, hex.c_str());
        return;
    }
    ESP_LOGI(TAG, "Remote: %s %s %dC fan %d swing %d", s.power ? "on" : "off", acModeName(s.mode), s.temp, s.fan,
             s.swing);
    if (m_log && s != state())
        m_log->add((uint8_t)Source::Remote, LogEvt::STATE_SYNC, acStatePack(s));
    update([&](AcState &st) { st = s; }, Source::Remote);
}

// ---------------------------------------------------------------------------
// Task: sends settled changes; with S21 also polls the unit
// ---------------------------------------------------------------------------

void HeatPump::task(void *arg)
{
    static_cast<HeatPump *>(arg)->run();
}

void HeatPump::run()
{
    const TickType_t wait = m_s21 ? pdMS_TO_TICKS(S21_POLL_MS) : portMAX_DELAY;
    uint32_t         bits = 0;

    if (m_s21)
        s21Poll();
    while (true)
    {
        if (xTaskNotifyWait(0, UINT32_MAX, &bits, wait) == pdTRUE)
        {
            // Wait until changes stop arriving so a burst of HomeKit writes becomes one command
            while (xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(SEND_SETTLE_MS)) == pdTRUE)
            {
            }
            sendPending();
        }
        if (m_s21)
            s21Poll(); // straight after a send too, so what the unit accepted shows at once
    }
}

void HeatPump::sendPending()
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    AcState now   = m_state;
    AcState prev  = m_sent;
    bool    force = m_force;
    Source  src   = m_pending_src;
    m_force       = false;
    save();
    bool send = force || now != prev;
    if (send)
        m_sent = now; // with S21, the next poll corrects this if the unit didn't take it
    xSemaphoreGive(m_mutex);

    if (!send)
        return;
    bool ok = m_s21 ? s21Send(now, prev, force) : irSend(now, prev, force);
    if (ok && m_log)
        m_log->add((uint8_t)src, LogEvt::CMD_SEND, acStatePack(now));
}

bool HeatPump::irSend(const AcState &now, AcState prev, bool force)
{
    if (!m_ir)
        return false;
    if (force)
        prev.swing = !now.swing; // make Toshiba resend the swing message as well
    std::vector<IrPulse> pulses;
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    m_proto->encode(now, prev, pulses);
    xSemaphoreGive(m_mutex);
    return !pulses.empty() && m_ir->send(pulses);
}

// ---------------------------------------------------------------------------
// S21
// ---------------------------------------------------------------------------

bool HeatPump::s21Send(const AcState &now, const AcState &prev, bool force)
{
    bool ok = true;
    if (force || now.power != prev.power || now.mode != prev.mode || now.temp != prev.temp || now.fan != prev.fan)
    {
        uint8_t p[4];
        s21::encodeD1(now, p);
        ok = s21Command("D1", p) && ok;
    }
    if (force || now.swing != prev.swing)
    {
        uint8_t g5[4];
        xSemaphoreTake(m_mutex, portMAX_DELAY);
        bool have = m_have_g5;
        memcpy(g5, m_g5, sizeof(g5));
        xSemaphoreGive(m_mutex);
        uint8_t p[4];
        s21::encodeD5(now.swing, have ? g5 : nullptr, p);
        ok = s21Command("D5", p) && ok;
    }
    return ok;
}

bool HeatPump::s21Command(const char *code, const uint8_t p[4])
{
    for (int i = 0; i < S21_RETRIES; i++)
    {
        S21Port::Result r = m_s21->command(code, p, 4);
        if (r == S21Port::Result::Ok)
        {
            ESP_LOGI(TAG, "S21 %s %s", code, toHex(p, 4).c_str());
            return true;
        }
        xSemaphoreTake(m_mutex, portMAX_DELAY);
        m_unit.errors++;
        xSemaphoreGive(m_mutex);
        ESP_LOGW(TAG, "S21 %s %s: %s", code, toHex(p, 4).c_str(), S21Port::resultName(r));
    }
    return false;
}

S21Port::Result HeatPump::s21Query(const char *code, const char *reply_code, uint8_t *payload, size_t *len)
{
    uint8_t         r[s21::MAX_BODY];
    size_t          n   = 0;
    S21Port::Result res = m_s21->query(code, r, &n);
    size_t          rc  = strlen(reply_code);
    if (res == S21Port::Result::Ok && (n < rc || memcmp(r, reply_code, rc) != 0))
        res = S21Port::Result::BadReply;
    if (res != S21Port::Result::Ok)
    {
        if (res != S21Port::Result::Nak) // a NAK just means the unit doesn't support it
        {
            xSemaphoreTake(m_mutex, portMAX_DELAY);
            m_unit.errors++;
            xSemaphoreGive(m_mutex);
        }
        *len = 0;
        return res;
    }
    *len = n - rc;
    memcpy(payload, r + rc, *len);
    return res;
}

void HeatPump::s21Poll()
{
    uint8_t g1[s21::MAX_BODY], g5[s21::MAX_BODY];
    size_t  n1 = 0, n5 = 0;

    // F1 doubles as the heartbeat
    if (s21Query("F1", "G1", g1, &n1) != S21Port::Result::Ok || n1 < 4)
    {
        if (++m_misses == S21_MISSES_LOST)
        {
            ESP_LOGW(TAG, "S21: no reply from the unit");
            xSemaphoreTake(m_mutex, portMAX_DELAY);
            m_unit.online = false;
            xSemaphoreGive(m_mutex);
            if (!m_lost_logged && m_log)
                m_log->add(0xFF, LogEvt::LINK_LOST);
            m_lost_logged = true;
        }
        return;
    }
    m_misses = 0;

    xSemaphoreTake(m_mutex, portMAX_DELAY);
    bool was_online    = m_unit.online;
    m_unit.online      = true;
    m_unit.last_seen   = (uint32_t)time(nullptr);
    xSemaphoreGive(m_mutex);
    if (!was_online)
    {
        ESP_LOGI(TAG, "S21: unit connected");
        if (m_lost_logged && m_log)
            m_log->add(0xFF, LogEvt::LINK_OK);
        m_lost_logged = false;
        s21Identify();
    }

    bool have5 = s21Query("F5", "G5", g5, &n5) == S21Port::Result::Ok && n5 >= 4;

    xSemaphoreTake(m_mutex, portMAX_DELAY);
    AcState s     = m_state;
    bool    valid = s21::decodeG1(g1, s);
    bool    vswing;
    if (have5 && s21::decodeG5(g5, vswing))
    {
        s.swing = vswing;
        memcpy(m_g5, g5, sizeof(m_g5));
        m_have_g5 = true;
    }
    clamp(s);
    m_unit.raw = "G1 " + toHex(g1, 4) + (have5 ? "  G5 " + toHex(g5, 4) : "");
    // A local change still waiting to be sent wins; the poll after the send picks up what the unit took
    bool pending = m_force || m_state != m_sent;
    bool changed = valid && !pending && s != m_state;
    if (changed)
    {
        m_state = s;
        m_sent  = s;
        save();
    }
    xSemaphoreGive(m_mutex);

    if (!valid)
        ESP_LOGW(TAG, "S21: G1 not understood: %s", toHex(g1, 4).c_str());
    if (changed)
    {
        ESP_LOGI(TAG, "Unit: %s %s %dC fan %d swing %d", s.power ? "on" : "off", acModeName(s.mode), s.temp, s.fan,
                 s.swing);
        if (m_log)
            m_log->add((uint8_t)Source::Unit, LogEvt::STATE_SYNC, acStatePack(s));
        notify(s, Source::Unit);
    }

    s21PollSensor();
}

void HeatPump::s21Identify()
{
    uint8_t p[s21::MAX_BODY];
    size_t  n       = 0;
    int     version = -1;

    // FY00 is version 3 and later (older units NAK it); F8 stops at 2.0
    if (s21Query("FY00", "GY", p, &n) == S21Port::Result::Ok && n >= 4)
        version = s21::versionFromGY00(n >= 6 ? p + 2 : p); // skip the echoed "00" if present
    if (version < 0 && s21Query("F8", "G8", p, &n) == S21Port::Result::Ok && n >= 4)
        version = s21::versionFromG8(p);

    char model[5] = "";
    if (s21Query("FC", "GC", p, &n) == S21Port::Result::Ok && n >= 4)
    {
        for (int i = 0; i < 4; i++)
        {
            uint8_t c = p[3 - i]; // sent reversed; looks like a hex number
            bool    ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
            model[i]   = ok ? (char)c : '?';
        }
        model[4] = '\0';
    }

    xSemaphoreTake(m_mutex, portMAX_DELAY);
    m_unit.version = version;
    memcpy(m_unit.model, model, sizeof(model));
    xSemaphoreGive(m_mutex);
    if (version >= 0)
        ESP_LOGI(TAG, "S21 protocol %d.%02d, model code %s", version / 100, version % 100, model[0] ? model : "?");
    else
        ESP_LOGI(TAG, "S21 protocol version unknown, model code %s", model[0] ? model : "?");
}

void HeatPump::s21PollSensor()
{
    for (int tries = 0; tries < SENSOR_COUNT; tries++)
    {
        int i        = m_sensor_idx;
        m_sensor_idx = (m_sensor_idx + 1) % SENSOR_COUNT;
        if (m_sensor_naks[i] >= S21_NAKS_GIVE_UP)
            continue; // the unit doesn't have this one

        uint8_t         p[s21::MAX_BODY];
        size_t          n = 0;
        S21Port::Result r = s21Query(SENSORS[i].cmd, SENSORS[i].reply, p, &n);
        if (r == S21Port::Result::Nak)
        {
            if (++m_sensor_naks[i] == S21_NAKS_GIVE_UP)
                ESP_LOGI(TAG, "S21: %s not supported by this unit", SENSORS[i].cmd);
            return;
        }
        int v = 0;
        if (r != S21Port::Result::Ok || !s21::decodeReversed(p, n, v))
            return;

        xSemaphoreTake(m_mutex, portMAX_DELAY);
        switch (i)
        {
            case 0:
                m_unit.inside     = v / 10.0f;
                m_unit.has_inside = true;
                break;
            case 1:
                m_unit.outside     = v / 10.0f;
                m_unit.has_outside = true;
                break;
            case 2:
                if (v >= 0 && v <= 100)
                {
                    m_unit.humidity     = (uint8_t)v;
                    m_unit.has_humidity = true;
                }
                break;
            case 3:
                if (v >= 0 && v < 999) // 999 = not supported
                {
                    m_unit.compressor     = (uint16_t)v;
                    m_unit.has_compressor = true;
                }
                break;
        }
        xSemaphoreGive(m_mutex);
        return;
    }
}
