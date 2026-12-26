#include "DeviceName.h"

#include <nvs.h>

static constexpr const char *NVS_NS  = "storage";
static constexpr const char *NVS_KEY = "dev_name";

static constexpr size_t HOSTNAME_MAX = 32; // esp_netif's limit

static std::string s_saved, s_running;

// Bytes in the UTF-8 character at p, or 0 if it isn't a valid one
static size_t utf8Len(const char *p)
{
    const auto *b = reinterpret_cast<const unsigned char *>(p);
    if (b[0] < 0x80)
        return 1;
    size_t n = b[0] >= 0xC2 && b[0] <= 0xDF ? 2 : (b[0] & 0xF0) == 0xE0 ? 3 : b[0] >= 0xF0 && b[0] <= 0xF4 ? 4 : 0;
    for (size_t i = 1; i < n; i++)
        if ((b[i] & 0xC0) != 0x80) // also stops at the terminating NUL
            return 0;
    return n;
}

void devname::load()
{
    char         buf[MAX_LEN + 1] = "";
    size_t       len              = sizeof(buf);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK)
    {
        if (nvs_get_str(h, NVS_KEY, buf, &len) != ESP_OK)
            buf[0] = '\0';
        nvs_close(h);
    }
    s_saved = s_running = buf;
}

const std::string &devname::saved()
{
    return s_saved;
}

const std::string &devname::running()
{
    return s_running;
}

std::string devname::display()
{
    return s_saved.empty() ? DEFAULT : s_saved;
}

const char *devname::check(std::string &name)
{
    size_t first = name.find_first_not_of(' ');
    name         = first == std::string::npos ? "" : name.substr(first, name.find_last_not_of(' ') - first + 1);
    if (name.size() > MAX_LEN)
        return "name is too long";
    for (size_t i = 0; i < name.size();)
    {
        size_t n = utf8Len(name.c_str() + i);
        if (n == 0 || (unsigned char)name[i] < 0x20 || name[i] == 0x7F)
            return "name has characters that can't be used";
        i += n;
    }
    return nullptr;
}

bool devname::save(const std::string &name)
{
    if (name == s_saved)
        return true;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return false;
    bool ok = nvs_set_str(h, NVS_KEY, name.c_str()) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok)
        s_saved = name;
    return ok;
}

std::string devname::toHostname(const std::string &name)
{
    std::string out;
    for (char c : name)
    {
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out += c;
        else if ((c == ' ' || c == '-' || c == '_' || c == '.') && !out.empty() && out.back() != '-')
            out += '-';
        // anything else (apostrophes, accented letters) is left out
    }
    if (out.size() > HOSTNAME_MAX)
        out.resize(HOSTNAME_MAX);
    while (!out.empty() && out.back() == '-')
        out.pop_back();
    return out;
}
