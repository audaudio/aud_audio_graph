<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Die Noten mehrerer Quellen zusammenführen

## Motivation

- Oft spielen mehrere Quellen ein Instrument: eine Tastatur, ein Sequenzer, ein
  Pad. Halten zwei von ihnen dieselbe Taste, bekommt das Instrument zwei
  Note-ons, und das erste Note-off beendet den Ton, obwohl die andere Quelle ihn
  noch hält
- Der Graph hatte Knoten, die Noten nach Kanal und Taste verteilen. Keiner
  wusste, wer einen Ton hält

## Strategie

- Jede Quelle spielt einen eigenen Event-Eingang. So erkennt der Knoten sie
  allein am Eingang
- Die Engine verfolgt die klingenden Noten eines Knotens schon je Eingang.
  Bisher hatte kein Knoten mehr als einen, diese Wege waren also nie gelaufen:
  Sie wurden zuerst geprüft, mit einem Testknoten mit acht Eingängen
- Was einen Ton offen hält, endet Eingang für Eingang. Eine Quelle, die geht,
  lässt die Töne der anderen in Ruhe

## Der Knoten

- `aud.graph.note_merge` hat 64 Event-Eingänge und einen Ausgang. Ein Ton
  beginnt mit dem ersten Note-on und endet mit dem letzten Note-off
- Ein Note-on eines klingenden Tons schlägt ihn neu an oder entfällt: Der
  Parameter `retrigger` ist eine Maske der Kanäle
- Ein Eingang hält einen Ton einmal. Ein zweites Note-on desselben Eingangs
  ändert daran nichts, und ein Note-off beendet, was er hält
- Ein Note-off eines Eingangs, der den Ton nicht hält, ändert nichts, solange
  ein anderer ihn hält
- All Notes Off und die Modi, die es einschließen, beenden die Noten ihres
  Kanals für alle Eingänge. Alles andere läuft unverändert durch, auch die
  Pedale
- Die Regeln sind eine Klasse ohne Graph in einem eigenen Header. Ein
  Zufallstest mit 100.000 Nachrichten vergleicht sie mit einer zweiten, kürzeren
  Fassung

## Eine entfernte Verbindung beendet ihre Noten

- Das ändert, was ein bestehender Graph tut. Eine Note, die über eine
  Event-Verbindung kam, blieb offen, wenn die Verbindung entfernt wurde, denn
  ihr Note-off hatte keinen Weg mehr
- Jetzt beendet der Block, der die Änderung übernimmt, die Noten an diesem
  Eingang, mit je einem Note-off. Verfolgt wird der Eingang, nicht die
  Verbindung, also enden auch die Noten einer anderen Verbindung zum selben
  Eingang
- Eine Verbindung, die mit dem Knoten davor geht, verhält sich wie bisher:
  Dieser Knoten gibt seine Note-offs weiter

## Ein Aufruf für einen Eingang

- `aud_graph_close_notes`, in Dart `AudGraph.closeNotes`, beendet die Noten
  eines Event-Eingangs eines beliebigen Knotens
- Er hat seinen Platz unter den gesendeten Events. Ein Note-on, das vor ihm für
  den nächsten Block gesendet wurde, endet auch, ein späteres klingt weiter

## Ein Fehler, der dabei auffiel

- Ein entfernter Knoten gibt seine letzten Note-offs über seine Verbindungen
  weiter. Der Compiler behielt diese Verbindungen, aber nicht die Reihenfolge,
  die sie verlangen: Ein Ziel, das vor dem Knoten angelegt wurde, lief zuerst,
  und die Note-offs gingen verloren
- Die Tests hatten den Absender immer zuerst angelegt. Gefunden hat es ein Test,
  der zufällig spielt, schaltet und umbaut. Die Reihenfolge gilt jetzt, bis der
  Knoten weg ist

## Ergebnis

- 50 neue native Tests unter dem Address-, dem Realtime- und dem
  Thread-Sanitizer, darunter einer, der den Graphen in einem Thread umbaut,
  während ein anderer rendert

## Offene Punkte

- Ein Event, das im selben Block zurückgenommen wird, für den es gesendet wurde,
  klingt trotzdem: Der Aufruf nimmt nur zurück, was wartet. Das war schon vorher
  so und gilt für jeden Knoten
- Der Knoten hält 256 Noten, alle Eingänge zusammen. Ein zweiter vor einem
  Eingang hat 256 eigene
