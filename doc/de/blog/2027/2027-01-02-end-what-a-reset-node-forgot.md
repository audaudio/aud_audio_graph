<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# Beenden, was ein zurückgesetzter Node vergaß

## Motivation

- Ein Node kann aus dem Graphen hinaus spielen, zum Host, der ihn rendert. Die
  Engine setzt einen Node zurück, wenn der Transport stoppt oder springt, sofern
  der Node das verlangt, und jeden Node, wenn der Graph stoppt oder neu
  vorbereitet wird
- Eine Note, die der Node selbst begonnen hatte, wie es ein Arpeggiator tut,
  klang außerhalb für immer weiter, wenn der Node sie beim Zurücksetzen vergaß.
  In keinem der folgenden Blöcke kam ein Note-off
- Eine Note, die vom Event-Eingang des Graphen direkt zu seinem Ausgang ging,
  bekam beim Stopp des Graphen ebenfalls keins

## Ursache

- Beim Zurücksetzen gibt die Engine einem Node die Note-offs der Noten, die er
  bekommen hat. Das beendet, was hereinkam und was der Node weitergab, aber
  nicht, was er selbst begann
- Seine eigenen Noten soll ein Node selbst beenden. Einer, der beim Zurücksetzen
  nur sein Gedächtnis leert, kann das nicht mehr: Er kennt die Note nicht mehr
- Die Engine weiß seit 1.8.2, was außerhalb klingt, fragte aber nur danach, wenn
  eine Verbindung oder ein Node ging

## Strategie

- Dem Node den Vortritt lassen. Er bekommt das Zurücksetzen und einen
  Process-Aufruf, in dem er seine Noten selbst beenden oder neu beginnen kann
- Den Rest mit dem Block nach diesem Aufruf beenden. Was der Node beendet hat,
  steht dann nicht mehr auf der Liste, deshalb endet nichts doppelt
- Den Process-Aufruf des Nodes zählen und nicht den Block des Graphen. Ein Node,
  der Blöcke fester Größe braucht, bekommt seinen nächsten Aufruf womöglich erst
  einige Blöcke später, und ein Node, dessen Zustand gerade gesichert wird,
  wartet ebenso. Für beide käme die Engine zu früh, wenn sie nur einen Block
  wartete
- Pedale wie Noten behandeln: Ein Sustain-Pedal, das unten bleibt, hält bei einem
  Instrument auch die Noten, die ihr Note-off bekamen

## Was endet, und wann

| Was außerhalb klingt | Stopp oder Sprung des Transports | Stopp oder Prepare des Graphen |
| --- | --- | --- |
| von einem Node, der zurückgesetzt wird | nach seinem nächsten Process-Aufruf | nach seinem nächsten Process-Aufruf |
| von einem Node, der nicht zurückgesetzt wird | klingt weiter | kommt nicht vor, alle enden |
| direkt vom Event-Eingang | klingt weiter | mit dem ersten Block |

- Es endet mit einem Note-off, oder mit CC64 oder CC66 und dem Wert 0
- Eine Note, die der Node im Block seines Zurücksetzens beginnt, klingt weiter,
  auch wenn es eine ist, die er eben erst vergessen hat
- Was im Event-Ausgang des Hosts keinen Platz findet, folgt mit dem Block danach

## Was sich für einen Spieler ändert

- Ein Pedal, das beim Stopp des Transports getreten ist, wird außerhalb gehoben,
  wenn es durch einen Node ging, der zurückgesetzt wird. Es wirkt wieder, sobald
  es neu getreten wird. Die Engine kann nicht unterscheiden, ob der Node oder der
  Spieler es trat

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert. Die Kommentare von
  `aud_graph_stop`, `aud_graph_prepare` und `aud_graph_transport` nennen die
  Regel
- Die Engine braucht ein Kennzeichen mehr pro Node und keinen Speicher im
  Audio-Thread
- Dreizehn neue native Tests: jede Art des Zurücksetzens mit einem Node, der
  vergisst, und einem, der seine Noten selbst beendet, dazu feste Blöcke, ein
  geparkter Node, Pedale, wenig Platz außerhalb und ein Node, der gleich danach
  entfernt wird. Elf davon scheitern mit der Engine davor
- Alle 319 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Grenzen und offene Punkte

- Die Engine merkt sich außerhalb des Graphen 256 Noten und Pedale. Was darüber
  hinausgeht, beendet das Zurücksetzen nicht
- Ein Node, der seine Noten später beendet als in seinem nächsten Process-Aufruf
  nach dem Zurücksetzen, schickt ein zweites Note-off, das nichts mehr beendet
- Eine Note, die ein zurückgesetzter Node vergaß, klingt in einem Node hinter ihm
  weiter, der selbst nicht zurückgesetzt wird, und außerhalb, wenn dieser sie
  weitergibt. Die Engine kennt den Eingang, in den eine Note kam, und nicht, wer
  sie spielt, und kann sie deshalb nicht allein beenden
