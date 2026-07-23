# ESP-IDF Top-Level-Projekt (Skelett — Bring-up in Übergabe-Schritt 4).
# Build: idf.py set-target esp32s3 && idf.py build
#
# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(launch_monitor)
