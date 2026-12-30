<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Events bis zum Block zurücknehmen und ordnen

## Motivation

- Der Graph verspricht, dass jede zugestellte Note endet und dass ein Event zu
  seiner Zeit spielt, wenn es niemand zurücknimmt. Drei Fälle brachen das
  Versprechen
- Sie sind selten und enden gleich: Ein Ton klingt, den niemand wollte, oder er
  bleibt stehen, bis ihn etwas anderes beendet

## Strategie

- Jeder Fehler bekam einen nativen Test, der ihn zeigt, bevor sich an der Engine
  etwas änderte
- Zwei der drei betreffen einen geparkten Knoten: Während der Control-Thread
  seinen Zustand speichert oder lädt, lassen die Blöcke den Knoten aus, und
  seine Events warten auf seinen nächsten Block
- Neben den Einzelfällen stehen zwei Zufallstests. Einer vergleicht einen
  Knoten, der immer wieder geparkt wird, mit einem, der es nie ist

## Ein Event, das im Block des Aufrufs fällig ist

- Der Control-Thread sendet eine Note für Sample 100 und nimmt sie sofort
  zurück. Beides erreicht die Engine im Block von 64 bis 128. Das Event kam in
  diesen Block, bevor der Aufruf gelesen war, und der suchte nur, was auf einen
  späteren wartet. Die Note klang
- Jetzt liest der Block zuerst die Aufrufe. Ein Event, das vor einem passenden
  Aufruf gesendet wurde, fällt weg, bevor es einen Platz bekommt. Es bleibt
  nichts davon: Es schließt keine Note, und der Host sieht es nie
- Ein Event ohne Zeit wartet nicht und spielt weiterhin. So bleibt ein sofort
  gesendetes Note-off vor einem Aufruf sicher, der alles zurücknimmt

## Events, die auf einen geparkten Knoten warteten

- Sie kommen alle am Anfang seines nächsten Blocks an, und dort sortierte die
  Engine sie wie Events eines Augenblicks, nach dem Senden. Ein Note-off, das
  vor seinem Note-on, aber für später gesendet wurde, kam zuerst, und der Ton
  blieb stehen
- Jetzt behalten sie die Reihenfolge ihrer Zeiten und kommen vor allem anderen
  in diesem Block. Das gilt auch für das, was ein Knoten davor weitergibt

## Die Freigabe einer Event-Quelle

- Geht eine Quelle, beendet die Engine die Noten an ihrem Eingang. Sie kannte
  die, die der Knoten schon hatte, aber keine, die noch auf den geparkten Knoten
  wartete. Die begann danach, und niemand beendete sie mehr
- Jetzt beendet die Freigabe auch sie, mit einem Note-off direkt dahinter
- Eine Freigabe hält an, wenn die Tabelle des Blocks voll ist, und läuft im
  nächsten weiter. Das bleibt so: Ein Test füllt die Tabelle und zählt jedes
  Note-off

## Ergebnis

- 13 neue native Tests unter dem Address-, dem Realtime- und dem
  Thread-Sanitizer. Was die bestehenden erwarten, ist unverändert
- Die C-API und die Dart-API sind gleich geblieben

## Offene Punkte

- Alle zugleich verspätete Events sortiert die Engine weiterhin nach dem
  Senden. Das passiert, wenn der Stream nach vorn springt
- Ein Stopp des Graphen beendet keine Note, die auf einen geparkten Knoten
  wartet
- Ein Parameter, der bei geparktem Knoten gesetzt wurde, kann einen
  überschreiben, der direkt nach dem Aufruf gesetzt wurde
