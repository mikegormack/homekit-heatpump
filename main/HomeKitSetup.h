#pragma once

#include <stddef.h>

// Per-device HomeKit setup code ("123-45-678") and setup ID ("A1B2"), as on the thermostat: made up once from the
// hardware RNG and kept in NVS namespace "hksetup", so every controller has its own until a factory reset (which
// erases NVS). Codes Apple doesn't allow (all one digit, 12345678, 87654321) are never chosen.
namespace hksetup
{
constexpr size_t CODE_LEN = 11; // "123-45-678" + NUL
constexpr size_t ID_LEN   = 5;  // "A1B2" + NUL

// Loads the saved code and ID, or makes up and saves new ones. False if NVS can't be used.
bool load(char code[CODE_LEN], char id[ID_LEN]);
} // namespace hksetup
