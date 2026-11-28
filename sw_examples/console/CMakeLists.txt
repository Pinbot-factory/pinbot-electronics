add_executable(console main.c)
target_link_libraries(console pico_stdlib hardware_flash hardware_i2c hardware_watchdog)

# USB stdio is started by main() only after `HOST_ALIVE` goes high.
pico_enable_stdio_usb(console 1)
pico_enable_stdio_uart(console 0)

pico_add_extra_outputs(console)
