# ESP-IDF-Component-Registrierung für lmcore.
#
# Plattformunabhängige Firmware-Logik: Ringpuffer, Impact-Trigger,
# JSON-Serialisierung, Konsolen-Parser, Mock-Signalquelle. Alles host-getestet
# (host/tests/test_lm_*.c, test_shot_json.c, test_mock_chain.c).
#
# Bewusst OHNE IDF-Abhängigkeit außer shotdsp — dieselbe Regel wie dort: was
# hier landet, muss auf dem Host baubar bleiben. IDF-Aufrufe gehören in main/.
#
# SPDX-License-Identifier: AGPL-3.0-or-later
idf_component_register(
    SRCS
        "lm_ring.c"
        "lm_trigger.c"
        "shot_json.c"
        "lm_console.c"
        "lm_tune.c"
        "mock_signal.c"
    INCLUDE_DIRS "."
    REQUIRES
        shotdsp
)
