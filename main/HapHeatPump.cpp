#include "HapHeatPump.h"

#include <math.h>
#include <string.h>

#include <esp_log.h>
#include <hap_apple_chars.h>
#include <hap_apple_servs.h>
#include <nvs.h>

static const char *TAG = "HapHeatPump";

// HomeKit enum values
enum : uint8_t
{
    TARGET_AUTO = 0,
    TARGET_HEAT = 1,
    TARGET_COOL = 2,
};
enum : uint8_t
{
    CUR_INACTIVE = 0,
    CUR_IDLE     = 1,
    CUR_HEATING  = 2,
    CUR_COOLING  = 3,
};

static uint8_t toTarget(AcMode m)
{
    switch (m)
    {
        case AcMode::Heat: return TARGET_HEAT;
        case AcMode::Cool: return TARGET_COOL;
        default:           return TARGET_AUTO;
    }
}

// Fan service rotation speed: the manual speed, or the last one while on auto
float HapHeatPump::fanSpeedPct(const AcState &s) const
{
    return (s.fan == AC_FAN_AUTO ? m_last_speed : s.fan) * 20.0f;
}

void HapHeatPump::setChar(hap_serv_t *serv, const char *uuid, hap_val_t v)
{
    hap_char_t *hc = hap_serv_get_char_by_uuid(serv, uuid);
    if (hc)
        hap_char_update_val(hc, &v);
}

void HapHeatPump::addServices(hap_acc_t *acc, bool has_humidity)
{
    const AcProtocol &proto = m_hp.protocol();
    AcState           s     = m_hp.state();
    float             lo = proto.minTemp(), hi = proto.maxTemp();

    m_heat_th = s.temp;
    m_cool_th = s.temp;
    if (s.mode == AcMode::Auto)
    {
        m_heat_th = fmaxf(lo, s.temp - 1.0f);
        m_cool_th = fminf(hi, s.temp + 1.0f);
    }

    m_hc = hap_serv_heater_cooler_create(s.power, m_room_temp, currentState(s), toTarget(s.mode));
    hap_serv_add_char(m_hc, hap_char_name_create((char *)"Heat Pump"));

    hap_char_t *hc = hap_char_heating_threshold_temperature_create(m_heat_th);
    hap_char_float_set_constraints(hc, lo, hi, 1.0f);
    hap_serv_add_char(m_hc, hc);

    hc = hap_char_cooling_threshold_temperature_create(m_cool_th);
    hap_char_float_set_constraints(hc, lo, hi, 1.0f);
    hap_serv_add_char(m_hc, hc);

    hc = hap_char_rotation_speed_create(s.fan * 20.0f);
    hap_char_float_set_constraints(hc, 0.0f, 100.0f, 20.0f);
    hap_serv_add_char(m_hc, hc);

    hap_serv_add_char(m_hc, hap_char_swing_mode_create(s.swing ? 1 : 0));

    hap_serv_set_priv(m_hc, this);
    hap_serv_set_write_cb(m_hc, writeCb);
    hap_serv_mark_primary(m_hc);
    hap_acc_add_serv(acc, m_hc);

    // Linked fan service: the Home app's only way to show fan speed and swing for this accessory
    if (s.fan != AC_FAN_AUTO)
        m_last_speed = s.fan;
    m_fan = hap_serv_fan_v2_create(s.power);
    hap_serv_add_char(m_fan, hap_char_name_create((char *)"Fan"));
    hc = hap_char_rotation_speed_create(fanSpeedPct(s));
    hap_char_float_set_constraints(hc, 0.0f, 100.0f, 20.0f);
    hap_serv_add_char(m_fan, hc);
    hap_serv_add_char(m_fan, hap_char_target_fan_state_create(s.fan == AC_FAN_AUTO ? 1 : 0));
    hap_serv_add_char(m_fan, hap_char_swing_mode_create(s.swing ? 1 : 0));
    hap_serv_set_priv(m_fan, this);
    hap_serv_set_write_cb(m_fan, fanWriteCb);
    hap_acc_add_serv(acc, m_fan);
    hap_serv_link_serv(m_hc, m_fan);

    if (has_humidity)
    {
        m_hum = hap_serv_humidity_sensor_create(50.0f);
        hap_serv_add_char(m_hum, hap_char_name_create((char *)"Humidity"));
        hap_acc_add_serv(acc, m_hum);
    }

    // Keep HomeKit in step with changes from the web page and the original remote
    m_hp.addListener(
        [this](const AcState &st, HeatPump::Source src)
        {
            (void)src;
            push(st);
        });
}

