<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Einen Graphen aus einem anderen Prozess ändern

## Motivation

- Der Headless Host lädt ein Dokument und spielt es. Einen Knoten zu ändern hieß,
  ein neues Dokument zu laden, und das beendet jeden Ton
- Code, der mit `AudGraph` Klang baut, läuft nur in einem Prozess
- Kein Knoten filterte Tasten oder verschob Noten

## Strategie

- Jede Änderung läuft durch den Headless Host: Ihm gehören die IDs, die Prüfungen
  und das Dokument, das er speichert
- Eine ganze Liste wird an einer Kopie geprüft, bevor der Graph berührt wird
- Der Teil von `AudGraph`, der Klang baut, wird eine eigene Schnittstelle; eine
  Testsuite gilt für beide Graphen

## Änderungen im Headless Host

- `aud_host_edit` nimmt eine JSON-Liste: anlegen, entfernen, verbinden, trennen,
  Events, Parameter, Texte, Dateien. Sie ist eine Transaktion
- Eine Änderung darf nutzen, was eine davor angelegt hat. Ein Knoten lässt sich in
  einer Liste entfernen und unter seiner ID neu anlegen
- Eine Liste mit einer unpassenden Änderung ändert nichts. Ein Wert, den eine volle
  Warteschlange ablehnt, fehlt; `aud_host_refused_edits` nennt seinen Platz
- Listen, die nur Werte setzen, übersetzen nichts neu
- Eine Datei geht mit ihrer letzten Verwendung, damit ein Dokument keine nennt, die
  niemand spielt
- `aud_host_describe` schreibt das Dokument ohne Zustandsdaten, für Leser, die
  keinen Knoten anhalten dürfen

## AudGraphClient und AudRemoteGraph

- `AudGraphClient`: Knoten, Transaktionen, Parameter, Texte, Nachrichten, das
  Dokument
- `AudRemoteGraph` hält eine Kopie des Dokuments, prüft Typen, Busse und Bereiche
  vor dem Senden und kehrt sofort zurück
- Was die andere Seite ablehnt, wird zurückgenommen; Änderungen dahinter bleiben
- `adopted` ist fertig, wenn der Audio-Thread drüben die Änderung rendert

## Der Noten-Filter

- `aud.graph.note_map` nimmt gewählte Kanäle und Tasten, verschiebt sie und kann
  sie auf einen Kanal legen
- Er merkt sich bis zum Note-off, was aus einem Note-on wurde. Die Tonhöhen einer
  MIDI-2.0-Note wandern mit

## Nachweis

- Zwei Graphen klingen nach 200 zufälligen Änderungen Sample für Sample gleich, der
  eine live, der andere aus dem gespeicherten Dokument geladen, mit Blöcken von 64
  und 1.000 Frames
- 1.000 Listen, während ein Thread rendert, unter dem Thread-Sanitizer
- 20 zufällige Läufe aus Noten und Parameterwechseln lassen keine Note offen
- 11 Tests gelten für `AudGraph` und `AudRemoteGraph` ohne Bedingung auf die Art

## Offene Punkte

- Einen Kreis findet erst das Übersetzen: `AudRemoteGraph` meldet ihn mit
  `adopted`, `AudGraph` wirft ihn aus `transaction`
