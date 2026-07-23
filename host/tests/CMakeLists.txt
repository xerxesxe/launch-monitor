# Host-Testsuite (CTest).
# Aktuell nur ein Smoke-Test, der bestätigt, dass shotdsp linkt und die
# Defaults/Identitäten stimmen. Die eigentliche TDD-Suite gegen synthetische
# Schüsse (synth_shot.py) kommt in Übergabe-Schritt 2.
#
# SPDX-License-Identifier: AGPL-3.0-or-later

add_executable(test_smoke test_smoke.c)
target_link_libraries(test_smoke PRIVATE shotdsp)
add_test(NAME smoke COMMAND test_smoke)
