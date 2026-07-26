# Host-Replay: echte Aufzeichnungen durch den Firmware-Algorithmus (ADR-57).
#
# replay_core ist vom CLI getrennt, damit test_replay Parser und Scan direkt
# prüfen kann (zwei mains kollidieren sonst).
#
# SPDX-License-Identifier: AGPL-3.0-or-later

add_library(replay_core STATIC replay_core.c)
target_include_directories(replay_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(replay_core PUBLIC lmcore)

add_executable(lm_replay lm_replay.c)
target_link_libraries(lm_replay PRIVATE replay_core)
