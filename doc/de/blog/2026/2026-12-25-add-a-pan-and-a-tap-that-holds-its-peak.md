<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Ein Pan und ein Tap, der seine Spitze hält

## Motivation

- Eine Mixer-Seite braucht zwei Dinge, die der Graph nicht hatte: einen Regler,
  der einen Klang zwischen links und rechts setzt, und eine Pegelanzeige, die
  jede Spitze zeigt.
- `tapMeter` liest nur den letzten Block. Ein Bild kommt alle 16 ms, ein Block
  dauert 3 ms: Vier von fünf Blöcken sah niemand, und eine kurze Spitze ging
  verloren.
- Wer eine gehaltene Spitze, einen Mittelwert oder eine Übersteuerungsanzeige
  wollte, musste sie aus Samples rechnen, die zu spät und mit Lücken kommen.

## Strategie

- Dort messen, wo jedes Sample vorbeikommt: auf dem Audio-Thread, im Tap.
- Behalten, was da war. `readTap` und `tapMeter` antworten wie bisher, Bit für
  Bit.
- Die Pegel auf zwei Wegen anbieten, auf Nachfrage und als Nachricht, denn ein
  Leser und viele Leser brauchen Verschiedenes.
- Den Pan als gewöhnlichen Knoten des Pakets schreiben, mit Rampe.

## Der Tap wird ein gewöhnlicher Knoten

- Der Tap war ein Sonderfall in der Engine, mit eigener Aufgabe und eigenem
  Zustand. Jetzt ist er ein Knoten wie die anderen und kann deshalb Parameter
  haben und Nachrichten annehmen.
- Seine Samples und sein Pegel des letzten Blocks sind gleich geblieben; für
  diesen Schritt wurde kein bestehender Test geändert.

## Die Pegel

- `tapLevels` liefert pro Kanal das höchste Sample seit dem letzten Aufruf, den
  RMS über 300 ms, eine gehaltene Spitze und die Zahl der übersteuerten
  Samples.
- Die gehaltene Spitze steht `hold` Sekunden und fällt dann um 20 dB pro
  Sekunde.
- `limit` ist der Pegel, ab dem ein Sample als übersteuert zählt; die Nachricht
  `/clear` setzt die Zahl auf 0.
- Die Werte hängen nicht von der Blockgröße ab: Die Summen schließen alle 10 ms
  Signal, nicht am Ende eines Blocks.
- Mit dem Lesen beginnt die nächste Spitze, ein Tap hat also einen Leser.

## Die Pegel als Nachrichten

- Mit `interval` über 0 schickt der Tap `/levels` pro Kanal, höchstens 60-mal
  in der Sekunde. `AudTapLevels.fromMessage` liest sie.
- Das passt für mehrere Zuhörer oder einen ohne eigenen Takt. Bei vielen Taps
  ist Abfragen besser, denn alle Antworten teilen sich eine Queue.

## Der Pan

- `aud.graph.pan` bewegt ein Mono-Signal mit konstanter Leistung, in der Mitte
  3 dB leiser; an den Enden ist die andere Seite exakt 0.
- Ein Stereo-Signal wird balanciert: Eine Seite wird leiser, die andere bleibt,
  und die Mitte ändert nichts.
- Eine Mono-Quelle bleibt nur mit `inputChannels: const [1]` mono. Sonst
  verteilt der Graph sie vorher auf beide Seiten, und der Pan sieht Stereo.

## Nachweis

- Native Tests gegen Zahlen, die der Test ein zweites Mal rechnet, für Blöcke
  von 1 bis 512 Frames, unter Address-, Undefined-Behaviour-, Realtime- und
  Thread-Sanitizer.
- Ein Golden-Render eines wandernden Pans; die bestehenden Goldens haben sich
  nicht geändert.
- Die Beispiel-App zeigt eine Pegelanzeige, die sich bewegt.

## Offene Punkte

- Ein Dokument, das die neuen Parameter eines Taps setzt, lädt nicht in einer
  Engine vor 1.2.0.
- Die Zeiten der gehaltenen Spitze folgen üblichen Pegelanzeigen; wie sie sich
  mit Musik anfühlen, müssen Auge und Ohr noch beurteilen.
- Die Pegel sind Sample-Spitzen. Spitzen zwischen den Samples werden nicht
  gerechnet.
