#pragma once

#include <hap.h>

#include "HeatPump.h"

// HomeKit Heater Cooler service plus a humidity sensor (if the room sensor has one), kept in sync with HeatPump.
//
// Mapping:
//   Active                      <-> power
//   Target state Auto/Heat/Cool <-> mode (Dry and Fan modes show as Auto; set them from the web page)
//   Heating / cooling threshold <-> set point in Heat / Cool mode. In Auto the set point is their midpoint.
//   Rotation speed 0..100 (steps of 20) <-> fan: 0 = auto, 20..100 = speed 1..5
//   Swing mode                  <-> swing
//
// The Home app draws no fan speed or swing controls on a Heater Cooler, so a Fan v2 service linked to it carries
// them too (the Home app shows it as a fan with a speed slider, an Auto switch and Oscillate):
//   Active            <-> power (same as the heater cooler's)
//   Target fan state  <-> fan auto (1) / manual (0); back to manual picks the last manual speed
//   Rotation speed    <-> fan speed 1..5 as 20..100 (a write of 0 is ignored: it comes with Active = 0)
//   Swing mode        <-> swing
class HapHeatPump
{
public:
    explicit HapHeatPump(HeatPump &hp) : m_hp(hp) {}

    void addServices(hap_acc_t *acc, bool has_humidity);

    // Adds a service that comes after ours, on the same instance IDs with or without the humidity service (HomeKit
    // doesn't allow IDs to be reused for something else)
    void addServiceAfter(hap_acc_t *acc, hap_serv_t *serv);

    // Without a humidity sensor, adds the room reading as a temperature sensor instead; call after the other services.
    // The Home app hides the linked fan's controls when the heat pump and fan are all the accessory has.
    void addTempSensorIfNoHumidity(hap_acc_t *acc);

    // Call after hap_start(): makes controllers read the services again if humidity came or went since the last boot
    void announceServiceChange();

    // Room reading from the sensor (call periodically); updates current temperature/humidity/state
    void setRoom(bool has_temp, float temp_c, bool has_hum, float rh_pct);

private:
    HeatPump   &m_hp;
    hap_serv_t *m_hc  = nullptr; // heater cooler
    hap_serv_t *m_hum = nullptr;
    hap_serv_t *m_temp = nullptr; // only without m_hum
    hap_serv_t *m_fan = nullptr; // linked fan: speed, auto, swing
    uint8_t     m_last_speed = 3; // last manual fan speed, shown while the fan is on auto
    float       m_room_temp  = 20.0f;
    bool        m_has_temp   = false;
    float       m_heat_th    = 20.0f;
    float       m_cool_th    = 24.0f;

    void           push(const AcState &s); // state -> characteristics
    uint8_t        currentState(const AcState &s) const;
    float          fanSpeedPct(const AcState &s) const;
    static void    setChar(hap_serv_t *serv, const char *uuid, hap_val_t v);
    static int     writeCb(hap_write_data_t write_data[], int count, void *serv_priv, void *write_priv);
    static int     fanWriteCb(hap_write_data_t write_data[], int count, void *serv_priv, void *write_priv);
};
