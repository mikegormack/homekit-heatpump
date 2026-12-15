#pragma once

#include <stddef.h>
#include <stdint.h>

#include <AcState.h>

// Daikin S21 serial protocol: framing and payload coding. Plain C++ so it can be host-tested (see test/).
//
// A frame is STX, a two-character code ("F1", "G1", "D1", "RH", ...), an optional payload (usually 4 bytes),
// a checksum and ETX. The receiver answers each frame with ACK or NAK. F*/R* polls get a G*/S* reply frame,
// which the controller ACKs; D* writes only get the ACK.
//
// Written from the protocol notes in the Faikout project's S21 wiki page (protocol facts only, no code).
namespace s21
{
constexpr uint8_t STX = 0x02;
constexpr uint8_t ETX = 0x03;
constexpr uint8_t ACK = 0x06;
constexpr uint8_t NAK = 0x15;

constexpr size_t MAX_BODY  = 40;           // code + payload
constexpr size_t MAX_FRAME = MAX_BODY + 3; // + STX, checksum, ETX

// Sum of the code and payload bytes. Values that would look like control bytes (STX, ETX, ACK, NAK) are sent
// with 2 added, so ETX becomes ENQ and a frame never contains a stray ETX.
uint8_t checksum(const uint8_t *body, size_t len);

// Build STX + body + checksum + ETX into `out` (at least len + 3 bytes). Returns the frame length, 0 if too long.
size_t buildFrame(const uint8_t *body, size_t len, uint8_t *out);

// Check a received STX..ETX frame. On success `*body` points at the code + payload and `*len` is its length.
bool parseFrame(const uint8_t *frame, size_t n, const uint8_t **body, size_t *len);

// D1 / G1: power, mode, set point, fan. Set point is '@' = 18.0 C in 0.5 C steps; dry and fan send '@'.
void encodeD1(const AcState &s, uint8_t out[4]);
// Updates power, mode, fan and (in auto/heat/cool) the set point, rounded to whole degrees. False if unrecognised.
bool decodeG1(const uint8_t p[4], AcState &s);

// D5 / G5: swing. AcState only has vertical swing, so horizontal swing and the humidity setting are copied from
// the last G5 reply (`last_g5`, or nullptr if none yet).
void encodeD5(bool vswing, const uint8_t *last_g5, uint8_t out[4]);
bool decodeG5(const uint8_t p[4], bool &vswing);

// Reversed decimal with an optional trailing sign, as used by the S* sensor replies: "562+" = +265.
bool decodeReversed(const uint8_t *p, size_t n, int &value);

// Protocol version x100 (2.0 = 200, 3.20 = 320) from the G8 reply (legacy) or GY00 reply (version 3 and later).
// Returns -1 if the payload isn't recognised.
int versionFromG8(const uint8_t p[4]);
int versionFromGY00(const uint8_t p[4]);
} // namespace s21
