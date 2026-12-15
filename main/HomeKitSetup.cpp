#include "HomeKitSetup.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_random.h>
#include <nvs.h>

static const char *TAG    = "HomeKitSetup";
static const char *NVS_NS = "hksetup";

namespace hksetup
{
namespace
{
// Apple does not allow these
bool tooSimple(uint32_t code)
{
    return code % 11111111 == 0 || code == 12345678 || code == 87654321;
}

bool codeValid(const char *s)
{
    if (strlen(s) != 10 || s[3] != '-' || s[6] != '-')
        return false;
    uint32_t code = 0;
    for (int i = 0; i < 10; i++)
    {
        if (i == 3 || i == 6)
            continue;
        if (s[i] < '0' || s[i] > '9')
            return false;
        code = code * 10 + (s[i] - '0');
    }
    return !tooSimple(code);
}

bool idValid(const char *s)
{
    if (strlen(s) != 4)
        return false;
    for (; *s; s++)
        if (!(*s >= '0' && *s <= '9') && !(*s >= 'A' && *s <= 'Z'))
            return false;
    return true;
}
} // namespace

bool load(char code[CODE_LEN], char id[ID_LEN])
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return false;

    size_t code_len = CODE_LEN, id_len = ID_LEN;
    bool   ok = nvs_get_str(h, "code", code, &code_len) == ESP_OK && codeValid(code) &&
              nvs_get_str(h, "id", id, &id_len) == ESP_OK && idValid(id);
    if (!ok)
    {
        uint32_t n;
        do
            n = esp_random();
        while (n >= 4200000000u || tooSimple(n % 100000000)); // every code equally likely
        n %= 100000000;
        snprintf(code, CODE_LEN, "%03u-%02u-%03u", (unsigned)(n / 100000), (unsigned)(n / 1000 % 100),
                 (unsigned)(n % 1000));

        static const char CHARS[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        for (int i = 0; i < 4; i++)
            id[i] = CHARS[esp_random() % 36];
        id[4] = '\0';

        ok = nvs_set_str(h, "code", code) == ESP_OK && nvs_set_str(h, "id", id) == ESP_OK && nvs_commit(h) == ESP_OK;
        if (ok)
            ESP_LOGI(TAG, "New HomeKit setup code made for this device");
    }
    nvs_close(h);
    return ok;
}
} // namespace hksetup
