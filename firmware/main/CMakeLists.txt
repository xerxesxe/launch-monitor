# main-Component.
#
# In Schritt 4-7 kommen hinzu:
#   SRCS      sampler.c trigger.c output_serial.c output_mqtt.c output_ble.c
#   REQUIRES  esp_adc          (adc_continuous liegt seit IDF v5 in esp_adc,
#                               NICHT mehr in driver)
#             driver           (I2S; ab v5.3 esp_driver_i2s, ueber driver
#                               weiterhin erreichbar)
#             esp_timer nvs_flash
#             esp_wifi esp_netif esp_event    (ohne die drei kein WLAN-Init)
#             mqtt
#             bt               (NimBLE, Schritt 7)
#
# SPDX-License-Identifier: AGPL-3.0-or-later
idf_component_register(
    SRCS
        "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES
        shotdsp
)
