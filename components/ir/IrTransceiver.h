#pragma once

#include <functional>
#include <vector>

#include <driver/gpio.h>
#include <driver/rmt_rx.h>
#include <driver/rmt_tx.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include "AcState.h"

// IR send and receive on the RMT peripheral (1 us resolution).
// Received bursts are split at gaps longer than 12 ms and handed to the RX callback on the IR task.
class IrTransceiver
{
public:
    using RxFn = std::function<void(const IrPulse *pulses, size_t n)>;

    static constexpr size_t   RX_MAX_SYMBOLS = 256; // one Toshiba burst (2x74) or one Daikin section (154)
    static constexpr uint32_t RX_IDLE_US     = 12000;

    bool init(gpio_num_t tx_pin, gpio_num_t rx_pin, uint32_t carrier_hz = 38000);
    void setRxHandler(RxFn fn) { m_rx_fn = fn; }

    // Blocks until the whole sequence has been sent. Our own signal is not passed to the RX handler.
    bool send(const std::vector<IrPulse> &pulses);

private:
    rmt_channel_handle_t m_tx         = nullptr;
    rmt_channel_handle_t m_rx         = nullptr;
    rmt_encoder_handle_t m_copy_enc   = nullptr;
    QueueHandle_t        m_rx_queue   = nullptr;
    SemaphoreHandle_t    m_tx_lock    = nullptr;
    volatile int64_t     m_rx_mute_us = 0; // ignore captures that end before this time
    RxFn                 m_rx_fn;

    rmt_symbol_word_t m_rx_buf[2][RX_MAX_SYMBOLS];
    int               m_rx_idx = 0;

    bool        startReceive();
    static bool rxDoneIsr(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *ed, void *ctx);
    static void rxTask(void *arg);
};
