idf_component_register(
    SRCS "app_main.c"
         "board/board.c"
         "display/st7796.c"
         "input/tca8418.c"
         "input/input_task.c"
         "battery/max17048.c"
         "power/bq25895.c"
         "power/power_task.c"
         "thermal/thermal.c"
         "storage/flash_bdev.c"
         "storage/kv_nvs.c"
         "security/platform_security.c"
         "usb/usb_link.c"
         "usb/ota.c"
         "platform_esp.c"
    INCLUDE_DIRS "." "board"
    WHOLE_ARCHIVE
    REQUIRES cryptpass_core esp_driver_spi esp_driver_i2c esp_driver_gpio esp_driver_ledc esp_driver_tsens
             esp_driver_usb_serial_jtag esp_adc esp_partition nvs_flash efuse app_update esp_timer esp_pm
             bootloader_support esp_hw_support esp_psram spi_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -Wno-unused-parameter)
