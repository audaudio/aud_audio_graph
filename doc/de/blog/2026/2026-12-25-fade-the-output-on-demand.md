<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Den Ausgang auf Wunsch ausblenden, ohne Eingang rendern

## Motivation

- Wer den Stream hinter einem Graphen austauscht, schneidet sein Signal ab.
  Der Schnitt ist als Klick zu hören, und der Graph konnte vorher nicht leise
  werden.
- Ein Graph mit Eingangsbussen lehnte einen Render ab, der keine brachte. Ein
  Stream ohne Eingang konnte ihn also gar nicht antreiben.

## Strategie

- Die Ausgangsbusse in der Engine rampen, auf dem Audio-Thread, wo die Rampe
  auf den Frame genau ist.
- Stille lesen, wo ein Render keinen Eingang bringt, statt ihn abzulehnen.

## Das Ausblenden

- `fadeOutput(audible: false)` fährt jeden Ausgangsbus über `fadeFrames` der
  Optionen auf Stille, so lange, wie der Graph auch beim Umstecken blendet;
  `fadeOutput(audible: true)` fährt zurück.
- Der Aufruf kehrt sofort zurück und wirkt mit dem nächsten Block. Kehrt eine
  Rampe um, geht sie von dort weiter, wo sie steht.
- Der Graph rendert dabei weiter: Der Transport läuft, Taps und Knoten ohne
  Ausgang sehen ihr Signal.
- `outputAudible` sagt, was zuletzt verlangt wurde, damit zwei Aufrufer
  einander nicht aufheben.
- Ein `prepare` beendet eine laufende Rampe, denn ihre Frames gehören zur
  alten Rate.

## Der fehlende Eingang

- Eine Anfrage ganz ohne Eingangsbusse gilt für jeden Graphen; seine Knoten
  lesen Nullen.
- Eine Anfrage mit falscher Zahl an Bussen oder Kanälen wird wie bisher
  abgelehnt.

## Nachweis

- Native Tests der Rampe Frame für Frame, über Blockgrenzen und mit einer
  Umkehr in der Mitte, unter Address-, Undefined-Behaviour-, Realtime- und
  Thread-Sanitizer.
- Die 165 Tests des Pakets laufen durch; keiner, den es schon gab, wurde dafür
  geändert.

## Offene Punkte

- Die Rampe ist linear. Für einen Wechsel des Streams reicht das; ein
  musikalisches Ausblenden gehört in einen Knoten.
