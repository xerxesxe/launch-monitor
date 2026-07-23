# ESP-IDF-Component-Registrierung für shotdsp.
# Bewusst ohne REQUIRES esp-dsp: shotdsp bleibt in Phase 1 rein
# plattformunabhängig. Der FFT-Backend-Wechsel (esp-dsp auf dem Target vs.
# Referenz-FFT auf dem Host) wird in Schritt 3 über eine schmale Backend-
# Abstraktion in spectrogram.c eingezogen; dann kommt hier REQUIRES esp-dsp
# hinzu.
#
# SPDX-License-Identifier: AGPL-3.0-or-later
idf_component_register(
    SRCS
        "spectrogram.c"
        "peak.c"
        "shot_analyzer.c"
        "confidence.c"
    INCLUDE_DIRS "."
)
