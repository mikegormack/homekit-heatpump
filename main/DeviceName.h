#pragma once

#include <string>

// The user's name for this device ("Lounge Heat Pump"), set on the web page and kept in NVS "storage"/"dev_name" until a
// factory reset. It is the web page's title at once; HomeKit (as the name suggested when pairing) and the router (DHCP
// hostname) get it at the next boot. The Home app never sends its own name for the accessory to the device.
namespace devname
{
constexpr const char *DEFAULT = "IR Heat Pump";
constexpr size_t      MAX_LEN = 40; // bytes of UTF-8

void load(); // once at boot, after nvs_flash_init()

const std::string &saved();   // empty if the user hasn't set one
const std::string &running(); // the one this boot started with, likewise
std::string        display(); // the saved name, or the default

// Trims `name` in place. Returns what is wrong with it, or nullptr. An empty name is fine: it means the default.
const char *check(std::string &name);
bool        save(const std::string &name); // a checked name; false if NVS failed

// "Lounge Heat Pump" -> "lounge-heat-pump", at most 32 characters; empty if nothing usable is left
std::string toHostname(const std::string &name);
} // namespace devname
