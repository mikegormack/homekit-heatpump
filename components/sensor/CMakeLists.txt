idf_component_register(
    SRCS MockClimateSensor.cpp Bme280Sensor.cpp
    INCLUDE_DIRS .
    REQUIRES esp_timer esp_driver_i2c
)
