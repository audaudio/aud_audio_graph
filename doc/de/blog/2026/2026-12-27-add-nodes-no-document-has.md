<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Knoten anlegen, die kein Dokument enthält

## Motivation

- Wer einen Graphen ändert, während er spielt, braucht manchmal einen Knoten nur
  für einen Moment: einen Rekorder, einen Pegel, ein Instrument zum Ausprobieren
- Ein solcher Knoten gehörte zum Dokument wie jeder andere. Ein Dokument, das in
  dem Moment gespeichert wurde, nannte ihn und seine Datei und lud nicht, wo die
  Datei oder ihr Ordner fehlte

## Strategie

- Die Änderung, die einen Knoten anlegt, sagt, dass er vorübergehend ist, nicht
  das Dokument: Keines enthält einen, also bleibt das Schema, wie es ist
- Der Knoten spielt wie jeder andere. Nur das Gespeicherte lässt ihn weg
- Wer ändert, erfährt, ob ein Speichern jetzt etwas anderes schreiben würde

## Vorübergehende Knoten im Headless Host

- `{"op": "create", "node": {...}, "temporary": true}` legt einen an
- `aud_host_save` schreibt weder den Knoten noch seine Verbindungen. Es hält ihn
  auch nicht an, um seinen Zustand zu lesen
- `aud_host_describe` nennt alle Knoten, denn es zeigt, was der Graph ist
- `aud_host_is_temporary` sagt, welche vorübergehend sind,
  `aud_host_changed_document`, ob die letzten Änderungen etwas geändert haben,
  das gespeichert wird
- Ein anderes Dokument nimmt vorübergehende Knoten mit, wie den Rest des Graphen

## Dateien

- Eine Datei, die für einen vorübergehenden Knoten kam, wird auch nicht
  gespeichert und geht mit ihm
- Sobald eine Änderung sie einem Knoten gibt, der gespeichert wird, gehört sie
  zum Dokument. Ein Preset eines solchen Knotens findet sie nicht
- Eine Datei, die das Dokument für später hatte, etwa für ein Preset, geht nicht
  verloren, wenn sie nur ausprobiert wurde

## AudRemoteGraph

- `createNode(..., isTemporary: true)` legt einen vorübergehenden Knoten im
  anderen Prozess an, `isTemporary(node)` erkennt einen
- `toDocument` lässt sie weg, samt ihren Dateien
- Die andere Seite nennt ihre vorübergehenden Knoten mit jedem Dokument. Eine
  ältere tut das nicht und bekommt einen gewöhnlichen Knoten: Sie würde die
  Änderung sonst ablehnen

## Ergebnis

- Native Tests vergleichen das gespeicherte Dokument davor, währenddessen und
  danach: Es ist Byte für Byte dasselbe

## Offene Punkte

- `AudGraph` und sein `toDocument` kennen keine vorübergehenden Knoten: Eine
  App, die den Graphen ihres eigenen Prozesses speichert, entfernt sie selbst
