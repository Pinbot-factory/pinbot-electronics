add_executable(blink main.c)
target_link_libraries(blink pico_stdlib hardware_watchdog)

# USB stays off: RP2354 must not drive D+ while CM5 may be unpowered.
pico_enable_stdio_usb(blink 0)
pico_enable_stdio_uart(blink 0)

pico_add_extra_outputs(blink)
