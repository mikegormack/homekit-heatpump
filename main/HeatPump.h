#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <AcProtocol.h>
#include <IrTransceiver.h>
#include <S21Port.h>

#include "EventLog.h"

// Owns the heat pump state and talks to the unit over one of two connections:
//  - IR: changes from HomeKit or the web are sent once they settle; frames from the original remote update the
//    state without sending anything back. There's no feedback, so the state is our best guess.
//  - S21 (Daikin wired port): changes are written with D1/D5 once they settle, and the unit is polled every few
//    seconds, so changes made at the unit (including from its own remote) show up here too.
class HeatPump
{
public:
    enum class Source : uint8_t
    {
        System  = 0,
        HomeKit = 1,
        Web     = 2,
        Remote  = 3, // original remote, seen by our IR receiver
        Unit    = 4, // read back from the unit over S21
    };
    enum class Link : uint8_t
    {
        Ir  = 0,
        S21 = 1,
    };
    using Listener = std::function<void(const AcState &state, Source src)>;

    struct RxInfo
    {
        uint32_t    ts      = 0;     // unix time of the last capture
        bool        decoded = false; // matched the configured brand
        size_t      pulses  = 0;
        std::string hex;             // bytes of the last frame, for checking against the remote
    };

    // What the unit reports over S21
    struct UnitInfo
    {
        bool        online    = false;
        uint32_t    last_seen = 0;  // unix time of the last good reply
        int         version   = -1; // protocol version x100, -1 if unknown
        char        model[5]  = ""; // model code from FC
        bool        has_inside = false, has_outside = false, has_humidity = false, has_compressor = false;
        float       inside = 0, outside = 0; // C
        uint8_t     humidity   = 0;          // %
        uint16_t    compressor = 0;          // Hz
        uint32_t    errors     = 0;          // failed transactions since boot
        std::string raw;                     // last G1 and G5 payloads in hex, for debugging
    };

    static constexpr uint32_t SEND_SETTLE_MS = 400;
    static constexpr uint32_t S21_POLL_MS    = 2000;

    // Load settings and state. Call once, after NVS is up and before any listener is added.
    void init(EventLog *log);
    // Start talking to the unit. Call one of these after all listeners are added.
    void startIr(IrTransceiver *ir);
    void startS21(S21Port *port);

    Link              link() const { return m_link; } // connection in use (changes apply after a reboot)
    Link              savedLink() const { return m_saved_link; }
    bool              setLink(Link link);              // saved; takes effect after a reboot. True if it changed
    AcBrand           brand() const { return m_brand; } // IR brand setting
    const AcProtocol &protocol() const { return *m_proto; }
    bool              setBrand(AcBrand brand); // saved; HomeKit limits change after a reboot. True if it changed

    AcState state();
    // Apply `fn` to a copy of the state. If anything changed, listeners run and a send is queued.
    void    update(const std::function<void(AcState &)> &fn, Source src);
    void    resend(); // send the current state again (e.g. the unit missed a command)

    void     addListener(Listener l) { m_listeners.push_back(l); }
    RxInfo   lastRx();
    UnitInfo unitInfo();

    static const char *linkName(Link link) { return link == Link::S21 ? "S21" : "IR"; }

private:
    IrTransceiver              *m_ir    = nullptr;
    S21Port                    *m_s21   = nullptr;
    EventLog                   *m_log   = nullptr;
    Link                        m_link  = Link::Ir;
    Link                        m_saved_link = Link::Ir;
    AcBrand                     m_brand = AcBrand::Toshiba;
    std::unique_ptr<AcProtocol> m_proto;
    SemaphoreHandle_t           m_mutex = nullptr;
    TaskHandle_t                m_task  = nullptr;
    AcState                     m_state;
    AcState                     m_sent;           // what the unit is believed to have
    bool                        m_force = false;  // send even if unchanged
    Source                      m_pending_src = Source::System;
    RxInfo                      m_rx;
    std::vector<Listener>       m_listeners;

    // S21 bookkeeping (task only, except m_unit and m_g5 which are read under the mutex)
    UnitInfo m_unit;
    uint8_t  m_g5[4]      = {};
    bool     m_have_g5    = false;
    int      m_misses     = 0;
    bool     m_lost_logged = false;
    int      m_sensor_idx = 0;
    uint8_t  m_sensor_naks[4] = {};

    void        load();
    void        save();
    void        notify(const AcState &s, Source src);
    void        onIrBurst(const IrPulse *p, size_t n);
    void        clamp(AcState &s) const;
    static void task(void *arg);
    void        run();
    void        sendPending();
    bool        irSend(const AcState &now, AcState prev, bool force);
    bool        s21Send(const AcState &now, const AcState &prev, bool force);
    bool        s21Command(const char *code, const uint8_t p[4]);
    S21Port::Result s21Query(const char *code, const char *reply_code, uint8_t *payload, size_t *len);
    void        s21Poll();
    void        s21Identify();
    void        s21PollSensor();
};
