#include "S21Port.h"

#include <string.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const char *TAG = "S21";

static constexpr int      BAUD          = 2400;
static constexpr int      RX_BUF_SIZE   = 256; // must be larger than the hardware FIFO
static constexpr uint32_t GAP_MS        = 30;  // quiet time between transactions

bool S21Port::init(uart_port_t uart, gpio_num_t tx, gpio_num_t rx, bool invert)
{
    m_uart = uart;

    uart_config_t cfg = {};
    cfg.baud_rate     = BAUD;
    cfg.data_bits     = UART_DATA_8_BITS;
    cfg.parity        = UART_PARITY_EVEN;
    cfg.stop_bits     = UART_STOP_BITS_2;
    cfg.flow_ctrl     = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk    = UART_SCLK_DEFAULT;

    esp_err_t err = uart_driver_install(m_uart, RX_BUF_SIZE, 0, 0, nullptr, 0);
    if (err == ESP_OK)
        err = uart_param_config(m_uart, &cfg);
    if (err == ESP_OK)
        err = uart_set_pin(m_uart, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK && invert)
        err = uart_set_line_inverse(m_uart, UART_SIGNAL_TXD_INV | UART_SIGNAL_RXD_INV);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "UART init failed: %s", esp_err_to_name(err));
        return false;
    }
    m_ready = true;
    ESP_LOGI(TAG, "S21 port ready: UART%d, TX GPIO%d, RX GPIO%d%s", (int)m_uart, tx, rx, invert ? ", inverted" : "");
    return true;
}

S21Port::Result S21Port::command(const char *code, const uint8_t *payload, size_t len)
{
    return transact(code, payload, len, nullptr, nullptr);
}

S21Port::Result S21Port::query(const char *code, uint8_t *reply, size_t *reply_len)
{
    return transact(code, nullptr, 0, reply, reply_len);
}

const char *S21Port::resultName(Result r)
{
    switch (r)
    {
        case Result::Ok:       return "ok";
        case Result::Nak:      return "NAK";
        case Result::Timeout:  return "no reply";
        case Result::BadReply: return "bad reply";
    }
    return "?";
}

bool S21Port::readByte(uint8_t &b, int64_t deadline_us)
{
    int64_t left_us = deadline_us - esp_timer_get_time();
    if (left_us <= 0)
        return false;
    TickType_t ticks = pdMS_TO_TICKS((left_us + 999) / 1000);
    return uart_read_bytes(m_uart, &b, 1, ticks ? ticks : 1) == 1;
}

S21Port::Result S21Port::transact(const char *code, const uint8_t *payload, size_t len, uint8_t *reply,
                                  size_t *reply_len)
{
    if (!m_ready)
        return Result::Timeout;

    uint8_t body[s21::MAX_BODY];
    size_t  code_len = strlen(code);
    if (code_len + len > sizeof(body))
        return Result::BadReply;
    memcpy(body, code, code_len);
    if (len)
        memcpy(body + code_len, payload, len);

    uint8_t frame[s21::MAX_FRAME];
    size_t  n = s21::buildFrame(body, code_len + len, frame);
    if (!n)
        return Result::BadReply;

    vTaskDelay(pdMS_TO_TICKS(GAP_MS));
    uart_flush_input(m_uart);
    uart_write_bytes(m_uart, frame, n);
    uart_wait_tx_done(m_uart, pdMS_TO_TICKS(200));

    // ACK or NAK first; anything else is line noise
    int64_t deadline = esp_timer_get_time() + (int64_t)TIMEOUT_MS * 1000;
    uint8_t b        = 0;
    while (true)
    {
        if (!readByte(b, deadline))
            return Result::Timeout;
        if (b == s21::ACK)
            break;
        if (b == s21::NAK)
            return Result::Nak;
    }
    if (!reply)
        return Result::Ok;

    // Then the reply frame, STX .. ETX
    uint8_t rx[s21::MAX_FRAME];
    size_t  rn = 0;
    deadline   = esp_timer_get_time() + (int64_t)TIMEOUT_MS * 1000;
    while (true)
    {
        if (!readByte(b, deadline))
            return Result::Timeout;
        if (rn == 0 && b != s21::STX)
            continue;
        if (rn == sizeof(rx))
            return Result::BadReply;
        rx[rn++] = b;
        if (b == s21::ETX)
            break;
    }

    const uint8_t *rbody = nullptr;
    size_t         rlen  = 0;
    if (!s21::parseFrame(rx, rn, &rbody, &rlen))
    {
        ESP_LOGD(TAG, "%s: bad reply frame (%u bytes)", code, (unsigned)rn);
        return Result::BadReply;
    }
    const uint8_t ack = s21::ACK;
    uart_write_bytes(m_uart, &ack, 1);
    uart_wait_tx_done(m_uart, pdMS_TO_TICKS(50));

    memcpy(reply, rbody, rlen);
    *reply_len = rlen;
    return Result::Ok;
}
