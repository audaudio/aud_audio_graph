<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Jeden Eingang eines Knotens aus einem anderen Prozess spielen

## Motivation

- Seit dem Note Merge kann ein Knoten einen Event-Eingang je Quelle haben. Ein
  Graph in einem anderen Prozess konnte nur den ersten spielen, sofort, und
  nichts zurücknehmen
- Ein zweiter, unabhängig geschriebener Satz von Tests für Noten an mehreren
  Eingängen fand Fälle, in denen eine Note offen blieb

## Strategie

- Dem entfernten Graphen geben, was der lokale hat: einen Eingang, eine Zeit,
  eine Id, einen Weg, Events zurückzunehmen, und einen, einen Eingang zu
  schließen
- Die andere Seite sagen lassen, was sie kann, und nie senden, was sie nicht
  verstünde
- Die Fehler in der Engine beheben und nicht im Knoten: Sie gelten für jeden
  Knoten

## Jeder Eingang eines entfernten Knotens

- `AudRemoteGraph.sendMidi` nimmt einen Event-Eingang, eine Sample-Position und
  eine Id. `cancel` nimmt zurück, was wartet, `closeNotes` beendet, was an einem
  Eingang klingt
- `playsInputs` sagt, ob die andere Seite das kann. Vor einer, die es nicht
  kann, wirft ein Aufruf, der es braucht, und sendet nichts
- Schließt sich die Verbindung, beendet die andere Seite die gehaltenen Noten,
  jede an ihrem Eingang, und was vorausgeschickt war, klingt nicht
- `aud_graph_cancel_ids` nimmt einen Bereich von Ids auf einmal zurück: Wer
  einen Bereich für sich behält, nimmt alles zurück, was er geschickt hat, und
  nichts von anderen

## Noten, die offen blieben

- Eine Note, die in MIDI 2.0 begann und in MIDI 1.0 endete, blieb bis zum
  nächsten Stopp im Tracker ihres Knotens, und 256 davon ließen anderen keinen
  Platz. Der Tracker zählt eine Note jetzt einmal, gleich in welcher Art
- Ein entfernter Knoten gibt die Note-offs weiter, die er bekommt, während er
  geht. Macht eine neue Verbindung aus seiner Route einen Kreis, wird die Route
  aufgegeben, und ihre Noten enden wie die einer entfernten Verbindung
- Ein Eingang, der geschlossen wurde, gleich nachdem er eine laufende Note neu
  angeschlagen hatte, bekam ein Note-off für beide. Jetzt endet die laufende
  Note vor der neuen

## Ergebnis

- 252 native Tests bestehen, auch unter dem Address- und dem ThreadSanitizer.
  Fünf davon scheitern an der Engine, wie sie war
- Die Tests der Version 1.6.1 bestehen, die der Klasse hinter dem Note Merge über
  einen Adapter: Der Knoten tut, was er tat

## Offene Punkte

- Zwei Verbindungen in einen Eingang sind für die Engine eine Quelle: Geht eine,
  enden die Noten beider
- Der RealtimeSanitizer lief nicht: Kein Compiler auf dem Entwicklungsrechner
  hat ihn. Der Debug-Watchdog fand keine Allokation im Audio-Thread
- Unter Windows wurde davon noch nichts gebaut
