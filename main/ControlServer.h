#pragma once

#include <esp_http_server.h>
#include <functional>
#include <string>

#include "ClimateTrend.h"
#include "EventLog.h"
#include "HeatPump.h"

// Web page at /control and its JSON API, registered on the shared httpd.
//
//   GET  /api/status              state, room conditions, device info, last IR capture, "unit" (S21 readings)
//   POST /api/control             {"power","mode","temp","fan","swing"} any subset, or {"resend":true}
//   GET  /api/config              device name ("" = default), connection, IR brand, timezone and their options
//   POST /api/config              {"name":"...","link":"ir"|"s21","brand":"toshiba"|"daikin","tz":idx}, any subset;
//                                 {"reboot":true} back when a change only applies after a reboot
//   GET  /api/trend               [{ts,p,m,sp,t?,h?},...] oldest first
//   POST /api/trend/clear
//   GET  /api/log                 [{ts,ch,type,val},...] newest first
//   POST /api/log/clear
//   GET  /api/pairing             {"paired","open"} and, only while unpaired, {"code","qr":[rows of 0/1]}
//   POST /api/action/{reboot,wifi_reset,pairing_reset,factory_reset,pairing_open}
class ControlServer
{
public:
    struct Room
    {
        bool  has_temp;
        float temp_c;
        bool  has_hum;
        float rh_pct;
        bool  mock;
    };

    struct Pairing
    {
        bool        paired = false;
        bool        open   = false; // pairing window open (it closes after a while; pairing_open reopens it)
        std::string code;           // setup code, filled only while unpaired
        std::string uri;            // X-HM:// setup payload for the QR, likewise
    };

    HeatPump     *heatpump = nullptr;
    EventLog     *log      = nullptr;
    ClimateTrend *trend    = nullptr;

    std::function<Room()>                    room;
    std::function<void(char *ip, size_t len)> ip_addr;
    std::function<bool()>                    hap_paired;
    std::function<Pairing()>                 pairing;
    std::function<void()>                    do_reboot, do_wifi_reset, do_pairing_reset, do_factory_reset;
    std::function<void()>                    do_pairing_open;

    void start(httpd_handle_t server);

private:
    httpd_handle_t m_server = nullptr;

    static esp_err_t page_handler(httpd_req_t *req);
    static esp_err_t status_handler(httpd_req_t *req);
    static esp_err_t control_handler(httpd_req_t *req);
    static esp_err_t config_get_handler(httpd_req_t *req);
    static esp_err_t config_set_handler(httpd_req_t *req);
    static esp_err_t trend_handler(httpd_req_t *req);
    static esp_err_t trend_clear_handler(httpd_req_t *req);
    static esp_err_t log_handler(httpd_req_t *req);
    static esp_err_t log_clear_handler(httpd_req_t *req);
    static esp_err_t pairing_handler(httpd_req_t *req);
    static esp_err_t action_handler(httpd_req_t *req);
};
