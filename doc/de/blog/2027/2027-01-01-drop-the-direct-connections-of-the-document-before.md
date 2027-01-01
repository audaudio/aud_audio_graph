<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Die direkten Verbindungen des vorigen Dokuments lösen

## Motivation

- Der Headless Host tauscht ein Graph-Dokument aus, während der Graph spielt. Was
  das vorige Dokument mitbrachte, muss danach weg sein
- Eines blieb: eine Verbindung von einem Eingang des Graphen direkt zu einem
  Ausgang. Man hörte den Eingang dann neben dem neuen Dokument
- Bei einem Eingang von 1,0 und einem neuen Dokument, das ihn mit halbem Pegel
  über einen Mixer führt, kam 1,5 heraus statt 0,5. Ein Event ging zweimal
  hinaus, einmal durch die neuen Nodes und einmal an ihnen vorbei

## Ursache

- `aud_host_load` entfernte die Nodes des vorigen Dokuments und überließ es dem
  Graphen, mit ihnen ihre Verbindungen zu lösen
- Eine Verbindung vom Graphen zum Graphen gehört zu keinem Node, also löste sie
  niemand. Das gilt für Audio und für Events
- `aud_host_edit` machte es schon immer richtig: Es sucht Verbindungen, die weg
  sind, obwohl ihre beiden Enden bleiben, und löst sie einzeln

## Strategie

- Die Regel der Änderungen auch für das Laden nehmen, statt eine zweite zu
  schreiben
- Nur lösen, was das neue Dokument nicht nennt. Eine Verbindung, die beide
  Dokumente haben, wird nie angefasst, also knackt sie nicht, und keine Note geht
  auf ihr verloren
- In der Transaktion des Ladens lösen. Wird das Dokument danach noch abgelehnt,
  nimmt der Rollback auch das zurück

## Der Headless Host

| Das vorige Dokument | Das neue Dokument | Die direkte Verbindung |
| --- | --- | --- |
| hat sie | nennt sie nicht | blendet aus, ihre Events enden |
| hat sie | nennt sie auch | spielt ohne Lücke weiter |
| hat sie | wird abgelehnt | spielt ohne Lücke weiter |
| bekam sie durch eine Änderung | nennt sie nicht | blendet aus, ihre Events enden |

- Der alte und der neue Weg überlappen wie bei Nodes: Das direkte Audio blendet
  aus, während der neue Weg einblendet
- Eingänge und Ausgänge werden nach Bussen unterschieden. Von zwei direkten
  Verbindungen geht nur die, die das neue Dokument weglässt

## Der Graph in Dart

- `AudGraph.load` hat sich nicht geändert. Es kennt kein voriges Dokument: Es fügt
  die Nodes und Verbindungen eines Dokuments zu dem hinzu, was der Graph hat, und
  nimmt nichts weg. In einem Graphen, der schon welche hat, bleiben alle, nicht
  nur die direkten

## Ergebnis

- Die C-Schnittstelle hat sich nicht geändert; der Kommentar von `aud_host_load`
  nennt die Regel
- Fünf neue native Tests: Drei schlugen vor der Reparatur fehl, zwei halten fest,
  was bleiben muss - eine Verbindung, die beide Dokumente nennen, und ein
  abgelehntes Dokument
- Alle 279 nativen Tests bestehen unter AddressSanitizer mit
  UndefinedBehaviorSanitizer, RealtimeSanitizer und ThreadSanitizer

## Offene Punkte

- Eine Note, die über eine direkte Event-Verbindung gehalten wird, während diese
  gelöst wird, bekommt am Ausgang des Graphen kein Note-off: Die Taste wird
  losgelassen, wenn der Weg schon weg ist. Eine Änderung, die sie trennt, tat das
  bisher auch. Ein Node dazwischen schließt seine Noten und reicht die Note-offs
  weiter