void HapHeatPump::addServiceAfter(hap_acc_t *acc, hap_serv_t *serv)
{
    static constexpr int HUM_IIDS = 3; // humidity service, its reading and its name

    hap_acc_add_serv(acc, serv);
    if (m_hum)
        return;
    hap_serv_set_iid(serv, hap_serv_get_iid(serv) + HUM_IIDS);
    for (hap_char_t *hc = hap_serv_get_first_char(serv); hc; hc = hap_char_get_next(hc))
        hap_char_set_iid(hc, hap_char_get_iid(hc) + HUM_IIDS);
}

void HapHeatPump::addTempSensorIfNoHumidity(hap_acc_t *acc)
{
    if (m_hum)
        return;
    m_temp = hap_serv_temperature_sensor_create(m_room_temp);
    hap_serv_add_char(m_temp, hap_char_name_create((char *)"Temperature"));
    addServiceAfter(acc, m_temp);
}

void HapHeatPump::announceServiceChange()
{
    nvs_handle_t h;
    if (nvs_open("hpump", NVS_READWRITE, &h) != ESP_OK)
        return;
    uint8_t had = 1, has = m_hum ? 1 : 0; // firmware before this was stored always had the service
    nvs_get_u8(h, "hap_hum", &had);
    if (had != has && hap_update_config_number() == HAP_SUCCESS)
    {
        ESP_LOGI(TAG, "Humidity service %s: telling HomeKit", has ? "added" : "removed");
        nvs_set_u8(h, "hap_hum", has);
        nvs_commit(h);
    }
    nvs_close(h);
}

uint8_t HapHeatPump::currentState(const AcState &s) const
{
    if (!s.power)
        return CUR_INACTIVE;
    if (!m_has_temp)
        return CUR_IDLE;
    switch (s.mode)
    {
        case AcMode::Heat: return m_room_temp < s.temp ? CUR_HEATING : CUR_IDLE;
        case AcMode::Cool: return m_room_temp > s.temp ? CUR_COOLING : CUR_IDLE;
        case AcMode::Auto:
            if (m_room_temp < s.temp - 1.0f)
                return CUR_HEATING;
            if (m_room_temp > s.temp + 1.0f)
                return CUR_COOLING;
            return CUR_IDLE;
        default: return CUR_IDLE;
    }
}

