set (req
	iocfg
	oled
	qrcodegen
	ir
	s21
	sensor
	esp_event
	esp_timer
	esp_driver_gpio
	esp_driver_i2c
	nvs_flash
	esp_hap_core
	esp_hap_apple_profiles
	esp_hap_extras
	esp_wifi
	lwip
	wifi_provisioning
	app_hap_setup_payload
	esp_http_server
	app_update
	json
)

set(incl
	"."
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/..
)

set (srcs
	app_main.cpp
	app_wifi_handler.cpp
	HeatPump.cpp
	HapHeatPump.cpp
	StatusDisplay.cpp
	StatusLed.cpp
	HomeKitSetup.cpp
	DeviceName.cpp
	WebLog.cpp
	ResetButton.cpp
	Timezones.cpp
	OtaServer.cpp
	ControlServer.cpp
	WebBase.cpp
	EventLog.cpp
	ClimateTrend.cpp
)

idf_component_register(
	SRCS ${srcs}
	REQUIRES ${req}
	INCLUDE_DIRS ${incl}
)

# WebLog.cpp wraps the panic handler to keep the crash reason and backtrace for the /logs page.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
