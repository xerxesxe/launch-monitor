# Host-Build für die plattformunabhängige DSP-Lib `shotdsp`.
# KEIN ESP-IDF nötig — reines CMake/CTest.
#
#   cmake -S host -B build/host
#   cmake --build build/host
#   ctest --test-dir build/host --output-on-failure
#
# Mit Sanitizern (ASan+UBSan):
#   cmake -S host -B build/asan -DLM_SANITIZE=ON
#   cmake --build build/asan && ctest --test-dir build/asan --output-on-failure
#   Hinweis WSL2: der ASan-Runtime haengt dort gelegentlich (ASLR/Shadow-Memory).
#   Falls das passiert: `setarch -R ctest --test-dir build/asan`.
#
# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(shotdsp_host C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# -Werror ist hier gratis: der Baum ist unter -pedantic -Wall -Wextra
# warnungsfrei. Damit bleibt er es auch.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Werror)
endif()

option(LM_SANITIZE "AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
if(LM_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

# shotdsp-Quellen liegen im ESP-IDF-Component-Verzeichnis, werden hier aber
# gegen den Host-Compiler gebaut (die Lib ist bewusst IDF-frei).
set(SHOTDSP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/components/shotdsp)
set(LMCORE_DIR  ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/components/lmcore)
set(FIRMWARE_MAIN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/main)

add_library(shotdsp STATIC
    ${SHOTDSP_DIR}/spectrogram.c
    ${SHOTDSP_DIR}/peak.c
    ${SHOTDSP_DIR}/shot_analyzer.c
    ${SHOTDSP_DIR}/confidence.c
)
target_include_directories(shotdsp PUBLIC ${SHOTDSP_DIR})
if(NOT WIN32)
  target_link_libraries(shotdsp PUBLIC m)
endif()

# lmcore: plattformunabhaengige Firmware-Logik (Ring, Trigger, JSON, Konsole,
# Mock). Genau wie shotdsp gegen den Host-Compiler gebaut.
add_library(lmcore STATIC
    ${LMCORE_DIR}/lm_ring.c
    ${LMCORE_DIR}/lm_trigger.c
    ${LMCORE_DIR}/shot_json.c
    ${LMCORE_DIR}/lm_console.c
    ${LMCORE_DIR}/lm_tune.c
    ${LMCORE_DIR}/mock_signal.c
)
target_include_directories(lmcore PUBLIC ${LMCORE_DIR})
target_link_libraries(lmcore PUBLIC shotdsp)

enable_testing()
add_subdirectory(replay)     # vor tests/: test_replay linkt replay_core
add_subdirectory(tests)