void HapHeatPump::push(const AcState &s)
{
    if (!m_hc)
        return;
    const AcProtocol &proto = m_hp.protocol();
    float             lo = proto.minTemp(), hi = proto.maxTemp();

    if (s.mode == AcMode::Heat)
        m_heat_th = s.temp;
    else if (s.mode == AcMode::Cool)
        m_cool_th = s.temp;
    else if (s.mode == AcMode::Auto && lroundf((m_heat_th + m_cool_th) / 2) != s.temp)
    {
        m_heat_th = fmaxf(lo, s.temp - 1.0f);
        m_cool_th = fminf(hi, s.temp + 1.0f);
    }

    hap_val_t v;
    v.u = s.power ? 1 : 0;
    setChar(m_hc, HAP_CHAR_UUID_ACTIVE, v);
    v.u = toTarget(s.mode);
    setChar(m_hc, HAP_CHAR_UUID_TARGET_HEATER_COOLER_STATE, v);
    v.u = currentState(s);
    setChar(m_hc, HAP_CHAR_UUID_CURRENT_HEATER_COOLER_STATE, v);
    v.f = m_heat_th;
    setChar(m_hc, HAP_CHAR_UUID_HEATING_THRESHOLD_TEMPERATURE, v);
    v.f = m_cool_th;
    setChar(m_hc, HAP_CHAR_UUID_COOLING_THRESHOLD_TEMPERATURE, v);
    v.f = s.fan * 20.0f;
    setChar(m_hc, HAP_CHAR_UUID_ROTATION_SPEED, v);
    v.u = s.swing ? 1 : 0;
    setChar(m_hc, HAP_CHAR_UUID_SWING_MODE, v);

    if (s.fan != AC_FAN_AUTO)
        m_last_speed = s.fan;
    if (m_fan)
    {
        v.u = s.power ? 1 : 0;
        setChar(m_fan, HAP_CHAR_UUID_ACTIVE, v);
        v.u = s.fan == AC_FAN_AUTO ? 1 : 0;
        setChar(m_fan, HAP_CHAR_UUID_TARGET_FAN_STATE, v);
        v.f = fanSpeedPct(s);
        setChar(m_fan, HAP_CHAR_UUID_ROTATION_SPEED, v);
        v.u = s.swing ? 1 : 0;
        setChar(m_fan, HAP_CHAR_UUID_SWING_MODE, v);
    }
}

void HapHeatPump::setRoom(bool has_temp, float temp_c, bool has_hum, float rh_pct)
{
    if (!m_hc)
        return;
    hap_val_t v;
    if (has_temp && (!m_has_temp || fabsf(temp_c - m_room_temp) >= 0.1f))
    {
        m_has_temp  = true;
        m_room_temp = temp_c;
        v.f         = temp_c;
        setChar(m_hc, HAP_CHAR_UUID_CURRENT_TEMPERATURE, v);
        if (m_temp)
            setChar(m_temp, HAP_CHAR_UUID_CURRENT_TEMPERATURE, v);
    }

    // Only notify controllers when the value actually changes
    uint8_t     cur = currentState(m_hp.state());
    hap_char_t *hc  = hap_serv_get_char_by_uuid(m_hc, HAP_CHAR_UUID_CURRENT_HEATER_COOLER_STATE);
    if (hc && hap_char_get_val(hc)->u != cur)
    {
        v.u = cur;
        hap_char_update_val(hc, &v);
    }

    if (has_hum && m_hum)
    {
        hc = hap_serv_get_char_by_uuid(m_hum, HAP_CHAR_UUID_CURRENT_RELATIVE_HUMIDITY);
        if (hc && fabsf(hap_char_get_val(hc)->f - rh_pct) >= 1.0f)
        {
            v.f = rh_pct;
            hap_char_update_val(hc, &v);
        }
    }
}

