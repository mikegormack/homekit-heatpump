idf_component_register(
    SRCS
        S21Codec.cpp
        S21Port.cpp
    INCLUDE_DIRS .
    REQUIRES ir esp_driver_uart esp_driver_gpio esp_timer
)
