#include "ClimateSensor.h"

#include <math.h>
#include <stdlib.h>
#include <time.h>

#include <esp_timer.h>

bool MockClimateSensor::read(float &temp_c, float &rh_pct)
{
    int64_t now_us = esp_timer_get_time();
    float   dt_s   = m_last_us ? (float)(now_us - m_last_us) / 1e6f : 0.0f;
    m_last_us      = now_us;

    // Outdoor-driven baseline: 16-22 C, coolest around 5 am. Uses local time once NTP has synced.
    time_t    t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    float hour    = t > 1577836800 ? lt.tm_hour + lt.tm_min / 60.0f : (float)(now_us / 3600000000LL % 24);
    float ambient = 19.0f + 3.0f * sinf((hour - 11.0f) * (float)M_PI / 12.0f);

    // Room relaxes toward the set point (~20 min) while running, toward ambient (~2 h) otherwise
    float target = ambient;
    float tau_s  = 7200.0f;
    if (m_hvac)
    {
        Hvac h = m_hvac();
        if (h.running)
        {
            target = h.setpoint;
            tau_s  = 1200.0f;
        }
    }
    if (dt_s > 0)
        m_room += (target - m_room) * (1.0f - expf(-dt_s / tau_s));

    float noise = ((rand() % 21) - 10) / 100.0f; // +/-0.1
    temp_c      = roundf((m_room + noise) * 10.0f) / 10.0f;
    rh_pct      = roundf(fminf(80.0f, fmaxf(25.0f, 55.0f - (m_room - 19.0f) * 2.5f + noise * 10.0f)));
    return true;
}