int HapHeatPump::writeCb(hap_write_data_t write_data[], int count, void *serv_priv, void *write_priv)
{
    HapHeatPump *self = static_cast<HapHeatPump *>(serv_priv);
    AcState      s    = self->m_hp.state();
    bool         temp_touched = false;

    for (int i = 0; i < count; i++)
    {
        hap_write_data_t *w    = &write_data[i];
        const char       *uuid = hap_char_get_type_uuid(w->hc);

        if (!strcmp(uuid, HAP_CHAR_UUID_ACTIVE))
        {
            s.power = w->val.u != 0;
        }
        else if (!strcmp(uuid, HAP_CHAR_UUID_TARGET_HEATER_COOLER_STATE))
        {
            s.mode       = w->val.u == TARGET_HEAT ? AcMode::Heat : w->val.u == TARGET_COOL ? AcMode::Cool : AcMode::Auto;
            temp_touched = true;
        }
        else if (!strcmp(uuid, HAP_CHAR_UUID_HEATING_THRESHOLD_TEMPERATURE))
        {
            self->m_heat_th = w->val.f;
            temp_touched    = true;
        }
        else if (!strcmp(uuid, HAP_CHAR_UUID_COOLING_THRESHOLD_TEMPERATURE))
        {
            self->m_cool_th = w->val.f;
            temp_touched    = true;
        }
        else if (!strcmp(uuid, HAP_CHAR_UUID_ROTATION_SPEED))
        {
            s.fan = (uint8_t)lroundf(w->val.f / 20.0f);
        }
        else if (!strcmp(uuid, HAP_CHAR_UUID_SWING_MODE))
        {
            s.swing = w->val.u != 0;
        }
        else
        {
            *(w->status) = HAP_STATUS_RES_ABSENT;
            continue;
        }
        hap_char_update_val(w->hc, &(w->val));
        *(w->status) = HAP_STATUS_SUCCESS;
    }

    if (temp_touched)
    {
        if (s.mode == AcMode::Heat)
            s.temp = (uint8_t)lroundf(self->m_heat_th);
        else if (s.mode == AcMode::Cool)
            s.temp = (uint8_t)lroundf(self->m_cool_th);
        else if (s.mode == AcMode::Auto)
            s.temp = (uint8_t)lroundf((self->m_heat_th + self->m_cool_th) / 2);
    }

    ESP_LOGI(TAG, "HomeKit write: %s %s %dC fan %d swing %d", s.power ? "on" : "off", acModeName(s.mode), s.temp,
             s.fan, s.swing);
    self->m_hp.update([&](AcState &st) { st = s; }, HeatPump::Source::HomeKit);
    return HAP_SUCCESS;
}

int HapHeatPump::fanWriteCb(hap_write_data_t write_data[], int count, void *serv_priv, void *write_priv)
{
    HapHeatPump *self = static_cast<HapHeatPump *>(serv_priv);
    AcState      s    = self->m_hp.state();
    int          want_auto = -1; // target fan state written: 1 auto, 0 manual
    int          speed     = 0;  // manual speed written (1..AC_FAN_MAX)

    for (int i = 0; i < count; i++)
    {
        hap_write_data_t *w    = &write_data[i];
        const char       *uuid = hap_char_get_type_uuid(w->hc);

        if (!strcmp(uuid, HAP_CHAR_UUID_ACTIVE))
            s.power = w->val.u != 0;
        else if (!strcmp(uuid, HAP_CHAR_UUID_TARGET_FAN_STATE))
            want_auto = w->val.u ? 1 : 0;
        else if (!strcmp(uuid, HAP_CHAR_UUID_ROTATION_SPEED))
        {
            // 0 % comes with Active = 0 when the slider is dragged to the bottom: keep the speed
            long sp = lroundf(w->val.f / 20.0f);
            if (sp > 0)
                speed = sp > AC_FAN_MAX ? AC_FAN_MAX : (int)sp;
        }
        else if (!strcmp(uuid, HAP_CHAR_UUID_SWING_MODE))
            s.swing = w->val.u != 0;
        else
        {
            *(w->status) = HAP_STATUS_RES_ABSENT;
            continue;
        }
        hap_char_update_val(w->hc, &(w->val));
        *(w->status) = HAP_STATUS_SUCCESS;
    }

    if (want_auto == 1)
        s.fan = AC_FAN_AUTO;
    else if (speed)
        s.fan = (uint8_t)speed; // moving the slider means manual
    else if (want_auto == 0 && s.fan == AC_FAN_AUTO)
        s.fan = self->m_last_speed;

    ESP_LOGI(TAG, "HomeKit fan write: %s fan %d swing %d", s.power ? "on" : "off", s.fan, s.swing);
    self->m_hp.update([&](AcState &st) { st = s; }, HeatPump::Source::HomeKit);
    // A speed slider write implies manual, and auto drops the speed: show what was applied
    self->push(self->m_hp.state());
    return HAP_SUCCESS;
}
