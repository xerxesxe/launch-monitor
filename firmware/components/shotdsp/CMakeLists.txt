# ESP-IDF-Component-Registrierung für shotdsp.
#
# Bewusst OHNE REQUIRES: shotdsp ist plattformunabhängig und darf keine
# IDF-Abhängigkeit bekommen — sonst bricht der Host-Build (das ist die
# Grundlage dafür, dass die DSP-Logik ohne Hardware testbar ist).
#
# Der esp-dsp-Umstieg (Schritt 5+) laeuft NICHT ueber ein REQUIRES hier,
# sondern ueber die Backend-Naht sg_fft_forward() in spectrogram.c, aktiviert
# per -DSG_BACKEND_ESPDSP. Dafuer braucht es zusaetzlich
# firmware/main/idf_component.yml mit espressif/esp-dsp (esp-dsp ist ein
# Managed Component, kein IDF-Kernbestandteil). Siehe docs/entscheidungen.md
# ADR-15.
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
