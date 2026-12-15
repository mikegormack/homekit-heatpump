#include "IrTransceiver.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <soc/soc_caps.h>

static const char *TAG = "IrTransceiver";

static constexpr uint32_t RMT_RES_HZ   = 1000000; // 1 tick = 1 us
static constexpr uint16_t MAX_DURATION = 32767;   // 15-bit RMT duration field

bool IrTransceiver::init(gpio_num_t tx_pin, gpio_num_t rx_pin, uint32_t carrier_hz)
{
    m_tx_lock  = xSemaphoreCreateMutex();
    m_rx_queue = xQueueCreate(4, sizeof(rmt_rx_done_event_data_t));

    // TX first and on its own: a receiver problem must not stop us sending
    rmt_tx_channel_config_t tx_cfg = {};
    tx_cfg.gpio_num                = tx_pin;
    tx_cfg.clk_src                 = RMT_CLK_SRC_DEFAULT;
    tx_cfg.resolution_hz           = RMT_RES_HZ;
    tx_cfg.mem_block_symbols       = 2 * SOC_RMT_MEM_WORDS_PER_CHANNEL; // refilled as it sends
    tx_cfg.trans_queue_depth       = 2;
    esp_err_t err                  = rmt_new_tx_channel(&tx_cfg, &m_tx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "TX channel init failed: %s", esp_err_to_name(err));
        m_tx = nullptr;
        return false;
    }

    rmt_carrier_config_t carrier = {};
    carrier.frequency_hz         = carrier_hz;
    carrier.duty_cycle           = 0.33f;
    rmt_apply_carrier(m_tx, &carrier);

    rmt_copy_encoder_config_t enc_cfg = {};
    rmt_new_copy_encoder(&enc_cfg, &m_copy_enc);
    rmt_enable(m_tx);

    // RX: the hardware block is small (the ESP32-S3 has 48 symbols per block, at most 4 blocks per RX channel), and
    // the driver copies it out in halves into m_rx_buf as a burst comes in, so a burst can be up to RX_MAX_SYMBOLS.
    rmt_rx_channel_config_t rx_cfg = {};
    rx_cfg.gpio_num                = rx_pin;
    rx_cfg.clk_src                 = RMT_CLK_SRC_DEFAULT;
    rx_cfg.resolution_hz           = RMT_RES_HZ;
#if SOC_RMT_SUPPORT_RX_PINGPONG
    rx_cfg.mem_block_symbols = 2 * SOC_RMT_MEM_WORDS_PER_CHANNEL;
#else
    rx_cfg.mem_block_symbols = RX_MAX_SYMBOLS; // no ping-pong: the whole burst must fit in hardware memory
#endif
    rx_cfg.flags.invert_in = 1; // receiver modules are active low; make marks level 1
    err                    = rmt_new_rx_channel(&rx_cfg, &m_rx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "RX channel init failed: %s (sending still works)", esp_err_to_name(err));
        m_rx = nullptr;
        ESP_LOGI(TAG, "IR ready: TX GPIO%d (no RX), %lu Hz", tx_pin, (unsigned long)carrier_hz);
        return true;
    }

    rmt_rx_event_callbacks_t cbs = {};
    cbs.on_recv_done             = rxDoneIsr;
    rmt_rx_register_event_callbacks(m_rx, &cbs, this);
    rmt_enable(m_rx);

    xTaskCreate(rxTask, "ir_rx", 4096, this, 5, nullptr);
    if (!startReceive())
        ESP_LOGE(TAG, "IR receive not started (sending still works)");

    ESP_LOGI(TAG, "IR ready: TX GPIO%d, RX GPIO%d, %lu Hz", tx_pin, rx_pin, (unsigned long)carrier_hz);
    return true;
}

