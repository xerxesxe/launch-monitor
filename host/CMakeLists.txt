# Host-Build für die plattformunabhängige DSP-Lib `shotdsp`.
# KEIN ESP-IDF nötig — reines CMake/CTest, damit die DSP-/Analyse-Logik
# ohne Hardware auf dem PC kompiliert und getestet werden kann.
#
#   cmake -S host -B build/host
#   cmake --build build/host
#   ctest --test-dir build/host --output-on-failure
#
# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(shotdsp_host C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra)

# shotdsp-Quellen liegen im (späteren) ESP-IDF-Component-Verzeichnis, werden
# hier aber als reine C-Bibliothek gegen den Host-Compiler gebaut.
set(SHOTDSP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/components/shotdsp)

add_library(shotdsp STATIC
    ${SHOTDSP_DIR}/spectrogram.c
    ${SHOTDSP_DIR}/peak.c
    ${SHOTDSP_DIR}/shot_analyzer.c
    ${SHOTDSP_DIR}/confidence.c
)
target_include_directories(shotdsp PUBLIC ${SHOTDSP_DIR})

# Mathe-Bibliothek (cosf etc.) auf Unix-Toolchains.
if(NOT WIN32)
  target_link_libraries(shotdsp PUBLIC m)
endif()

enable_testing()
add_subdirectory(tests)
