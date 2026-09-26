# CryptPass firmware — ESP-IDF v5.5.5, target esp32s3
#   idf.py set-target esp32s3 && idf.py build
# Production (security hardening overlay):
#   idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.production" -B build-prod build
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Radios are never used: keep their components out of the build entirely.
set(EXCLUDE_COMPONENTS esp_wifi wpa_supplicant bt esp_eth esp_http_client esp_http_server esp_https_ota
    esp_https_server esp_local_ctrl mqtt protocomm wifi_provisioning openthread ieee802154)
project(cryptpass)
