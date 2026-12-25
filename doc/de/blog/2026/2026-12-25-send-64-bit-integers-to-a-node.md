<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# 64-Bit-Ganzzahlen an einen Knoten senden

## Motivation

- Eine Nachricht an einen Knoten trägt Ganzzahlen mit 32 oder 64 Bit. Aus Dart
  entschied nur der Wert: Jeder `int`, der passt, ging mit 32 Bit hinaus.
- Ein Knoten, der für ein Argument 64 Bit nimmt, bekam einen Typ, den er nicht
  kennt.

## Strategie

- Dem Typ des Arguments folgen: `AudOscInt64` von `aud_audio_core` gibt die
  Breite an.
- Die Umwandlung in das native Argument ändern und sonst nichts.

## Die Umwandlung

- `AudOscInt64` wird ein `AUD_ARG_INT64`, was auch sein Wert ist.
- Ein einfacher `int` geht wie bisher: mit 32 Bit, wenn er passt, sonst mit 64.
- Eine Ganzzahl mit 64 Bit in der Antwort eines Knotens kommt als einfacher `int`
  an.

## Aktualisierte Abhängigkeiten

- `aud_audio_core` 1.1.0 hat `AudOscInt64`.

## Nachweis

- Ein Test liest das native Argument von `AudOscInt64(5)` und von `5`. Kein
  vorhandener Test hat sich geändert.

## Offene Punkte

- Keine.
