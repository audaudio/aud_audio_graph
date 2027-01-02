<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# Beenden, was ein zurückgesetzter Node im nächsten hinterließ

## Motivation

- Ein Stopp oder Seek des Transports setzt die Nodes zurück, die das verlangen,
  und keine anderen. Ein Arpeggiator verlangt es, das Instrument dahinter
  vielleicht nicht
- Beim Zurücksetzen vergisst der erste Node, was er spielt. Eine Note, die er
  selbst begonnen hatte, bekam nie ein Note-off. Der Node dahinter klang deshalb
  für immer weiter, und mit ihm alles, woran er seine Noten weitergibt
- Auch ein Sustain- oder Sostenuto-Pedal, das der erste Node weitergegeben hatte,
  blieb unten. Jede spätere Note dahinter klang dann nach ihrem Note-off weiter

## Ursache

- Was ein zurückgesetzter Node aus dem Graphen hinausgegeben hatte, endete schon.
  Es fehlte nur der Weg zu einem anderen Node: Dort beendete die Engine etwas,
  wenn seine Verbindung oder sein Node ging, und ein zurückgesetzter Node behält
  beides

## Strategie

- Jeder Node merkt sich zu jeder Note und jedem Pedal, von welchem Node sie
  kamen. Die Engine kann bei einem Reset also genau das beenden, was der
  zurückgesetzte Node geschickt hat
- Das direkt vor dem nächsten Process-Aufruf des zurückgesetzten Nodes vormerken.
  Was er in diesem Aufruf selbst beendet, ist damit erledigt. Den Rest beendet
  der nächste Block
- Auch vormerken, was noch auf einen Node wartet, dessen Zustand gerade
  gespeichert oder geladen wird

## Was endet, und wann

| Was der nächste Node hält | Was er bekommt |
| --- | --- |
| eine Note, die der zurückgesetzte Node vergaß | ein Note-off, im Block danach |
| eine Note, die der zurückgesetzte Node selbst beendet | dieses Note-off, kein zweites |
| Sustain oder Sostenuto, das nicht oben ist | CC64 oder CC66 mit dem Wert 0 |
| eine Note, die er in diesem Aufruf neu beginnt | nichts, sie klingt weiter |
| eine Note oder ein Pedal, das auch jemand anderes hält | nichts, es klingt weiter |

- Ein Node mit fester Blockgröße bekommt seinen Process-Aufruf später, als der
  Graph den nächsten Block rendert. Die Engine wartet auf diesen Aufruf, ebenso
  bei einem zurückgesetzten Node, dessen eigener Zustand gerade gespeichert wird
- Ein Node, der wartet, bekommt zuerst die vergessene Note und einen Block später
  ihr Note-off
- `aud_graph_stop` und `aud_graph_prepare` schlossen die Noten schon in jedem
  Node. Jetzt lösen sie auch die Pedale, die ein Node an einen anderen weitergab

## Was sich ändert

- Wer ein Pedal gedrückt hält, während der Transport stoppt, muss es neu treten,
  wenn es durch einen Node geht, der zurückgesetzt wird. Außerhalb des Graphen war
  das schon so
- Ein Node, der eine Note absichtlich über sein Zurücksetzen hinweg hält, verliert
  sie im Node dahinter. Ein Reset bedeutet, dass der Node neu anfängt

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert; die Kommentare von
  `aud_graph_transport` und `aud_graph_stop` nennen die neue Regel
- Die Engine brauchte eine kleine Funktion. Sie läuft nur bei einem Reset und
  alloziert nichts
- 16 neue native Tests, von den ersten vierzehn waren zwölf vor der Änderung rot.
  Um sie zu prüfen, wurde der Code an sechs Stellen absichtlich kaputt gemacht,
  und jede fällt auf
- 3.000 zufällige Läufe mit zwei Spielern, festen Blöcken, wartenden Nodes und
  Resets: Vorher blieben 1.502 Noten hängen, jetzt keine. Wo die Spieler
  verschiedene Tonhöhen nutzen, endet keine Note zu früh und keine doppelt
- Alle 355 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Grenzen und offene Punkte

- Das erste Note-off einer Tonhöhe beendet sie an einem Eingang weiterhin für
  alle. Gibt der nächste Node das Note-off weiter, endet weiter hinten auch
  dieselbe Note von jemand anderem
- In einer Kette aus mehreren Nodes, die alle zurückgesetzt werden, beendet jeder,
  was er hält, und gibt dieses Ende weiter. Der letzte bekommt dann für eine Note
  mehrere Note-offs, wie bisher, und nun auch mehrmals CC64 oder CC66 mit dem
  Wert 0
- Ein Pedal, das direkt vom Event-Eingang des Graphen zu einem Node geht, bleibt
  dort nach `aud_graph_stop` gedrückt
