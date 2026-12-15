#pragma once

#include <esp_http_server.h>

// Shared httpd on port 8080 (HomeKit has port 80): "/" redirects to /control, and the device log lives here.
//
//   GET  /logs                    live view of the recent console output (WebLog.h)
//   GET  /api/logs?since=N        text written after position N; the next position is in the X-Next header
//   POST /api/logs/clear
//   GET  /api/logs/crash          the previous boot's crash (reason, task, backtrace), empty if it didn't crash
class WebBase
{
public:
    void           start();
    void           stop();
    httpd_handle_t getHandle() const { return m_server; }

private:
    httpd_handle_t m_server = nullptr;

    static esp_err_t index_handler(httpd_req_t *req);
    static esp_err_t logs_page_handler(httpd_req_t *req);
    static esp_err_t logs_get_handler(httpd_req_t *req);
    static esp_err_t logs_clear_handler(httpd_req_t *req);
    static esp_err_t logs_crash_handler(httpd_req_t *req);
};
