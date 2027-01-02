<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# Beenden, was ein Node vom Node davor noch hält

## Motivation

- Oft spielt ein Node einen anderen: ein Arpeggiator ein Instrument, ein Split
  mehrere davon, jedes auf seinem Kanal. Wurde der erste entfernt, konnte der
  zweite für immer weiterklingen:
  - Eine Note, die der erste Node selbst begonnen hatte, bekam nie ein Note-off
  - Ein Sustain-Pedal, das er weitergegeben hatte, blieb unten, sodass das
    Note-off zwar ankam, aber nichts Hörbares beendete
- Auch das Gegenteil kam vor. Spielten zwei Nodes dieselbe Note in einen Eingang
  und einer davon wurde entfernt, riss die Note des anderen ab
- Eine gelöste Verbindung beendete zu viel und zu wenig: jede Note an diesem
  Eingang, egal wer sie spielte, und kein Pedal

## Ursache

- Die Engine führte die klingenden Noten eines Nodes nach dem Eingang, in den sie
  kamen. Wer sie spielte, wusste sie nicht, und konnte deshalb nur alle beenden
  oder keine
- Ein entfernter Node behielt darum seine Verbindungen, bis er ausgeblendet war,
  um die Note-offs dessen weiterzugeben, was er bekommen hatte. Was er selbst
  begonnen hatte, war nicht dabei

## Strategie

- Zu jeder Note und jedem Pedal, die ein Node hält, merken, über welche
  Verbindung sie kamen. Eine Note, die zwei Verbindungen spielen, halten beide
- Das mit den Verbindungen eines Programms vergleichen, wenn der Audio-Thread es
  übernimmt. Was über eine Verbindung kam, die es nicht mehr gibt, endet, außer
  jemand anderes hält dasselbe
- Die Verbindungen eines entfernten Nodes behandeln wie jede andere, die gelöst
  wird. Sie gehen sofort, und nichts muss sie überleben

## Was endet, und wann

| Was der nächste Node hält | Was er mit dem nächsten Block bekommt |
| --- | --- |
| eine Note, die der entfernte Node selbst begann | ein Note-off |
| eine Note, die er weitergab | ein Note-off, kein zweites |
| Sustain oder Sostenuto, das nicht oben ist | CC64 oder CC66 mit dem Wert 0 |
| eine Note oder ein Pedal, das auch jemand anderes hält | nichts, es klingt weiter |
| eine Note einer anderen Verbindung oder eine direkt gesendete | nichts |

- Eine Note, die zwei halten, endet mit dem ersten Note-off, wie an jedem
  Eingang, oder wenn der letzte von ihnen geht
- Gibt der nächste Node die Note weiter, endet sie auch dort, in den Nodes hinter
  ihm und außerhalb des Graphen
- Ein Node, dessen Zustand gerade gespeichert oder geladen wird, bekommt zuerst,
  was auf ihn wartete. Erst dann weiß die Engine, was er hält, und beendet es mit
  dem Block danach
- Was in den Events des Blocks keinen Platz findet, folgt mit einem späteren

## Was sich ändert

- Die Events, die ein entfernter Node in seinem Tail spielt, erreichen niemanden.
  Sein Audio-Tail ist zu hören wie bisher
- Eine gelöste Verbindung schneidet nicht mehr ab, was andere Verbindungen in
  denselben Eingang spielen, und löst die Pedale, die über sie gingen
- Eine Verbindung, die vor dem nächsten Block geht und wiederkommt, war nie weg,
  egal was sich am selben Eingang sonst geändert hat

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert; die Kommentare von
  `aud_graph_remove_node` und `aud_graph_disconnect_events` nennen die neue Regel
- Jeder Node braucht etwa 3,5 KB mehr, die mit ihm angelegt werden, und eine Note
  oder ein Pedal kostet bei zehn gehaltenen Noten etwa 5 ns mehr, gemessen auf
  einem Mac mit Apple Silicon. Im Audio-Thread wird nichts alloziert
- Die Engine verlor drei Mechanismen: die Verbindungen, die ihren Node
  überlebten, die Reihenfolge der Nodes, mit der das ging, und die Listen dessen,
  was gelöst wurde
- 22 neue native Tests. Einer lässt Nodes vor einem anderen kommen und gehen,
  während ein Thread spielt. Um die Tests zu prüfen, wurde der Code an siebzehn
  Stellen absichtlich kaputt gemacht: Fünfzehn fallen auf, eine zeigte eine
  Abfrage, die niemand brauchte und die nun weg ist, und eine kostet nur Zeit
- Alle 339 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Grenzen und offene Punkte

- Ein Node merkt sich 288 Noten und Pedale. Was zwei Verbindungen halten, zählt
  doppelt; was darüber hinausgeht, endet nicht mit seiner Verbindung
- Das Release einer Event-Quelle und `aud_graph_close_notes` beenden weiterhin
  jede Note an ihrem Eingang, egal wer sie spielt
- Ein Node, der mit dem Transport zurückgesetzt wird und dabei eine eigene Note
  vergisst, lässt sie in einem Node hinter ihm klingen, der selbst nicht
  zurückgesetzt wird. Was die Engine sich nun merkt, reicht, um auch diese zu
  beenden
