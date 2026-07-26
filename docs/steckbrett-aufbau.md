# Steckbrett-Aufbau → siehe `hardware-aufbau.md`

Dieses Dokument war ein Platzhalter für die Verweise aus
[`uebergabe.md`](uebergabe.md) (Abschnitt 7/8). Der reale Aufbau steht
vollständig in **[`hardware-aufbau.md`](hardware-aufbau.md)**: Pinplan,
Blockaufbau A–D mit Test nach jedem Block, MAX9814-Umbau, Messpunkte und
Aufbau-Geometrie.

Der Platzhalter ist bewusst geleert und nicht bloß stehengelassen: Er nannte den
alten Pinplan (I2S auf GPIO5/6/7, RC-Filter mit 10 Ω), und beides gilt nicht
mehr — I2S liegt jetzt auf GPIO11/12/13 (ADR-52), und 10 Ω würden dem CDM324 zu
viel Spannung wegnehmen. Ein Dokument mit falschen Pins ist schlechter als
keines, weil man beim Löten dem greifbareren Dokument folgt.
