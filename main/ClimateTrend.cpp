
#include "ClimateTrend.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <esp_log.h>
#include <nvs_flash.h>
#include <nvs.h>

static const char *TAG     = "ClimateTrend";
static const char *NVS_NS  = "ctrend";
static const char *NVS_KEY = "data";

ClimateTrend::ClimateTrend()
    : m_mutex(xSemaphoreCreateMutex())
{
    memset(&m_store, 0, sizeof(m_store));
}

ClimateTrend::~ClimateTrend()
{
    stop();
    if (m_mutex)
        vSemaphoreDelete(m_mutex);
}

void ClimateTrend::load()
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return;

    size_t    sz  = sizeof(m_store);
    esp_err_t err = nvs_get_blob(h, NVS_KEY, &m_store, &sz);
    nvs_close(h);

    if (err != ESP_OK || sz != sizeof(m_store))
    {
        ESP_LOGW(TAG, "No saved trend data or size mismatch, starting fresh");
        memset(&m_store, 0, sizeof(m_store));
    }
    else
    {
        ESP_LOGI(TAG, "Loaded %d trend entries", (int)m_store.count);
    }
}

void ClimateTrend::save()
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
    {
        ESP_LOGW(TAG, "Failed to open NVS for write");
        return;
    }
    esp_err_t err = nvs_set_blob(h, NVS_KEY, &m_store, sizeof(m_store));
    if (err == ESP_OK)
        nvs_commit(h);
    else
        ESP_LOGW(TAG, "nvs_set_blob failed: %d", err);
    nvs_close(h);
}

void ClimateTrend::sample()
{
    if (!m_fn)
        return;

    // Skip until SNTP has synced (year >= 2020)
    uint32_t ts = (uint32_t)time(nullptr);
    if (ts < 1577836800u)
        return;

    Sample smp = m_fn();
    Entry  e   = {};
    e.ts       = ts;
    e.temp10   = smp.has_temp ? (int16_t)(smp.temp_c * 10.0f + (smp.temp_c >= 0 ? 0.5f : -0.5f)) : TEMP_NONE;
    e.rh       = smp.has_hum ? (uint8_t)(smp.rh_pct + 0.5f) : RH_NONE;
    e.ctl      = (uint8_t)((smp.power ? 0x80 : 0) | (smp.mode & 0x07));
    e.setpoint = smp.setpoint;

    xSemaphoreTake(m_mutex, portMAX_DELAY);

    int idx;
    if (m_store.count < MAX_ENTRIES)
    {
        idx = (m_store.head + m_store.count) % MAX_ENTRIES;
        m_store.count++;
    }
    else
    {
        idx          = m_store.head;
        m_store.head = (m_store.head + 1) % MAX_ENTRIES;
    }
    m_store.entries[idx] = e;

    if (++m_since_save >= SAVE_EVERY_N)
    {
        m_since_save = 0;
        save();
    }

    xSemaphoreGive(m_mutex);
    ESP_LOGI(TAG, "Trend sample: temp=%d rh=%d ctl=%02x sp=%d", e.temp10, e.rh, e.ctl, e.setpoint);
}

void ClimateTrend::timer_cb(void *arg)
{
    static_cast<ClimateTrend *>(arg)->sample();
}

void ClimateTrend::start(SampleFn fn, int interval_s)
{
    m_fn = fn;

    esp_timer_create_args_t args = {
        .callback              = timer_cb,
        .arg                   = this,
        .dispatch_method       = ESP_TIMER_TASK,
        .name                  = "ctrend",
        .skip_unhandled_events = true,
    };
    esp_timer_create(&args, &m_timer);
    esp_timer_start_periodic(m_timer, (uint64_t)interval_s * 1000000ULL);
    ESP_LOGI(TAG, "Trend sampling started, interval=%ds", interval_s);
}

void ClimateTrend::stop()
{
    if (m_timer)
    {
        esp_timer_stop(m_timer);
        esp_timer_delete(m_timer);
        m_timer = nullptr;
    }
}

void ClimateTrend::clear()
{
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    memset(&m_store, 0, sizeof(m_store));
    m_since_save = 0;
    save();
    xSemaphoreGive(m_mutex);
    ESP_LOGI(TAG, "Trend log cleared");
}

bool ClimateTrend::streamJson(const EmitFn &emit)
{
    // Copy under the lock, then format without holding it so sampling isn't blocked by a slow client
    Store *copy = (Store *)malloc(sizeof(Store));
    if (!copy)
        return false;
    xSemaphoreTake(m_mutex, portMAX_DELAY);
    memcpy(copy, &m_store, sizeof(Store));
    xSemaphoreGive(m_mutex);

    char buf[1024];
    int  n  = 0;
    bool ok = true;
    buf[n++] = '[';

    // Oldest first (chronological) for charting.
    // t = room temp in 0.1 C, h = humidity %, either left out when there's no reading
    for (int i = 0; i < copy->count && ok; i++)
    {
        const Entry &e = copy->entries[(copy->head + i) % MAX_ENTRIES];
        char         item[96];
        int w = snprintf(item, sizeof(item), "%s{\"ts\":%lu,\"p\":%d,\"m\":%d,\"sp\":%d", i ? "," : "",
                         (unsigned long)e.ts, (e.ctl >> 7) & 1, e.ctl & 0x07, (int)e.setpoint);
        if (e.temp10 != TEMP_NONE)
            w += snprintf(item + w, sizeof(item) - w, ",\"t\":%d", (int)e.temp10);
        if (e.rh != RH_NONE)
            w += snprintf(item + w, sizeof(item) - w, ",\"h\":%d", (int)e.rh);
        w += snprintf(item + w, sizeof(item) - w, "}");

        if (n + w >= (int)sizeof(buf))
        {
            ok = emit(buf, n);
            n  = 0;
        }
        memcpy(buf + n, item, w);
        n += w;
    }
    buf[n++] = ']';
    if (ok)
        ok = emit(buf, n);

    free(copy);
    return ok;
}
