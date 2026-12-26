/*
 * IR Heat Pump - HomeKit controller for Toshiba / Daikin heat pumps over infrared or the Daikin S21 port.
 *
 * Hardware: ESP32-S3-WROOM-1, IR LED + IR receiver, S21 interface, one setup button, optional SSD1306 OLED
 * (I2C, used only if it answers). Pins in iocfg.h.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <memory>

#include <esp_app_desc.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs_flash.h>

#include <driver/i2c_master.h>
#include <driver/uart.h>

#include <hap.h>
#include <hap_apple_chars.h>
#include <hap_apple_servs.h>
#include <hap_fw_upgrade.h>

#include <app_hap_setup_payload.h>
#include <app_wifi_handler.h>

#include <Bme280Sensor.h>
#include <ClimateSensor.h>
#include <IrTransceiver.h>
#include <S21Port.h>
#include <iocfg.h>

#include "ClimateTrend.h"
#include "ControlServer.h"
#include "DeviceName.h"
#include "EventLog.h"
#include "HapHeatPump.h"
#include "HeatPump.h"
#include "HomeKitSetup.h"
#include "OtaServer.h"
#include "ResetButton.h"
#include "StatusDisplay.h"
#include "StatusLed.h"
#include "Timezones.h"
#include "WebBase.h"
#include "WebLog.h"

/* Required for server verification during OTA, PEM format as string */
char server_cert[] = {};

static const char *TAG = "IR Heat Pump";

#define MAIN_TASK_PRIORITY  1
#define MAIN_TASK_STACKSIZE (6 * 1024)
#define MAIN_TASK_NAME      "hap_heatpump"

static constexpr uint32_t ROOM_POLL_MS = 10000;

static EventLog      s_event_log;
static ClimateTrend  s_trend;
static IrTransceiver s_ir;
static S21Port       s_s21;
static HeatPump      s_heatpump;
static HapHeatPump   s_hap(s_heatpump);
static StatusDisplay s_display;
static StatusLed     s_led;
static ResetButton   s_button;
static WebBase       s_web_base;
static OtaServer     s_ota_server;
static ControlServer s_ctrl_server;

static std::unique_ptr<ClimateSensor> s_sensor;
static volatile bool                  s_pairing_timed_out = false;
static std::string                    s_setup_code; // shown on the web page only while unpaired
static std::string                    s_setup_uri;  // X-HM:// payload for the pairing QR

// Room readings from the indoor unit's own sensors over S21 (return air at the unit, so it can read a little
// differently from the middle of the room). Humidity is NAN if the unit doesn't report it.
class UnitClimateSensor : public ClimateSensor
{
public:
    explicit UnitClimateSensor(HeatPump &hp) : m_hp(hp) {}

    bool read(float &temp_c, float &rh_pct) override
    {
        HeatPump::UnitInfo u = m_hp.unitInfo();
        if (!u.online || !u.has_inside)
            return false;
        temp_c = u.inside;
        rh_pct = u.has_humidity ? (float)u.humidity : NAN;
        return true;
    }
    const char *name() const override { return "Daikin S21"; }

private:
    HeatPump &m_hp;
};

// Latest room reading, shared between the poll timer, web page, display and trend log
struct RoomReading
{
    bool  has_temp = false;
    float temp_c   = 0;
    bool  has_hum  = false;
    float rh_pct   = 0;
};
static RoomReading       s_room;
static SemaphoreHandle_t s_room_mutex;

static RoomReading room_get()
{
    xSemaphoreTake(s_room_mutex, portMAX_DELAY);
    RoomReading r = s_room;
    xSemaphoreGive(s_room_mutex);
    return r;
}

static void room_poll_cb(void *)
{
    RoomReading r;
    if (s_sensor && s_sensor->read(r.temp_c, r.rh_pct))
    {
        r.has_temp = true;
        r.has_hum  = !isnan(r.rh_pct);
    }
    xSemaphoreTake(s_room_mutex, portMAX_DELAY);
    s_room = r;
    xSemaphoreGive(s_room_mutex);
    s_hap.setRoom(r.has_temp, r.temp_c, r.has_hum, r.rh_pct);
}

