<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Ein Ton, den mehrere Quellen spielen, klingt einmal

## Motivation

- Ein Keyboard, ein Sequencer und ein Arpeggiator spielen einen Sampler. Zwei
  von ihnen spielen zur selben Zeit dieselbe Taste, und einer lässt los
- Bisher bekam der Sampler zwei Note-ons und mit dem ersten Note-off Stille: Der
  Ton endete, obwohl die andere Quelle ihn noch hielt
- Um zu wissen, wer einen Ton hält, muss ein Knoten wissen, wer ihn gespielt
  hat. Die Engine unterscheidet die Event-Eingänge eines Knotens, aber kein
  Knoten hatte mehr als einen

## Strategie

- Jede Quelle bekommt einen eigenen Event-Eingang, und ein Knoten vor dem Ziel
  hält fest, wer welchen Ton hält
- Zuerst Noten an mehreren Eingängen in der Engine beweisen, mit einem Knoten
  der Tests, dann darauf bauen
- Wer geht, beendet, was er hielt, und nur das: an seinem Eingang
- Die Regeln vom Graphen trennen, damit sie sich ohne ihn testen lassen

## Der Knoten

- `aud.graph.note_merge` hat 64 Event-Eingänge und einen Event-Ausgang. Von
  einem Ton geht das erste Note-on hinaus und das letzte Note-off
- Dazwischen schlägt ein Note-on den Ton neu an oder entfällt. `retrigger` sagt,
  was gilt, je MIDI-Kanal
- Ein Halt ist ein Flag eines Eingangs und keine Zahl: Die Engine führt eine
  laufende Note einmal und schließt sie mit einem Note-off, und eine Zahl würde
  das überleben
- Das Note-off eines Eingangs, der den Ton nicht hält, entfällt, solange ein
  anderer ihn hält. Ein Sender darf also alles beenden, was er je begann, und
  schadet niemandem
- All Notes Off und seine Verwandten beenden ihren Kanal für jeden Eingang.
  Pedale und alles Übrige laufen durch, wie sie kamen
- Vorausgeschickte Events zählen, wenn sie klingen, denn die Engine übergibt sie
  in dieser Reihenfolge. Der Knoten hat keine Zeile Code für die Zeit

## Noten enden an ihrem Eingang

- Eine Event-Quelle schloss mit ihrem Release jede Note ihres Knotens. Jetzt
  schließt sie die ihres eigenen Eingangs
- Eine entfernte Event-Verbindung ließ ihre Noten bis zum nächsten Stopp
  klingen, weil kein Note-off mehr über sie kommen konnte. Die Engine schließt
  sie. Das ändert das Verhalten für jeden Knoten hinter einer Verbindung
- `aud_graph_close_notes` beendet, was an einem Eingang klingt, an seinem Platz
  zwischen den Events. Was auf seine Zeit wartet, bleibt
- Ein Programm, das ersetzt wird, bevor der Audio-Thread es sah, gibt seine
  entfernten Verbindungen an das nächste weiter. Eine, die inzwischen wieder
  hergestellt ist, war für den Audio-Thread nie weg und beendet nichts

## Fehler am Weg

- Ein entfernter Knoten gibt die Note-offs weiter, die er bekommt, während er
  geht. War er nach dem Knoten angelegt worden, den er spielte, lief er im Block
  hinter ihm, und die Note-offs gingen verloren: Die Noten klangen bis zum
  nächsten Stopp
- Der Compiler stellt einen solchen Knoten wieder vor sein Ziel. Hat eine neue
  Verbindung einen Kreis daraus gemacht, wird die Route aufgegeben, und ihre
  Noten enden wie die einer entfernten Verbindung
- Eine Note, die in MIDI 2.0 begann und in MIDI 1.0 endete, blieb bis zum
  nächsten Stopp im Tracker ihres Knotens, und 256 davon ließen anderen keinen
  Platz. Der Tracker zählt eine Note jetzt einmal, gleich in welcher Art

## Dasselbe aus einem anderen Prozess

- `AudRemoteGraph.sendMidi` spielte den ersten Eingang eines Knotens, sofort.
  Jetzt nimmt es einen Eingang, eine Sample-Position und eine Id; `cancel` nimmt
  zurück, was wartet, und `closeNotes` beendet, was an einem Eingang klingt
- Die Instanz sagt, dass sie es kann. Vor einer, die es nicht kann, wirft ein
  Aufruf, der es braucht, und sendet nichts
- `aud_graph_cancel` verfehlte ein Event, das im selben Block mit ihm kam und in
  diesem Block fällig war: Es wartete nie im Scheduler. Jetzt nimmt es das Event
  aus dem Block
- `aud_graph_cancel_ids` nimmt einen Bereich von Ids auf einmal zurück: Wer
  einen Bereich für sich behält, nimmt alles zurück, was er vorausgeschickt hat,
  und nichts von anderen

## Ergebnis

- 100.000 zufällige Nachrichten an acht Eingängen, in beiden Arten von MIDI,
  ergeben, was ein Modell von wenigen Zeilen ergibt, und nichts klingt je
  doppelt
- Zehn aufgezeichnete Folgen ergeben, was `MidiNoteMatrix` aus
  `aud_midi_state_matrix` für sie ergibt, das dieselben Regeln für einen Strom
  hält
- Ein Test spielt, schließt, verbindet und trennt, während ein anderer Thread
  rendert: Am Ende ist kein Ton offen

## Offene Punkte

- Zwei Verbindungen in einen Eingang sind für die Engine eine Quelle: Geht eine,
  enden die Noten beider
- Beendet die Engine die Noten des Ziels allein, etwa bei einem Ziel, das mit
  dem Transport einen Reset verlangt, hält der Knoten sie weiter
- Ein Mute je Kanal ist nicht gebaut
- Der RealtimeSanitizer lief nicht: Kein Compiler auf dem Entwicklungsrechner
  hat ihn. Der Debug-Watchdog fand keine Allokation im Audio-Thread
