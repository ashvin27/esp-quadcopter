idf_component_register(
    SRCS
        "main.c"
        "flight_state.c"
        "i2c_bus.c"
        "motor_controller.c"
        "wifi_link.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "web/index.html"
)
