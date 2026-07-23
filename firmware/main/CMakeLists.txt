# main-Component (Skelett).
# In Schritt 4–6 kommen hier hinzu:
#   sampler.c, trigger.c, output_serial.c, output_mqtt.c (+ output_ble.c)
# und die REQUIRES driver / esp_adc / esp_timer / mqtt / bt / nvs_flash.
#
# SPDX-License-Identifier: AGPL-3.0-or-later
idf_component_register(
    SRCS
        "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES
        shotdsp
)
