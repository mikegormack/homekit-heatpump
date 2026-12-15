#pragma once

#include <stddef.h>
#include <stdint.h>

#include <driver/gpio.h>
#include <driver/uart.h>

#include "S21Codec.h"

// Daikin S21 port on a UART: 2400 baud, 8 data bits, even parity, 2 stop bits. One transaction at a time;
// call it from a single task.
class S21Port
{
public:
    enum class Result : uint8_t
    {
        Ok,
        Nak,      // the unit rejected the frame (unknown command, bad payload or checksum)
        Timeout,  // no ACK or no reply
        BadReply, // reply frame was corrupt or too long
    };

    static constexpr uint32_t TIMEOUT_MS = 500; // for the ACK, and again for the reply frame

    // `invert`: the board drives each line through an N-FET, which inverts it.
    bool init(uart_port_t uart, gpio_num_t tx, gpio_num_t rx, bool invert = true);

    // Send a write (D*). Succeeds once the unit ACKs.
    Result command(const char *code, const uint8_t *payload, size_t len);

    // Send a poll (F*, R*, or a longer code such as "FY00") and wait for the reply. `reply` gets the reply's code
    // and payload (e.g. "G1" + 4 bytes), at most s21::MAX_BODY bytes.
    Result query(const char *code, uint8_t *reply, size_t *reply_len);

    static const char *resultName(Result r);

private:
    uart_port_t m_uart  = UART_NUM_1;
    bool        m_ready = false;

    Result transact(const char *code, const uint8_t *payload, size_t len, uint8_t *reply, size_t *reply_len);
    bool   readByte(uint8_t &b, int64_t deadline_us);
};
