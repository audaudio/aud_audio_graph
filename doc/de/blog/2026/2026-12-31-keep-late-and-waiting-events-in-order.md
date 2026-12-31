<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Verspätete und wartende Events in der richtigen Reihenfolge

## Motivation

- Ein Event kann seinen Node nach seiner Zeit erreichen: Der Stream springt, der
  Control-Thread kommt zu spät, oder der Zustand des Nodes wird gerade
  gespeichert oder geladen und der Node ist dafür geparkt
- In solchen Momenten zeigten sich drei Fehler des Graphen. Ein Ton blieb stehen
  oder begann nach einem Stopp, und ein Parameter behielt einen alten Wert

## Strategie

- Zu jedem Fehler die Ursache suchen und weitere Fälle derselben Ursache: Zehn
  kamen zusammen
- Zuerst die Tests schreiben und zufällige Läufe mit einem pünktlichen
  vergleichen
- Für einen Node, der seine Events pünktlich bekommt, alles lassen, wie es ist

## Verspätete Events

- Ein verspätetes Event geht an den Blockanfang und behält, wie weit es
  zurückliegt, in Frames. Das ordnet Sample-, Host- und Beat-Zeiten
  untereinander
- Verspätete Events kommen vor denen des Blocks und nach den Note-Offs eines
  Stopps oder Resets. Das zeitlich erste Note-Off beendet eine laufende Note,
  egal wann es gesendet wurde
- Dasselbe gilt für Events, die nicht verspätet sind, aber näher liegen als der
  Vorlauf ihres Nodes

## Ein Stopp, während Noten warten

- Wenn der Graph stoppt oder neu vorbereitet wird, oder wenn ein Stopp oder Seek
  des Transports den Node zurücksetzt, werden die Noten herausgenommen, die auf
  einen geparkten Node warten. Sie klingen nie
- Was klingt, bekommt genau ein Note-Off, auch wenn ein früheres unter den
  wartenden war. Dafür hält der Graph getrennt fest, welche Noten ein Node
  wirklich bekommen hat
- Wartende Controller und Parameter bleiben

## Zwei Werte eines Parameters

- Ein Wert ohne Rampe wird wie bisher sofort per Aufruf gesetzt. Ist noch ein
  Event für denselben Parameter unterwegs, folgt der Wert zusätzlich als Event
  an seinem Platz, damit der zuletzt gesetzte gilt
- Das Event kann eine Rampe sein, eine Änderung, die gewartet hat oder verspätet
  ist, oder eine im Puffer eines Nodes mit fester Blockgröße

## Ergebnis

- 273 native Tests laufen unter dem Address- und Undefined-Behaviour-, dem
  Realtime- und dem Thread-Sanitizer. 21 davon sind neu, und 18 von diesen
  schlagen mit 1.7.0 fehl
- Ein Test hat sich geändert: Er verlangte, dass jede Note ankommt, die während
  eines Zustandsaufrufs gesendet wird, und ein Seek nimmt die wartenden jetzt
  heraus. Er zählt stattdessen Controller
- Ein Zufallstest fand einen Fehler in der ersten Fassung der Reparatur: Ein
  Stopp nahm das Note-Off einer laufenden Note mit heraus

## Offene Punkte

- Events, die beim Senden schon verspätet sind und den Graphen direkt über
  seinen eigenen Event-Ausgang verlassen, kommen in der Reihenfolge des Sendens
- Ist die Tabelle eines Blocks voll, wird das Event, das einen Parameterwert
  wiederholt, verworfen und gezählt wie jedes andere
- Auf Windows wurde davon noch nichts gebaut
