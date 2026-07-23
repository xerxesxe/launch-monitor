# Host-Testsuite (CTest). Stand Schritt 3: alle Tests grün.
#   test_smoke        Linkbarkeit / Config-Defaults
#   test_synth        Signalgenerator-Infrastruktur
#   test_peak         Parabel, Median-Rauschteppich, bandbegrenzte Peak-Suche
#   test_spectrogram  FFT-Geometrie + Energiekonzentration
#   test_confidence   Wertebereich, SNR-Monotonie, Plausibilitäts-Gating
#   test_shot_analyzer Präzision, Smash, Confidence, Edge-Cases
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Signalgenerator für Tests (In-Memory-Synthese synthetischer Schüsse).
add_library(testsynth STATIC synth.c)
target_include_directories(testsynth PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT WIN32)
  target_link_libraries(testsynth PUBLIC m)
endif()

# Helfer: Test gegen shotdsp (+ optionale Zusatz-Libs) registrieren.
function(add_shot_test name)
  add_executable(${name} ${name}.c)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE shotdsp ${ARGN})
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_shot_test(test_smoke)
add_shot_test(test_peak)
add_shot_test(test_spectrogram)
add_shot_test(test_confidence)
add_shot_test(test_shot_analyzer testsynth)

# test_synth prüft nur die Test-Infrastruktur, braucht shotdsp nicht.
add_executable(test_synth test_synth.c)
target_include_directories(test_synth PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(test_synth PRIVATE testsynth)
add_test(NAME test_synth COMMAND test_synth)
