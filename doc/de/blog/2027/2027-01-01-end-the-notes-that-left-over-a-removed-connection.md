<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# Die Noten beenden, die über eine gelöste Verbindung hinausgingen

## Motivation

- Eine Event-Verbindung kann aus dem Graphen hinausführen, zum Host, der ihn
  rendert: direkt von seinem Event-Eingang oder von einem Node
- Wurde eine solche Verbindung gelöst, während eine Note gehalten wurde, bekam
  der Host das Note-off nie. Die Taste wurde später losgelassen, aber da war der
  Weg schon weg, und was immer der Host spielt, hielt die Note für immer
- Das geschah mit `aud_host_load`, mit `aud_host_edit` und mit einer eigenen
  Transaktion gleichermaßen

## Ursache

- Die Engine beendet die Noten einer gelösten Verbindung am Eingang des Nodes, zu
  dem sie führte. Sie kennt sie, weil sie die Noten jedes Event-Eingangs verfolgt
- Außerhalb des Graphen gibt es keinen solchen Eingang. Events wurden
  weitergereicht und vergessen

## Strategie

- Eine Liste dessen führen, was den Graphen verließ und noch nicht endete, und es
  beenden, wenn seine Verbindung geht
- Zu jedem Eintrag die Verbindung merken. Am Eingang eines Nodes weiß die Engine
  nicht, wer eine Note spielt, also beendet eine gelöste Verbindung dort alle.
  Hier weiß sie es, also beendet eine Verbindung nur, was über sie hinausging
- Auch ein Pedal als gehalten zählen. Ein Note-off allein beendet nichts bei
  einem Empfänger, dessen Sustain-Pedal unten ist
- Den Echtzeit-Vertrag einhalten: Die Liste hat eine feste Größe und gehört dem
  Graphen, beim Rendern wird nichts alloziert

## Was endet, und wann

| Was geschieht | Was den Graphen verlässt |
| --- | --- |
| eine Verbindung geht, eine Note wird auf ihr gehalten | ein Note-off, im nächsten Block |
| dieselbe Note ging auch über eine andere hinaus | diese klingt weiter bis zu ihrem Note-off |
| Sustain oder Sostenuto ist nicht oben | CC64 oder CC66 mit dem Wert 0 |
| die Verbindung ist vor dem nächsten Block wieder da | nichts |
| der Event-Ausgang des Hosts ist voll | der Rest, mit dem nächsten Block |

- Die Note-offs stehen am Anfang des Blocks, vor dem, was er spielt
- Eine Note endet in der Art von MIDI, in der sie begann, 1.0 oder 2.0, ein Pedal
  ebenso
- Ein Event, für das der Host keinen Platz hatte, ging nie hinaus. Ein
  verworfenes Note-on bekommt kein Note-off, und ein verworfenes Note-off lässt
  seine Note in der Liste
- Das gilt für einen Host, der mit `aud_graph_render_host` rendert, wie für
  einen, der `AUD_NOTIFY_EVENT` abholt

## Grenzen

- Die Liste fasst 256 Noten und Pedale. Eine Note darüber hinaus verlässt den
  Graphen wie bisher, aber nichts beendet sie, wenn ihre Verbindung geht
- Pedale werden nur außerhalb des Graphen gelöst. Am Eingang eines Nodes beendet
  eine gelöste Verbindung die Noten, wie bisher

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert; der Kommentar von
  `aud_graph_disconnect_events` nennt die Regel
- 20 neue native Tests. Zwei davon, für Laden und für eine Änderung, zeigten den
  Fehler vor der Reparatur; einer löst und knüpft Verbindungen, während ein
  Thread spielt
- Alle 299 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Offene Punkte

- Ein entfernter Node behält seine Verbindung, bis er fertig ist, und reicht die
  Note-offs weiter, die er bekommt. Eine Note, die er selbst begann, und ein
  Pedal, das er weitergab, enden außerhalb weiterhin nicht. Das war schon so und
  ist hier nicht repariert