/* Mandatory identify routine for the accessory */
static int heatpump_identify(hap_acc_t *ha)
{
    ESP_LOGI(TAG, "Accessory identified");
    s_display.showMessage("Hello!", "HomeKit identify", 3000);
    s_led.identify();
    return HAP_SUCCESS;
}

static void hap_event_handler(void *arg, esp_event_base_t event_base, int32_t event, void *data)
{
    switch (event)
    {
        case HAP_EVENT_PAIRING_STARTED:
            ESP_LOGI(TAG, "Pairing Started");
            break;
        case HAP_EVENT_PAIRING_ABORTED:
            ESP_LOGI(TAG, "Pairing Aborted");
            break;
        case HAP_EVENT_CTRL_PAIRED:
            ESP_LOGI(TAG, "Controller %s Paired. Controller count: %d", (char *)data, hap_get_paired_controller_count());
            s_display.showMessage("HomeKit", "Paired", 3000);
            break;
        case HAP_EVENT_CTRL_UNPAIRED:
            ESP_LOGI(TAG, "Controller %s Removed. Controller count: %d", (char *)data,
                     hap_get_paired_controller_count());
            break;
        case HAP_EVENT_CTRL_CONNECTED:
            ESP_LOGI(TAG, "Controller %s Connected", (char *)data);
            break;
        case HAP_EVENT_CTRL_DISCONNECTED:
            ESP_LOGI(TAG, "Controller %s Disconnected", (char *)data);
            break;
        case HAP_EVENT_ACC_REBOOTING:
        {
            char *reason = (char *)data;
            ESP_LOGI(TAG, "Accessory Rebooting (Reason: %s)", reason ? reason : "null");
            s_display.showMessage("Restarting", "", 5000);
        }
        break;
        case HAP_EVENT_PAIRING_MODE_TIMED_OUT:
            ESP_LOGI(TAG, "Pairing Mode timed out.");
            s_pairing_timed_out = true;
            break;
        default:
            break;
    }
}

static void wifi_reset()
{
    s_event_log.add(0xFF, LogEvt::WIFI_RESET);
    s_display.showMessage("WiFi reset", "restarting...", 5000);
    hap_reset_network();
}

static void factory_reset()
{
    s_event_log.add(0xFF, LogEvt::FACTORY_RESET);
    s_display.showMessage("Factory reset", "restarting...", 5000);
    hap_reset_to_factory();
}

static void pairing_reset()
{
    s_event_log.add(0xFF, LogEvt::PAIRING_RESET);
    s_display.showMessage("HomeKit reset", "restarting...", 5000);
    hap_reset_pairings();
}

static void button_init()
{
    s_button.on_hold_change = [](ResetButton::Hold h)
    {
        s_display.setHold(h);
        s_led.setHold(h);
    };
    s_button.on_wifi_reset    = wifi_reset;
    s_button.on_factory_reset = factory_reset;
    s_button.on_short_press   = []()
    {
        s_display.wake();
        if (hap_get_paired_controller_count() > 0)
            return;
        if (s_pairing_timed_out)
        {
            ESP_LOGI(TAG, "Reopening HomeKit pairing window");
            s_pairing_timed_out = false;
            hap_pair_setup_re_enable();
            s_display.showMessage("HomeKit", "Pairing reopened");
        }
        else
        {
            s_display.peekStatus();
        }
    };
    s_button.start(RESET_BTN_PIN);
}

static void get_ip(char *ip, size_t len)
{
    char ssid[33];
    bool connected = false;
    wifi_handler_get_info(ssid, sizeof(ssid), ip, len, &connected);
    if (!connected && len)
        ip[0] = '\0';
}