bool IrTransceiver::startReceive()
{
    rmt_receive_config_t cfg = {};
    cfg.signal_range_min_ns  = 1000;                  // glitch filter
    cfg.signal_range_max_ns  = RX_IDLE_US * 1000ULL; // longer gap ends the capture
    esp_err_t err            = rmt_receive(m_rx, m_rx_buf[m_rx_idx], sizeof(m_rx_buf[0]), &cfg);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "rmt_receive failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

bool IrTransceiver::rxDoneIsr(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *ed, void *ctx)
{
    IrTransceiver *self  = static_cast<IrTransceiver *>(ctx);
    BaseType_t     woken = pdFALSE;
    xQueueSendFromISR(self->m_rx_queue, ed, &woken);
    return woken == pdTRUE;
}

void IrTransceiver::rxTask(void *arg)
{
    IrTransceiver           *self = static_cast<IrTransceiver *>(arg);
    rmt_rx_done_event_data_t ed;
    std::vector<IrPulse>     pulses;
    pulses.reserve(RX_MAX_SYMBOLS);

    while (true)
    {
        if (xQueueReceive(self->m_rx_queue, &ed, portMAX_DELAY) != pdTRUE)
            continue;

        // Re-arm into the other buffer straight away: Daikin sections are only ~29 ms apart
        self->m_rx_idx ^= 1;
        self->startReceive();

        if (esp_timer_get_time() < self->m_rx_mute_us)
            continue; // our own transmission bouncing back

        // Flatten level runs into mark/space pairs
        pulses.clear();
        uint32_t mark = 0, space = 0;
        auto     run  = [&](uint32_t dur, uint32_t level)
        {
            if (dur == 0)
                return;
            if (level)
            {
                if (space)
                {
                    pulses.push_back({(uint16_t)(mark > 0xFFFF ? 0xFFFF : mark), (uint16_t)(space > 0xFFFF ? 0xFFFF : space)});
                    mark  = 0;
                    space = 0;
                }
                mark += dur;
            }
            else if (mark)
            {
                space += dur;
            }
        };
        for (size_t i = 0; i < ed.num_symbols; i++)
        {
            const rmt_symbol_word_t &s = ed.received_symbols[i];
            run(s.duration0, s.level0);
            run(s.duration1, s.level1);
        }
        if (mark)
            pulses.push_back({(uint16_t)(mark > 0xFFFF ? 0xFFFF : mark), 0xFFFF}); // capture ended in idle

        if (pulses.size() < 8)
            continue; // noise, or the Daikin leader

        ESP_LOGD(TAG, "RX burst: %u pulses", (unsigned)pulses.size());
        if (self->m_rx_fn)
            self->m_rx_fn(pulses.data(), pulses.size());
    }
}

bool IrTransceiver::send(const std::vector<IrPulse> &pulses)
{
    if (!m_tx || pulses.empty())
        return false;

    std::vector<rmt_symbol_word_t> syms(pulses.size());
    uint64_t                       total_us = 0;
    for (size_t i = 0; i < pulses.size(); i++)
    {
        uint16_t mark  = pulses[i].mark > MAX_DURATION ? MAX_DURATION : pulses[i].mark;
        uint16_t space = pulses[i].space > MAX_DURATION ? MAX_DURATION : pulses[i].space;
        if (space == 0)
            space = 1; // a zero duration would end the transmission early
        syms[i].duration0 = mark;
        syms[i].level0    = 1;
        syms[i].duration1 = space;
        syms[i].level1    = 0;
        total_us += mark + space;
    }

    xSemaphoreTake(m_tx_lock, portMAX_DELAY);
    m_rx_mute_us = esp_timer_get_time() + (int64_t)total_us + 200000;

    rmt_transmit_config_t cfg = {};
    cfg.loop_count            = 0;
    esp_err_t err             = rmt_transmit(m_tx, m_copy_enc, syms.data(), syms.size() * sizeof(rmt_symbol_word_t), &cfg);
    if (err == ESP_OK)
        err = rmt_tx_wait_all_done(m_tx, 2000);

    // Keep RX muted until the receiver's idle timeout has closed any capture of our own signal
    m_rx_mute_us = esp_timer_get_time() + RX_IDLE_US + 100000;
    xSemaphoreGive(m_tx_lock);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "IR transmit failed: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "IR sent: %u pulses, %llu ms", (unsigned)pulses.size(), (unsigned long long)(total_us / 1000));
    return true;
}
