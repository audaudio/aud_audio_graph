<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# Beenden, was ein entfernter Node nach außen gab

## Motivation

- Ein Node kann aus dem Graphen hinaus spielen, zum Host, der ihn rendert. Wurde
  ein solcher Node entfernt, konnte dort etwas für immer weiterklingen:
  - Eine Note, die der Node selbst begonnen hatte, wie es ein Arpeggiator tut,
    bekam nie ein Note-off
  - Ein Sustain-Pedal, das der Node weitergegeben hatte, blieb unten, sodass auch
    die Noten weiterklangen, die ihr Note-off bekamen
- Der Graph selbst war dann schon still, und in ihm gab es nichts mehr, was die
  Note hätte beenden können

## Ursache

- Ein entfernter Node bleibt, bis er ausgeblendet oder sein Tail vorbei ist. So
  lange behielt er seine Verbindung aus dem Graphen hinaus, und die Engine gab
  ihm die Note-offs der Noten, die er bekommen hatte, zum Weitergeben
- Das beendet, was hereinkam, und sonst nichts. Für eine Note, die ein Node
  selbst begann, gibt ihm die Engine kein Note-off, und für ein Pedal auch nichts
- War der Node fertig, vergaß die Engine nur, was er außerhalb hinterließ

## Strategie

- Die Verbindung eines entfernten Nodes aus dem Graphen hinaus so behandeln wie
  eine, die allein gelöst wird. Seit 1.8.2 weiß die Engine, was über jede
  Verbindung hinausging, und beendet genau das
- Sofort beenden und nicht erst, wenn der Node fertig ist. Ein Tail kann bis zu
  zehn Sekunden dauern, und so lange hätte die Note weitergeklungen
- Die Verbindung mit demselben Block kappen. Sonst gäbe der Node das Note-off
  einer Note weiter, die schon zu Ende ist

## Was endet, und wann

| Was der entfernte Node außerhalb hinterließ | Was den Graphen verlässt, im nächsten Block |
| --- | --- |
| eine Note, die er selbst begann | ein Note-off |
| eine Note, die er weitergab | ein Note-off, kein zweites vom Node |
| Sustain oder Sostenuto, das nicht oben ist | CC64 oder CC66 mit dem Wert 0 |
| dieselbe Note wie eine andere Verbindung | sein eigenes Note-off, die andere klingt weiter |

- Was im Event-Ausgang des Hosts keinen Platz findet, folgt mit dem Block danach,
  auch wenn der Node dann schon weg ist
- Das gilt für eine Transaktion, für `aud_host_edit` und für `aud_host_load`, bei
  dem die Nodes des vorigen Dokuments gehen
- Ein Entfernen, das zurückgenommen wird oder dessen Commit scheitert, beendet
  nichts

## Was sich für einen Node mit Tail ändert

- Sein Audio-Tail ist zu hören wie bisher
- Die Events, die er während des Tails spielt, erreichen die Nodes hinter ihm,
  aber nicht mehr den Host. Ein Echo aus Noten, das den Graphen verlässt, endet
  mit dem Entfernen

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert; der Kommentar von
  `aud_graph_remove_node` nennt die Regel
- Die Reparatur machte die Engine kleiner: Der Schritt, der die Einträge eines
  fertigen Nodes vergaß, hat nichts mehr zu tun und ist weg
- Sieben neue native Tests, und einer, der nun auch ein Entfernen ohne eigenes
  Lösen der Verbindung prüft. Fünf davon scheitern mit der Engine davor. Einer
  lässt Nodes kommen und gehen, während ein Thread spielt
- Alle 306 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Grenzen und offene Punkte

- Die Engine merkt sich außerhalb des Graphen 256 Noten und Pedale. Was darüber
  hinausgeht, endet nicht, wenn sein Node geht, auch nicht durch den Node
- Eine Note, die ein entfernter Node selbst begann, klingt in einem Node hinter
  ihm weiter, und außerhalb, wenn dieser sie weitergibt. Die Engine kennt den
  Eingang, in den eine Note kam, und nicht, wer sie spielt, und kann sie deshalb
  nicht allein beenden
- Ein Node, der zurückgesetzt wird, wenn der Transport stoppt oder springt oder
  der Graph stoppt, und dabei eine eigene Note vergisst, lässt sie ebenfalls
  klingen