static void main_thread_entry(void *p)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs init failed %d", ret);
        vTaskDelete(NULL);
        return;
    }

    s_room_mutex = xSemaphoreCreateMutex();
    s_event_log.load();
    s_trend.load();
    {
        esp_reset_reason_t reason   = esp_reset_reason();
        bool               is_crash = (reason == ESP_RST_PANIC || reason == ESP_RST_WDT || reason == ESP_RST_TASK_WDT ||
                         reason == ESP_RST_INT_WDT);
        s_event_log.add(0xFF, is_crash ? LogEvt::CRASH : LogEvt::BOOT, (uint16_t)reason);
    }

    devname::load();

    // Apply the saved timezone before WiFi/NTP starts
    {
        int tz = timezone_load();
        setenv("TZ", timezone_posix(tz), 1);
        tzset();
    }

    /* Status LED: on while starting, then blink patterns (see StatusLed.h) */
    s_led.init(STATUS_LED_PIN);

    /* I2C bus (room sensor, optional OLED) */
    i2c_master_bus_config_t i2c_bus_config = {};
    i2c_bus_config.i2c_port                = -1;
    i2c_bus_config.sda_io_num              = I2C_SDA_PIN;
    i2c_bus_config.scl_io_num              = I2C_SCL_PIN;
    i2c_bus_config.clk_source              = I2C_CLK_SRC_DEFAULT;
    i2c_bus_config.glitch_ignore_cnt       = 7;
    i2c_bus_config.flags.enable_internal_pullup = 1;
    i2c_master_bus_handle_t bus_handle     = nullptr;
    if (i2c_new_master_bus(&i2c_bus_config, &bus_handle) == ESP_OK)
        s_display.init(bus_handle, OLED_I2C_ADDR);
    else
        ESP_LOGE(TAG, "I2C bus init failed");

    /* Heat pump state and the connection to the unit (IR or Daikin S21, set on the web page) */
    s_heatpump.init(&s_event_log);
    const bool use_s21 = s_heatpump.link() == HeatPump::Link::S21;
    if (use_s21)
    {
        if (!s_s21.init(S21_UART_NUM, S21_TX_PIN, S21_RX_PIN))
            ESP_LOGE(TAG, "S21 init failed");
    }
    else if (!s_ir.init(IR_TX_PIN, IR_RX_PIN))
    {
        ESP_LOGE(TAG, "IR init failed");
    }
    s_heatpump.addListener(
        [](const AcState &st, HeatPump::Source src)
        {
            s_led.flash();
            if (src == HeatPump::Source::Remote || src == HeatPump::Source::Unit)
            {
                char line[32];
                if (st.power)
                    snprintf(line, sizeof(line), "%s %d\xC2\xB0", acModeName(st.mode), st.temp);
                else
                    snprintf(line, sizeof(line), "Off");
                s_display.showMessage(src == HeatPump::Source::Remote ? "From remote" : "From unit", line, 1500);
            }
            else
            {
                s_display.wake();
            }
        });

    /* Room sensor: the BME280 or BMP280 if one is fitted, else the unit's own sensor over S21, else simulated */
    auto bme280 = std::make_unique<Bme280Sensor>(bus_handle);
    if (bme280->init())
        s_sensor = std::move(bme280);
    else if (use_s21)
        s_sensor = std::make_unique<UnitClimateSensor>(s_heatpump);
    else
        s_sensor = std::make_unique<MockClimateSensor>(
            []() -> MockClimateSensor::Hvac
            {
                AcState st  = s_heatpump.state();
                bool    run = st.power && (st.mode == AcMode::Heat || st.mode == AcMode::Cool || st.mode == AcMode::Auto);
                return {run, (float)st.temp};
            });
    ESP_LOGI(TAG, "Room sensor: %s%s", s_sensor->name(), s_sensor->isMock() ? " (no BME280 or BMP280 found, simulated)" : "");

    /* HomeKit accessory */
    hap_cfg_t hap_cfg;
    hap_get_config(&hap_cfg);
    // A name the user chose is used as it is; the default gets the end of the MAC added to tell units apart
    hap_cfg.unique_param = devname::running().empty() ? UNIQUE_NAME : UNIQUE_SSID;
    hap_set_config(&hap_cfg);
    hap_init(HAP_TRANSPORT_WIFI);

    uint8_t mac[6] = {};
    esp_efuse_mac_get_default(mac);
    static char serial[13];
    snprintf(serial, sizeof(serial), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    std::string   name = devname::display();
    hap_acc_cfg_t cfg  = {
        .name             = (char *)name.c_str(), // copied by hap_acc_create
        .model            = (char *)"IRHP1",
        .manufacturer     = (char *)"Gormack",
        .serial_num       = serial,
        .fw_rev           = (char *)esp_app_get_description()->version,
        .hw_rev           = NULL,
        .pv               = (char *)"1.1.0",
        .cid              = HAP_CID_AIR_CONDITIONER,
        .identify_routine = heatpump_identify,
    };
    hap_acc_t *accessory = hap_acc_create(&cfg);

    uint8_t product_data[] = {'E', 'S', 'P', '3', '2', 'H', 'A', 'P'};
    hap_acc_add_product_data(accessory, product_data, sizeof(product_data));
    hap_acc_add_wifi_transport_service(accessory, 0);

    s_hap.addServices(accessory, s_sensor->hasHumidity());

    // Every listener is in place now, so the heat pump task can start
    if (use_s21)
        s_heatpump.startS21(&s_s21);
    else
        s_heatpump.startIr(&s_ir);

    hap_fw_upgrade_config_t ota_config = {
        .server_cert_pem = server_cert,
    };
    s_hap.addServiceAfter(accessory, hap_serv_fw_upgrade_create(&ota_config));
    s_hap.addTempSensorIfNoHumidity(accessory);
    hap_add_accessory(accessory);

    ESP_LOGI(TAG, "Accessory is paired with %d controllers", hap_get_paired_controller_count());

    /* HomeKit setup code: this device's own (made up on first boot) or the fixed test code. With setup info in
       factory_nvs the firmware doesn't know the code, so there's no QR to show. */
#if CONFIG_HEATPUMP_SETUP_CODE_RANDOM || CONFIG_HEATPUMP_SETUP_CODE_FIXED
    {
        static char code[hksetup::CODE_LEN], id[hksetup::ID_LEN];
#if CONFIG_HEATPUMP_SETUP_CODE_RANDOM
        if (!hksetup::load(code, id))
        {
            ESP_LOGE(TAG, "Setup code not available (NVS), pairing is not possible");
            code[0] = id[0] = '\0';
        }
#else
        snprintf(code, sizeof(code), "%s", CONFIG_EXAMPLE_SETUP_CODE);
        snprintf(id, sizeof(id), "%s", CONFIG_EXAMPLE_SETUP_ID);
#endif
        if (code[0])
        {
            hap_set_setup_code(code);
            hap_set_setup_id(id);
#ifdef CONFIG_APP_WIFI_USE_WAC_PROVISIONING
            const bool wac = true;
#else
            const bool wac = false;
#endif
            if (hap_get_paired_controller_count() == 0)
                app_hap_setup_payload(code, id, wac, cfg.cid); // QR and code on the console while unpaired
            char *uri = esp_hap_get_setup_payload(code, id, wac, cfg.cid);
            if (uri)
            {
                s_setup_uri  = uri;
                s_setup_code = code;
                s_display.setHapSetup(uri, code);
                free(uri);
            }
        }
    }
#endif

    hap_enable_mfi_auth(HAP_MFI_AUTH_HW);

    /* WiFi: connects if already set up, otherwise starts BLE provisioning and shows its QR */
    app_wifi_handler_init();
    if (!wifi_handler_is_provisioned())
    {
        ESP_LOGI(TAG, "WiFi not set up, starting BLE provisioning");
        s_display.setProvQr(wifi_handler_start_provisioning());
    }

    /* Web interface on port 8080: / -> /control, /update for firmware */
    s_web_base.start();
    s_ota_server.on_ota_complete = [](uint16_t ver) { s_event_log.add(0xFF, LogEvt::OTA_COMPLETE, ver); };
    s_ota_server.start(s_web_base.getHandle());

    s_ctrl_server.heatpump = &s_heatpump;
    s_ctrl_server.log      = &s_event_log;
    s_ctrl_server.trend    = &s_trend;
    s_ctrl_server.room     = []() -> ControlServer::Room
    {
        RoomReading r = room_get();
        return {r.has_temp, r.temp_c, r.has_hum, r.rh_pct, s_sensor && s_sensor->isMock()};
    };
    s_ctrl_server.ip_addr          = get_ip;
    s_ctrl_server.hap_paired       = []() { return hap_get_paired_controller_count() > 0; };
    s_ctrl_server.do_reboot        = []() { hap_reboot_accessory(); };
    s_ctrl_server.do_wifi_reset    = wifi_reset;
    s_ctrl_server.do_pairing_reset = pairing_reset;
    s_ctrl_server.do_factory_reset = factory_reset;
    s_ctrl_server.pairing          = []() -> ControlServer::Pairing
    {
        ControlServer::Pairing p;
        p.paired = hap_get_paired_controller_count() > 0;
        p.open   = !s_pairing_timed_out;
        if (!p.paired)
        {
            p.code = s_setup_code;
            p.uri  = s_setup_uri;
        }
        return p;
    };
    s_ctrl_server.do_pairing_open = []()
    {
        if (hap_get_paired_controller_count() > 0 || !s_pairing_timed_out)
            return;
        ESP_LOGI(TAG, "Reopening HomeKit pairing window (web)");
        s_pairing_timed_out = false;
        hap_pair_setup_re_enable();
    };
    s_ctrl_server.start(s_web_base.getHandle());

    /* Register for HomeKit events (after app_wifi_handler_init) */
    esp_event_handler_register(HAP_EVENT, ESP_EVENT_ANY_ID, &hap_event_handler, NULL);

    button_init();

    /* Room readings: poll now, then every 10 s */
    room_poll_cb(nullptr);
    esp_timer_create_args_t poll_args = {};
    poll_args.callback                = room_poll_cb;
    poll_args.dispatch_method         = ESP_TIMER_TASK;
    poll_args.name                    = "room_poll";
    esp_timer_handle_t poll_timer;
    esp_timer_create(&poll_args, &poll_timer);
    esp_timer_start_periodic(poll_timer, (uint64_t)ROOM_POLL_MS * 1000);

    s_trend.start(
        []() -> ClimateTrend::Sample
        {
            RoomReading r  = room_get();
            AcState     st = s_heatpump.state();
            return {r.has_temp, r.temp_c, r.has_hum, r.rh_pct, st.power, (uint8_t)st.mode, st.temp};
        });

    s_led.start(
        []() -> StatusLed::State
        {
            if (!wifi_handler_is_provisioned())
                return StatusLed::State::Provisioning;
            if (!wifi_handler_is_connected())
                return StatusLed::State::NoWifi;
            if (hap_get_paired_controller_count() == 0)
                return s_pairing_timed_out ? StatusLed::State::PairingClosed : StatusLed::State::Unpaired;
            if (s_heatpump.link() == HeatPump::Link::S21 && !s_heatpump.unitInfo().online)
                return StatusLed::State::UnitOffline;
            return StatusLed::State::Normal;
        });

    s_display.start(
        []() -> StatusDisplay::Status
        {
            StatusDisplay::Status s;
            RoomReading           r = room_get();
            s.state                 = s_heatpump.state();
            s.has_temp              = r.has_temp;
            s.temp_c                = r.temp_c;
            s.has_hum               = r.has_hum;
            s.rh_pct                = r.rh_pct;
            s.wifi_connected        = wifi_handler_is_connected();
            get_ip(s.ip, sizeof(s.ip));
            s.paired            = hap_get_paired_controller_count() > 0;
            s.pairing_timed_out = s_pairing_timed_out;
            s.mock_sensor       = s_sensor && s_sensor->isMock();
            return s;
        });

    /* After all the initializations are done, start the HAP core */
    if (hap_start() == HAP_SUCCESS)
        s_hap.announceServiceChange();
    vTaskDelete(NULL);
}

extern "C" void app_main()
{
    weblog::init(); // before other tasks start, so their output is captured for the /logs page
    xTaskCreate(main_thread_entry, MAIN_TASK_NAME, MAIN_TASK_STACKSIZE, NULL, MAIN_TASK_PRIORITY, NULL);
}
