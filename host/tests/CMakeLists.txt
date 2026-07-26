# Host-Testsuite (CTest). Alle Tests grün.
#
#   test_config_bridge   config.h <-> shot_config_defaults() + Geometrie-Invarianten
#   test_spectrogram     FFT-Geometrie, Energiekonzentration, Fehlerpfade
#   test_peak            Parabel, Median, Bandgrenzen, absoluter Boden, I/Q
#   test_confidence      Monotonie je Dimension, Fail-closed, Daempfungen
#   test_synth           Signalgenerator (ohne DSP-Lib -> keine Zirkularitaet)
#   test_synth_xcheck    synth.c <-> synth_shot.py samplegenau (braucht python3)
#   test_shot_analyzer   Kernlogik: Praezision, Schaetzer, Abweisungen, Cosinus
#   test_smoke           End-to-End-Invarianten der oeffentlichen API
#   test_lm_ring         Ringpuffer + Snapshot (Grenzen, Ueberlauf, DC)
#   test_lm_trigger      Impact-Trigger (Warmlauf, Entprellung, Re-Arm)
#   test_shot_json       JSON-Ausgabeformat + Trunkierungsschutz
#   test_lm_console      serielle Kommandos + Ueberlaufschutz
#   test_mock_chain      End-to-End: Mock -> Ring -> Analyse -> JSON
#   test_lm_ring_race    Nebenlaeufigkeit: Schreiber + Leser gleichzeitig
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Signalgenerator für Tests.
add_library(testsynth STATIC synth.c)
target_include_directories(testsynth PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR} ${SHOTDSP_DIR})
if(NOT WIN32)
  target_link_libraries(testsynth PUBLIC m)
endif()

function(add_shot_test name)
  add_executable(${name} ${name}.c)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE shotdsp ${ARGN})
  add_test(NAME ${name} COMMAND ${name})
  # Kein Test darf haengen — schuetzt CI und lokale Laeufe.
  set_tests_properties(${name} PROPERTIES TIMEOUT 120)
endfunction()

add_shot_test(test_spectrogram)
add_shot_test(test_lm_ring lmcore)
add_shot_test(test_lm_trigger lmcore)
add_shot_test(test_shot_json lmcore)
add_shot_test(test_lm_console lmcore)
add_shot_test(test_lm_tune lmcore)
add_shot_test(test_replay replay_core)
add_shot_test(test_peak)
add_shot_test(test_confidence)
add_shot_test(test_shot_analyzer testsynth)
add_shot_test(test_smoke testsynth)

# Brauchen zusätzlich die Firmware-Sicht (config.h).
add_shot_test(test_config_bridge)
target_include_directories(test_config_bridge PRIVATE ${FIRMWARE_MAIN_DIR})

add_shot_test(test_mock_chain lmcore)
target_include_directories(test_mock_chain PRIVATE ${FIRMWARE_MAIN_DIR})

# Nebenläufigkeitstest: braucht pthread (skippt sich selbst ohne).
add_executable(test_lm_ring_race test_lm_ring_race.c)
target_include_directories(test_lm_ring_race PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR} ${LMCORE_DIR} ${SHOTDSP_DIR})
target_link_libraries(test_lm_ring_race PRIVATE lmcore)
find_package(Threads REQUIRED)
target_link_libraries(test_lm_ring_race PRIVATE Threads::Threads)
add_test(NAME test_lm_ring_race COMMAND test_lm_ring_race)
set_tests_properties(test_lm_ring_race PROPERTIES TIMEOUT 180)

# test_synth prüft nur die Infrastruktur, braucht shotdsp nicht.
add_executable(test_synth test_synth.c)
target_include_directories(test_synth PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR} ${SHOTDSP_DIR})
target_link_libraries(test_synth PRIVATE testsynth)
add_test(NAME test_synth COMMAND test_synth)
set_tests_properties(test_synth PROPERTIES TIMEOUT 120)

# Kreuzcheck ruft python3 mit einem repo-relativen Pfad auf -> aus der
# Repo-Wurzel ausführen.
add_executable(test_synth_xcheck test_synth_xcheck.c)
target_include_directories(test_synth_xcheck PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR} ${SHOTDSP_DIR})
target_link_libraries(test_synth_xcheck PRIVATE testsynth)
add_test(NAME test_synth_xcheck
         COMMAND test_synth_xcheck
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set_tests_properties(test_synth_xcheck PROPERTIES TIMEOUT 300)
