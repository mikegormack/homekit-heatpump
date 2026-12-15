idf_component_register(
    SRCS
        AcProtocol.cpp
        ToshibaProtocol.cpp
        DaikinProtocol.cpp
        IrTransceiver.cpp
    INCLUDE_DIRS .
    REQUIRES esp_driver_rmt esp_driver_gpio esp_timer
)
