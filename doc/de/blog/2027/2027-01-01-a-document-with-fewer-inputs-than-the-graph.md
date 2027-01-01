<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Ein Dokument mit weniger Eingängen als der Graph

## Motivation

- Ein Graph-Dokument nennt die Eingangs- und Ausgangsbusse, für die es
  geschrieben wurde. Ein Host, der es später öffnet, hat vielleicht einen
  Graphen mit mehr Eingängen
- Bisher wurde ein solches Dokument abgelehnt, es sei denn, es nannte gar keinen
  Eingang. Ein gespeicherter Graph mit einem Eingang ließ sich in einem Graphen
  mit zweien nicht öffnen, obwohl nichts darin nach dem zweiten fragt

## Strategie

- Eingänge nach ihrem Platz zuordnen: Die ein Dokument nennt, sind die ersten des
  Graphen. Namen wären deutlicher, aber kein älteres Dokument hat sie
- Die übrigen beim Laden ergänzen, wie es für ein Dokument ohne Eingang schon
  geschah. Von da an ist es ein Dokument dieses Graphen, und eine Änderung darf
  jeden Eingang verbinden
- Die Regel behalten für das, was ein Fehler wäre: mehr Eingänge, als der Graph
  hat, andere Kanäle, andere Ausgänge
- Für C und Dart dieselbe Regel

## Der Headless Host

| Das Dokument nennt | In einem Graphen mit den Eingängen 2, 2, 1 |
| --- | --- |
| nichts, `[]` | lädt |
| `[2]`, `[2, 2]` | lädt, seine Eingänge sind die ersten |
| `[2, 2, 1]` | lädt |
| `[1]`, `[2, 1]` | abgelehnt, andere Kanäle |
| `[2, 2, 1, 2]` | abgelehnt, mehr Eingänge |

- `aud_host_load` prüft, ob die Eingänge des Dokuments der Anfang derer des
  Graphen sind, und gibt dem Dokument dann alle
- Eine Verbindung wird weiter gegen die Eingänge geprüft, die das Dokument nennt.
  Eine von einem Eingang, den es weglässt, ist ein Fehler, obwohl der Graph ihn
  hat: Das Dokument widerspricht sich
- `aud_host_save` und `aud_host_describe` schreiben alle Eingänge des Graphen

## Der Graph in Dart

- `AudGraph.load` folgt derselben Regel
- Es sieht sich jetzt jede Verbindung an, die am Graphen beginnt, bevor es einen
  Knoten anlegt. Bisher tat es das nur bei einem Dokument ohne Eingänge

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert; ihre Kommentare sagen die Regel
- Neue Tests in C++ und in Dart laden Dokumente mit weniger, mit gleich vielen,
  mit mehr und mit anderen Eingängen und mit einer Verbindung von einem Eingang,
  den sie nicht nennen
- Alle 274 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Offene Punkte

- Ein Render-Aufruf bringt weiter alle Eingänge oder keinen. Wer nur einige hat,
  legt in die anderen Stille
- Ein Dokument mit mehr Eingängen als der Graph wird abgelehnt. Es gibt keinen
  Weg, es mit denen zu öffnen, die passen
- Eine Verbindung, die von einem Eingang des Graphen geradewegs zu seinem Ausgang
  führt, bleibt, wenn ein anderes Dokument geladen wird. Das war schon so und ist
  hier nicht repariert
