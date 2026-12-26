<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Ein Dokument von vor dem Eingang des Graphen laden

## Motivation

- Ein Graph, der einen Audio-Eingang bekommt, lehnte jedes Dokument ab, das davor
  gespeichert wurde: Die Busse passten nicht. Wer ein solches Dokument behielt, verlor,
  was es spielt
- Die Pegel eines Taps in einem anderen Prozess kamen nicht an:
  `AudTapLevels.fromMessage` kannte den Zähler mit 64 Bit nicht

## Strategie

- Ein Dokument ohne Eingänge sagt nichts über Eingänge. Nichts darin hört auf sie, also
  passt es zu einem Graphen, der welche hat
- Eine Zahl lesen, wie breit sie auch kam

## Umsetzung

- `aud_host_load` und `AudGraphFfi.load` nehmen ein Dokument mit leeren
  `inputChannels` als eines des Graphen. Neu gespeichert nennt es dessen Eingänge. Eine
  andere Zahl von Kanälen wird abgelehnt wie bisher
- `AudTapLevels.fromMessage` liest `clipped` als int oder als `AudOscInt64`
- Neu ist `AudRemoteGraph.sendMidi`: eine Nachricht für einen Knoten allein, etwa um
  ein Instrument vorzuhören. Neu ist auch `aud_host_check_preset`: ob ein Preset
  passt, ohne es anzuwenden

## Ergebnis

- Beides ist getestet, das Dokument in C++ und in Dart

## Offene Punkte

- Ein Dokument mit Eingängen lädt nicht in einen Graphen ohne
