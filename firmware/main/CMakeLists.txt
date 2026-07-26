# main-Component: nur Verdrahtung, keine Rechenlogik.
#
# In Schritt 6-7 kommen hinzu:
#   SRCS      output_mqtt.c output_ble.c
#   REQUIRES  esp_wifi esp_netif esp_event mqtt   (Schritt 6)
#             bt                                  (NimBLE, Schritt 7)
#
# SPDX-License-Identifier: AGPL-3.0-or-later
idf_component_register(
    SRCS
        "app_main.c"
        "sampler.c"
        "trigger_task.c"
        "dsp_task.c"
        "output_serial.c"
    INCLUDE_DIRS "."
    REQUIRES
        shotdsp
        lmcore
        esp_adc          # adc_continuous (seit IDF v5 hier, nicht in driver)
        driver           # I2S (ab v5.3 esp_driver_i2s, ueber driver erreichbar)
        esp_timer
        nvs_flash
)

# `idf.py build -DLM_MOCK_ADC=1` setzt nur eine CMAKE-Variable — ohne diese
# Weiterleitung kaeme sie NIE beim Compiler an, und config.h fiele still auf
# den Default 0 (Hardware-Pfad) zurueck. Genau so stand es als Anleitung in
# README und bedienung.md: die dokumentierte Mock-Aktivierung war wirkungslos.
if(DEFINED LM_MOCK_ADC)
    idf_build_set_property(COMPILE_DEFINITIONS "LM_MOCK_ADC=${LM_MOCK_ADC}" APPEND)
endif()
