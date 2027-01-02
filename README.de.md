# aud_audio_graph

[English](README.md) | Deutsch

[![CI](https://github.com/audaudio/aud_audio_graph/actions/workflows/quick_check.yaml/badge.svg)](https://github.com/audaudio/aud_audio_graph/actions/workflows/quick_check.yaml)

Audio-Graph-Engine der Audanika Audio Engine: C++-Render-Programme, Scheduler, Transport, Headless Host; Dart-Graph-API.

Teil der Audanika Audio Engine; geplant in
[aud_audio_pm](https://github.com/audaudio/aud_audio_pm).

## Motivation

- Die Pakete der Audanika Audio Engine brauchen eine Engine, die einen
  Graphen aus Nodes auf dem Realtime-Thread rendert, gebaut auf den
  Verträgen von `aud_audio_core` (Schritt S2 des Plans): der ABI, der
  Node-Vtable, dem Timing-Vertrag und dem OSC-Nachrichtenmodell.
- Eine App bearbeitet den Graphen, während er spielt. Die Engine nimmt
  diese Änderungen in Transaktionen an und lässt den Realtime-Thread das
  kompilierte Programm an einem Blockanfang übernehmen, mit Fades und
  Tails statt Klicks.
- Der Audio-Thread darf nie allozieren, blockieren oder verwerfen, was ihm
  versprochen wurde. Queues mit festen Kapazitäten lehnen ab, statt zu
  verwerfen, und ein Debug-Watchdog und die Sanitizer der nativen Tests
  beweisen es.
- Plugin-Shells und Offline-Werkzeuge betreiben Graphen ohne Dart: Der
  Headless Host lädt ein Graph-Dokument, wendet seine Presets an und
  rendert es über dieselbe C-API.

## Installation

Das Paket ist nicht auf pub.dev veröffentlicht. Füge es als
Git-Abhängigkeit hinzu, aufgelöst über sein Versions-Tag:

```yaml
dependencies:
  aud_audio_graph:
    git:
      url: git@github.com:audaudio/aud_audio_graph.git
      tag_pattern: "{{version}}"
    version: ^1.2.0
```

## Usage

Rendere die Referenzkette Oszillator → Filter → Gain → Ausgang offline,
so wie es die App in `example/` tut:

```dart
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';

void main() {
  final graph = AudGraphFfi(maxFrames: 256, outputChannels: const [1]);
  final osc = graph.createNode('aud.graph.oscillator', name: 'osc');
  final filter = graph.createNode(
    'aud.graph.filter',
    name: 'filter',
    inputChannels: const [1],
    outputChannels: const [1],
  );
  final gain = graph.createNode(
    'aud.core.gain',
    name: 'gain',
    inputChannels: const [1],
    outputChannels: const [1],
  );
  graph.setParam(filter, 'cutoff', 500);
  graph.setParam(gain, 'gain', 0.8);
  graph.transaction((tx) {
    tx.connect(osc, filter);
    tx.connect(filter, gain);
    tx.connect(gain, graph.io);
  });
  graph.start();
  final output = AudOfflineRenderer(graph).render(frames: 4800);
  graph.stop();
  final peak = output.single.single
      .map((v) => v.abs())
      .reduce((a, b) => a > b ? a : b);
  print('Peak of the rendered chain: ${peak.toStringAsFixed(3)}');
  graph.dispose();
}
```

Es gibt aus:

```text
Peak of the rendered chain: 0.291
```

Die Beispiel-App zeigt außerdem die bewegten Pegel eines Taps und listet die
Node-Typen des Graphen mit ihren Parametern.

## Grenzen

- Die Engine implementiert ABI 0.4 von `aud_audio_core`; in Major 0
  müssen die Minors von Engine und Nodes exakt übereinstimmen.
- `aud_audio_graph.dart` kompiliert für das Web, aber nur als Interface
  `AudGraph`; die Engine selbst läuft auf nativen Plattformen über
  `aud_audio_graph_ffi.dart`.
- Event-Quellen nehmen heute externes MIDI; OSC- und Link-Produzenten
  folgen später.
- Die Grenzen eines Graphen: höchstens 64 Event-Quellen
  (`AUD_GRAPH_MAX_EVENT_SOURCES`); Nachrichten an Nodes mit höchstens 16
  Argumenten und 1000 Bytes; eine Vorausschau des Schedulers von 10 s;
  ein Tail von höchstens 10 s für entfernte Nodes; Note-Tracker mit 256
  Noten pro Node, alle Event-Eingänge zusammen; 288 Noten und Pedale pro
  Node, die mit der Verbindung enden, über die sie kamen, wobei eine, die zwei
  Verbindungen spielen, doppelt zählt; ein Bereich von
  3 × `max_events_per_block` + 768
  Einträgen für die Events, die die Nodes in einem Block emittieren -
  darüber hinaus werden sie verworfen und gezählt.
- Offline-Renders zählen in der Render-Last nicht.

## Dokumentation

- [Die C-API](src/aud_audio_graph.h) in `src/aud_audio_graph.h`
- [Das JSON-Schema des Graph-Dokuments](doc/schemas/aud_graph_document.schema.json)
- [Der Blog dieses Repos](doc/blog)
- [Der Plan der Audanika Audio Engine](https://github.com/audaudio/aud_audio_pm)
  in `aud_audio_pm`

## Wie es funktioniert

### Was das Paket enthält (ABI 0.4, Tickets 19 und 25)

Die Engine hinter `src/aud_audio_graph.h`, gebaut auf den Verträgen von
`aud_audio_core` (Schritt S2 des Plans):

- Persistente Node-Instanzen mit stabilen Handles und unveränderliche
  Render-Programme (graph-001, graph-003): Der Control-Thread bearbeitet
  die Topologie in Transaktionen, ein Commit kompiliert ein Programm —
  topologische Ordnung, Feedback-Nodes geteilt in Leser und Schreiber,
  Latenzausgleich mit Low-Latency-Ausnahme, Puffer nach Lebensdauer
  wiederverwendet — und der Realtime-Thread übernimmt es am nächsten
  Blockanfang und bestätigt die Revision. Entfernte Verbindungen blenden
  über 5 ms aus, neue blenden ein, entfernte Nodes rendern ihren Tail
  (höchstens 10 s), bevor sie freigegeben werden. Eine entfernte
  Event-Verbindung, allein oder mit dem Node, von dem sie kam, beendet die Noten
  und löst die Sustain- und Sostenuto-Pedale, die über sie gingen, in einen Node
  oder aus dem Graphen hinaus, außer sie ist vor dem nächsten Block wieder da.
  Was etwas anderes in denselben Eingang spielt, klingt weiter, auch dieselbe
  Note. Die Events, die ein entfernter Node in seinem Tail spielt, erreichen
  niemanden.
- Der Realtime-Vertrag (interop-002): eine Parameter- und eine Event-Queue
  mit festen Kapazitäten, die ablehnen statt zu verwerfen, ein Budget pro
  Block, ein zeitgeordneter Scheduler mit 10 s Vorausschau für Events in
  Sample-, Host- oder Beat-Zeit, die Vorab-Zustellung um die Pfadlatenz,
  das Zurücknehmen nach ID, ID-Bereich oder Node von allem, dessen Zeit noch nicht
  gekommen ist - auch von einem Event, das genau in dem Block fällig ist,
  der den Aufruf übernimmt -, späte Events am Blockanfang in der
  Reihenfolge ihrer Zeiten gespielt oder verworfen, die Events eines
  Offsets in der Reihenfolge, in der sie kamen - Note-Offs zuerst,
  Note-Ons zuletzt -, auch die eines Render-Requests (Ticket 37), von zwei
  Werten eines Parameters der zuletzt gesetzte, klingende Noten je
  Event-Eingang geführt und beim Ausscheiden, beim Stopp und beim Reset
  geschlossen, oder für einen Eingang mit `aud_graph_close_notes`, und je
  Verbindung, mit der sie enden,
  verlustbehaftete Taps, ein Benachrichtigungs-Thread, der den
  Control-Thread weckt. Was ein Node vor einem Stopp oder Reset aus dem Graphen
  hinaus oder an andere Nodes gab, endet ebenfalls, auch eine selbst begonnene
  Note und ein Pedal: Der Node kann es in seinem nächsten Process-Aufruf beenden,
  den Rest beendet die Engine mit dem Block danach. Was etwas anderes in denselben
  Eingang spielt, klingt weiter. Was vom Event-Eingang des Graphen direkt zu seinem
  Ausgang ging, endet mit dem ersten Block nach einem Stopp oder Prepare des
  Graphen, nicht mit dem Transport.
- Der Lebenszyklus (lifecycle-001): created, prepared, running,
  suspended, stopped, disposed; ein erneutes Prepare für eine neue
  Abtastrate oder Blockgröße.
- Zeit (time-001): Die Host-Zeiten des Streams speisen den Filter des
  Cores, ohne sie eine synthetisierte Host-Zeit, der interne Transport mit
  Segmenten pro Block (Start, Stopp, Seek, Tempo, Taktart, Loop) und
  registrierte Transport-Provider; der Snapshot eines Plugin-Hosts hat
  Vorrang.
- Die Render-Funktion von plugin-002, `aud_graph_render`, mit Host-Bussen
  und Events - eine Anfrage ohne die Eingangsbusse liest dort Stille -, und der Offline-Renderer über einer virtuellen Zeitachse.
- Die Referenzknoten `aud.graph.oscillator`, `aud.graph.mixer`,
  `aud.graph.filter`, `aud.graph.channel_split`, `aud.graph.feedback`,
  `aud.graph.tap`, `aud.graph.pan`, `aud.graph.note_map` und
  `aud.graph.note_merge`; `aud.core.gain` des Cores registriert die
  Dart-Seite.
  `aud.graph.channel_split` gibt jede Channel-Voice-Nachricht seines
  Event-Eingangs an den Event-Ausgang ihres MIDI-Kanals weiter, `ch1` bis
  `ch16`, und jedes andere Event an `ch1` - etwa um pro MIDI-Kanal eines
  Plugin-Hosts ein eigenes Instrument zu spielen. Er deklariert
  `AUD_NODE_CAP_PASSES_EVENTS`, und die Engine behandelt jeden Knoten mit
  dem Flag gleich, etwa `aud.midi.input` und `aud.midi.output`: Die
  Knoten dahinter verfolgen die Noten, die er ihnen gibt, 256 pro Knoten,
  und schließen sie bei einem Stopp oder einem Prepare, je einmal; die
  Engine verwirft ihm kein Note-On, schließt die Noten, die er aus dem
  Graphen gab, auf den Ausgängen, auf denen sie gingen, 256 pro Knoten,
  und gibt ihm, wenn er entfernt wird, die Note-Offs der Noten, die er
  nahm, soweit sein eigener Tracker von 256 Noten sie hält. Die Events,
  die die Knoten in einem Block emittieren, teilen sich einen Bereich so
  groß wie die Event-Tabelle des Blocks, 3 × `max_events_per_block` + 768
  Einträge: Ein Event belegt einen Eintrag pro Verbindung, über die es
  geht, jenseits des Bereichs wird es verworfen und gezählt.

### Pan, Taps und Verstärkungen

- `aud.graph.pan` setzt ein Signal mit dem gerampten Parameter `pan`, -1
  bis 1, zwischen links und rechts: einen Mono-Eingang mit konstanter
  Leistung, in der Mitte auf beiden Seiten 3 dB leiser; einen
  Stereo-Eingang als Balance, bei der die Seite, von der sich der Klang
  entfernt, leiser wird und die andere bleibt. Eine Mono-Quelle liest er nur
  als Mono, wenn er mit `inputChannels: const [1]` erzeugt wird; mit den
  üblichen zwei Kanälen verteilt der Graph die Quelle vorher auf beide
  Seiten.
- `aud.graph.tap` reicht sein Audio durch und zeigt es dem Control-Thread.
  `aud_graph_tap_read` liest die jüngsten Samples, `aud_graph_tap_meter` den
  Pegel des letzten Blocks, `aud_graph_tap_levels` das, was eine
  Pegelanzeige zeigt, pro Kanal: das höchste Sample seit dem letzten Lesen,
  sodass keine Spitze dazwischen verloren geht; den RMS der letzten 300 ms;
  eine gehaltene Spitze, die `hold` Sekunden steht (0 bis 10, sonst 1,5) und
  dann um 20 dB pro Sekunde fällt; und die Zahl der Samples ab `limit` (-20
  bis 0 dBFS, sonst 0). Die Nachricht `/clear` setzt diese Zahl auf 0 und
  verwirft die gehaltene Spitze.
- Die Pegel eines Taps fragt ein einziger Leser ab: Mit dem Lesen beginnt
  die nächste Spitze. Mehrere Leser nehmen stattdessen die Nachrichten: Mit
  `interval` über 0 (höchstens 1 s, mindestens 1/60 s) schickt der Tap in
  diesem Takt `/levels` pro Kanal - der Reihe nach den Kanal, die Spitze, den
  RMS, die gehaltene Spitze und die Zahl der übersteuerten Samples. Bei mehr
  als acht Taps ist Abfragen besser: Die Antworten aller Knoten teilen sich
  eine Queue der Größe `reply_capacity`.
- Ein Dokument, das `hold`, `limit` oder `interval` eines Taps setzt, lehnt
  eine Engine vor 1.2.0 ab, denn sie kennt sie nicht.
- Verstärkungen: `aud.core.gain` geht bis +6 dB, `aud.graph.mixer` bis
  +12 dB pro Eingang und +12 dB für sein `master`, zusammen +24 dB. Ein Fader
  bis +10 dB passt also auf eine Eingangsverstärkung des Mixers: `gain0` =
  3,16.

### Der Noten-Filter

`aud.graph.note_map` (`AudNoteMap` in Dart) gibt das MIDI gewählter Kanäle
(`channels`) weiter, von den Noten nur die von `low_key` bis `high_key`, um
`shift` Halbtöne verschoben, und legt mit `channel_out` alles auf einen Kanal.
Note-off, Druck und Pedal folgen dem, was gedrückt wurde: Eine gehaltene Note
endet dort, wo sie begann, auch wenn sich ein Parameter ändert. Was sich zwei
Kanäle danach teilen, Taste oder Pedal, endet mit dem letzten. All Notes Off
beendet die Noten seines Kanals dort, wo sie klingen, und läuft nicht weiter,
solange dort ein anderer Kanal spielt. Noten jenseits der
Tasten 0 bis 127 entfallen; Events ohne Kanal laufen unverändert durch.

### Das Zusammenführen von Noten

Mit `aud.graph.note_merge` (`AudNoteMerge` in Dart) spielen mehrere Quellen ein
Ziel, etwa einen Sampler, und ein Ton, den mehrere von ihnen spielen, klingt
einmal. Jede Quelle spielt einen eigenen Event-Eingang, `in1` bis `in64`; der
Knoten hat einen Event-Ausgang und kein Audio.

- Von einem Ton - Gruppe, Kanal und Taste, in beiden Arten von MIDI - geht das
  erste Note-on hinaus und das letzte Note-off. Dazwischen schlägt das Note-on einer anderen Quelle den
  Ton neu an, ein Note-off und das Note-on am selben Sample, oder es entfällt:
  `retrigger` ist eine Maske der MIDI-Kanäle, die neu anschlagen, ab Werk alle.
- Ein Eingang hält einen Ton oder nicht: Zwei Note-ons eines Eingangs enden mit
  einem Note-off. Das Note-off eines Eingangs, der den Ton nicht hält, entfällt,
  solange ein anderer ihn hält; hält ihn keiner, läuft es durch.
- All Sound Off, All Notes Off und die Modi, die es einschließen, beenden die
  Töne ihres Kanals für jeden Eingang und laufen durch. Alles andere läuft
  unverändert durch, auch die Pedale: Ein Pedal, das eine Quelle hebt, ist für
  alle oben.
- Ein Event zählt an dem Sample, an dem es klingt. An einem Sample kommt das
  Note-off, das eine laufende Note beendet, zuerst, wenn die Control-Seite, ein
  Host oder eine Event-Quelle es geschickt hat; bei dem, was andere Knoten
  emittieren, der Knoten, der zuerst läuft.
- Eine Quelle, die geht, beendet, was ihr Eingang hielt, und nicht mehr: eine
  Event-Quelle mit ihrem Release, eine entfernte Verbindung, ein entfernter
  Knoten oder ein Eingang, den `aud_graph_close_notes` schließt.
- Der Knoten hält höchstens 256 laufende Noten, alle Eingänge zusammen, wie
  jeder Knoten; für mehr, oder für mehr als 64 Quellen, kommt ein zweiter vor
  einen Eingang.
  Was das Ziel am Knoten vorbei spielt, zählt er nicht.
- Beendet die Engine die Noten des Ziels allein - weil es sich beim Stopp des
  Transports zurücksetzt oder bei gehaltenen Noten neu dahinter kam -, hält der
  Knoten sie weiter, bis ihre Note-offs kommen.

### Die Ressourcen des Prozesses (Ticket 25)

Die Graphen eines Prozesses teilen sich, was die Pakete für ihre Assets
brauchen (lifecycle-002), über die Host-API von ABI 0.4:

- Zwei Worker-Threads mit einer lock-freien Task-Queue, in die der
  Control-Thread, die Worker und der Audio-Thread Tasks stellen dürfen.
  Ein Graph zählt die Tasks seiner Nodes: Wird er zerstört, wartet er auf
  sie, nicht auf die anderer Graphen. `aud_tasks_wait_idle` wartet auf
  jeden Task des Prozesses; ein Offline-Render wartet so vor seinem ersten
  Block und nach jedem Block, damit er sich genau wiederholt.
- Loads mit IDs: Ein Node öffnet einen Load in `set_string`, das seine ID
  zurückgibt, meldet den Fortschritt und beendet ihn mit einem Ergebnis -
  fertig, fehlgeschlagen mit einer Meldung oder abgebrochen. Ein Graph
  behält die laufenden Loads und die letzten 64 (`aud_graph_loads`,
  `aud_graph_load_info`, `aud_graph_cancel_load`, `aud_graph_wait_loads`)
  und meldet sie als `AUD_NOTIFY_LOAD`; ein Fortschritt, der noch wartet,
  weicht dem nächsten. Das Entfernen eines Nodes bricht seine Loads ab,
  und ein Load, den sein Node laufen lässt, endet als abgebrochen.
- Ein Sample-Cache-Budget für den Prozess, standardmäßig 256 MB
  (`aud_cache_set_budget`, `aud_cache_budget`): Pakete registrieren ihre
  Caches und melden ihre Bytes; hält der Prozess mehr, bittet ein Worker
  den größten Cache, freizugeben, was niemand nutzt, das am längsten
  Ungenutzte zuerst. Ein kleineres Budget kürzt sofort. `aud_cache_usage`
  füllt ein `AudCacheUsage` mit den Caches, dem Budget, den Bytes, den
  Kürzungen und den Workern.
- Meldungen eines Nodes aus dem Audio-Thread, pro Block summiert in
  `AUD_NOTIFY_DIAGNOSTIC`, z. B. ein Stream, der nicht nachkam. Ein
  Control-Aufruf der Host-API im Audio-Thread ist eine Verletzung, die der
  Watchdog als `AUD_GRAPH_VIOLATION_CONTROL` zählt.
- Nachrichten an Nodes (osc-002): `aud_graph_send_message` kopiert eine
  OSC-Nachricht mit höchstens 16 Argumenten und 1000 Bytes
  (`AUD_GRAPH_MAX_MESSAGE_ARGS`, `AUD_GRAPH_MESSAGE_BYTES`) in einen der
  `message_capacity` Slots des Graphen (`AudGraphConfig`) und stellt sie
  als `AUD_EVENT_MESSAGE`-Event zu, geordnet mit den anderen Events. Die
  Antworten des Nodes, in denselben Grenzen, warten in einer Queue von
  `reply_capacity` auf `aud_graph_take_messages`, angekündigt durch
  `AUD_NOTIFY_MESSAGE`; eine Antwort jenseits der Grenzen oder der Queue
  zählt in `messages_dropped` von `AudGraphStats`.
- Die Engine liest den Tail eines Nodes bei jedem Commit, damit ein Tail
  dem folgen kann, was der Node geladen hat.

### Event-Quellen (Ticket 26)

Externes MIDI - später auch OSC und Link - erreicht den Audio-Thread über
Event-Quellen (interop-003, midi-003): eine lock-freie Queue von
UMP-Paketen mit Host-Zeitstempeln pro Produzent, auf dem Control-Thread
für einen committeten Node angelegt und vom Realtime-Thread in jedem Block
geleert, nach dem Scheduler und vor den Events des Hosts.

- `aud_graph_create_event_source` nimmt eine `AudEventSourceConfig` - den
  Ziel-Node und sein Event-Inlet, die Kapazität (auf eine Zweierpotenz
  aufgerundet, höchstens 2^20, 4096 als Default), die Timing-Policy und
  die Latenz C -; höchstens `AUD_GRAPH_MAX_EVENT_SOURCES` (64) pro Graph.
- Timing: unter `AUD_SOURCE_TIMING_FIXED` klingt ein Paket zu seinem
  Zeitstempel plus C am Ausgang, um den Lead seines Pfads vorgezogen;
  unter `AUD_SOURCE_TIMING_IMMEDIATE` spielt es am Anfang des Blocks, der
  es leert, und trägt `AUD_EVENT_FLAG_LIVE`. Ein Paket, dessen Zeit hinter
  dem Block liegt, bleibt in der Queue (peek und pop); eines, das seine
  Zeit verpasst hat, spielt am Blockanfang und zählt als spät mit seiner
  Verspätung; die Policy des Graphen, späte Events zu verwerfen, gilt
  hier nicht. Ein Zeitstempel vor dem seines Vorgängers wird angehoben und
  gezählt; kein Lookahead wird geprüft, damit Offline-Produzenten
  funktionieren. `max_events_per_block` begrenzt, was alle Quellen
  zusammen pro Block liefern oder verwerfen; der Rest folgt in
  Reihenfolge.
- `aud_event_source_push` nimmt ein Paket von einem bis vier Wörtern von
  jeweils einem Produzenten-Thread; `aud_event_source_attach` und
  `_detach` übergeben die Quelle von einem Produzenten an den nächsten
  (CAS auf ein Token, `AUD_GRAPH_ERROR_BUSY`, solange ein anderer
  angemeldet ist). Eine volle Queue weist den Push ab; ein Note-off, das
  nicht mehr passt, löst Release aus.
- `aud_event_source_release`, von jedem Thread: vor dem nächsten Leeren
  wird die Queue geräumt - Note-offs und Controller am Blockanfang,
  Note-ons verworfen und gezählt -, dann schließen die Noten des
  Event-Eingangs, den die Quelle spielt, auch eine, die noch auf ein geparktes
  Ziel wartet, und CC64 = 0 und CC66 = 0 heben die Pedale, die sie geliefert
  hat; die Noten der anderen Eingänge des Ziels klingen weiter. Ein entfernter
  Ziel-Node bekommt die Pedal-offs mit seinen Note-offs.
- `aud_graph_destroy_event_source` zieht die Quelle zurück; der
  Realtime-Thread gibt die Noten frei und lässt beim nächsten Block los
  (`AUD_NOTIFY_SOURCE_DONE`), `aud_graph_take_notifications` gibt sie
  frei. Ein Node, den eine lebende Quelle anspricht, bleibt, bis die Quelle
  freigegeben ist.
- `aud_event_source_stats`: pushed, rejected, delivered, late mit der
  größten Verspätung, dropped, reordered, releases, die größte
  Lieferverzögerung (Push-Zeit minus Zeitstempel, auf dem
  Produzenten-Thread), das zuletzt gelieferte Paket mit seinem
  Zeitstempel, ein Histogramm der Lieferverzögerung (50 µs bis 25 ms) und
  eines der Zeit von Eingang bis Ausgang (0,25 ms bis 256 ms), jeweils mit
  Überlauf-Bin.
- `aud_graph_timing` ist das Timing des letzten Blocks für die
  Control-Seite: Sample-Position und ihre gefittete Ausgabezeit, Frames,
  die vom Stream gemeldete Ausgabelatenz, die längste Periode zwischen
  zwei Renders seit dem letzten Reset des Zeitfilters (offline: der
  längste Block), die nominelle Periode, die Resets und ein Histogramm der
  Perioden (100 µs bis 51,2 ms mit Überlauf-Bin, ein Zähler pro Render,
  Reset mit dem Zeitfilter) - was eine Bridge für C = P + L + m braucht.
  Die längste Periode ist eine Diagnose, eine einzelne Lücke beim Start
  verdirbt sie; P ist ein hohes Perzentil (p99,9) des Histogramms. Der
  Realtime-Thread zählt ein Bin mit einem relaxed add, das Histogramm wird
  nach dem Snapshot der übrigen Felder gelesen.

### Die Render-Last (Ticket 29)

Wie viel seines Blocks der Audio-Thread braucht, für einen Last-Regler,
der die Stimmen unter dem hält, was das Gerät rechtzeitig rendert:

- Jeder Live-Render hält seinen Anteil am Block fest - seine Renderzeit
  über der Zeit, die seine Frames bei der Samplerate dauern, die beiden
  Zahlen, die auch die Overload-Diagnose vergleicht - in einem lock-freien
  Ring der letzten `AUD_GRAPH_LOAD_RENDERS` (1024) Renders. Ein
  64-Bit-Atomic pro Slot hält den Anteil, die Frames und ein Tag des
  Render-Index; ein Leser braucht so kein Seqlock und hört an einem Slot
  auf, den der Audio-Thread inzwischen überschrieben hat. Offline-Renders
  zählen nicht.
- `aud_graph_render_load` liest eine `AudGraphLoad` über die neuesten
  Renders, deren Frames ein Fenster bei der Samplerate abdecken
  (`window_ns` <= 0: der ganze Ring): die Renders, ihre Frames und ihre
  Dauer, den nach Frames gewichteten mittleren Anteil, das 99. Perzentil
  nach Nearest Rank, den größten Anteil sowie die Live-Renders und
  Overloads seit dem Anlegen des Graphen. Von jedem Thread außer dem
  Audio-Thread; ohne Allokation.
- Derselbe Aufruf liest die Last des Gerätepuffers (`buffer_frames`): Ein
  Stream, dessen Puffer mehrere Renders fasst, spielt weiter, wenn ein
  Render länger als sein Block dauert und die nächsten aufholen, und
  setzt aus, wenn die Renders, die einen Puffer füllen, länger dauern als
  er reicht. Ein Lauf ist ein Render mit den älteren davor, bis ihre
  Frames den Puffer erreichen; `buffer_p99`, `buffer_max` und
  `buffer_overloads` gelten über die Läufe des Fensters. Das Galaxy Tab S4
  rendert 47 Stimmen ohne Xrun bei einem p99 von 1,29 pro Render
  (Ticket 29).
- `aud_graph_reset_stats` lässt die Messung in Ruhe, damit Tests und Tools
  die Zähler zurücksetzen, während ein Regler sie liest.

### Der Headless Host (Ticket 20)

Die C-API `aud_host_*` betreibt einen Graphen ohne Dart, so wie es die
Plugin-Shells tun (plugin-002):

- `aud_host_load` prüft ein ganzes Graph-Dokument - Typen, IDs, Busse,
  Parameter, String-Schlüssel, State-Versionen, Assets auf der Platte,
  Parameter-IDs - und legt erst dann die Nodes an, wendet ihre Presets an
  und verbindet sie in einer Transaktion; ein abgelehntes Dokument ändert
  nichts. Das vorige Dokument geht mit seinen Nodes und seinen Verbindungen,
  auch mit denen von einem Eingang des Graphen direkt zu einem Ausgang; eine,
  die beide nennen, spielt weiter.
- Ein Dokument darf weniger Eingangsbusse nennen, als der Graph hat, oder keinen: Es
  entstand, bevor der Graph die übrigen hatte. Die genannten sind die ersten, mit
  denselben Kanälen, nur sie dürfen darin Verbindungen haben, und gespeichert wird es
  mit allen Eingängen des Graphen. `AudGraph.load` nimmt es ebenso. Seine Ausgänge
  müssen passen.
- Presets wirken in der Reihenfolge Strings, State-Blob, Parameter - die
  Strings in der Reihenfolge der String-Schlüssel des Nodes -; der Host
  behält jeden Parameterwert. Ein String, der einen Load startet, ist in
  Ordnung: Der Host wartet mit `aud_host_wait_loads` auf die Loads eines
  Dokuments. `aud_host_save` schreibt das Dokument mit den aktuellen
  Parametern, Strings und State-Blobs zurück.
- Assets: Die Tabelle `assets` des Dokuments ordnet IDs Pfaden zu, ein
  String `asset:<id>` erreicht den Node als aufgelöster Pfad;
  `aud_host_set_asset_path` verknüpft neu.
- Stabile Parameter-IDs: FNV-1a über `<Node-ID>/<Parameter-ID>` mit
  gelöschtem obersten Bit; kollidierende Dokumente werden abgelehnt.
- `aud_host_latency` und `aud_host_tail` (`aud_graph_output_tail`);
  `aud_host_render` und `aud_graph_render_host` übergeben dem Host die
  Events, die der Graph an seinen Event-Eingang sendet, und nehmen ein
  Freewheel-Flag.
- `aud_graph_node_save_state` und `aud_graph_node_load_state` parken einen
  Node eines laufenden Graphen für den Aufruf; seine Events warten auf seinen
  nächsten Block, in der Reihenfolge ihrer Zeiten. Ein Stopp des Graphen, oder
  einer, der den Node zurücksetzt, nimmt die wartenden Noten heraus.

Dart kapselt ihn als `AudHost`; `AudGraph` hat `saveState`, `loadState`,
`addAsset`, `assetPath`, `outputTail` und schreibt die State-Blobs in
seine Dokumente:

```dart
final host = AudHost(graph, baseDirectory: presetFolder);
host.loadDocument(document);                            // validated, then one transaction
final cutoff = AudHost.paramIdOf('filter', 'cutoff');   // stable across versions
host.setParam(cutoff, 1200);
final state = host.save();                              // the whole state as JSON
final info = AudHost.inspect(state);                    // buses and counts, no graph

graph.addAsset(const AudGraphAsset(id: 'piano', path: 'piano.sfz'),
    baseDirectory: presetFolder);                       // strings name it asset:piano
final blob = graph.saveState(gainNode);                 // parks a running node
graph.loadState(gainNode, blob);
print(graph.outputTail);                                // AudGraph.infiniteTail if endless
```

Das Dokument lässt sich ändern, während es spielt. `aud_host_edit` nimmt eine
Liste von Änderungen - Knoten anlegen und entfernen, verbinden und trennen,
dasselbe für Events, Parameter, Texte und Dateien - und wendet sie als eine
Transaktion an: Erst wird alles geprüft, und eine Liste mit einer unpassenden
Änderung ändert nichts. Ein Wert, den eine volle Warteschlange ablehnt, fehlt und
wird mit dem Platz seiner Änderung genannt; das Dokument ist immer das, was der
Graph spielt, und nennt für einen Parameter den Wert seines spätesten Events.
`aud_host_save` schreibt danach das
geänderte Dokument, `aud_host_describe` dasselbe ohne die Zustandsdaten und ohne
einen Knoten anzuhalten. Mit `resolve_path` in `AudHostOptions` gibt das
Programm einem Ort einen Namen, etwa `shared:piano.sfz`, den das Dokument behält.

```dart
final result = host.edit([
  {'op': 'create', 'node': {'id': 'low', 'type': 'aud.graph.filter'}},
  {'op': 'connect', 'from': 'osc', 'to': 'low'},
  {'op': 'param', 'node': 'low', 'param': 'cutoff', 'value': 400},
]);
print(result.revision);                                 // adopted with a later block
```

Ein Knoten kann nur vorübergehend da sein, etwa ein Rekorder oder eine Vorschau:
Mit `'temporary': true` neben `node` in seiner Änderung `create` spielt er wie
jeder andere, aber `aud_host_save` lässt ihn weg, samt seinen Verbindungen und den
Dateien, die mit ihm kamen. `aud_host_changed_document` sagt, ob die letzten
Änderungen etwas geändert haben, das gespeichert wird, `aud_host_is_temporary`,
welche Knoten vorübergehend sind; `aud_host_describe` nennt alle.

### Eine Schnittstelle für einen Graphen hier und anderswo

`AudGraphClient` ist der Teil eines Graphen, mit dem eine App ihren Klang baut:
Knoten, Transaktionen, Parameter, Texte, Nachrichten. `AudGraph` erfüllt ihn für
den Graphen dieses Prozesses, `AudRemoteGraph` für einen in einem anderen Prozess,
etwa in einem Plugin, über einen `AudGraphLink`, der JSON in beide Richtungen
trägt. Code gegen `AudGraphClient` läuft auf beiden.

```dart
final graph = await AudRemoteGraph.open(link);
final filter = graph.createNode('aud.graph.filter', name: 'filter');
final revision = graph.transaction((tx) => tx.connect(filter, graph.io));
await graph.adopted(revision);                          // or throws what the other side refused
graph.errors.listen(print);                             // errors nobody awaited
```

Der entfernte Graph antwortet aus seiner Kopie des Dokuments und prüft Typen,
Busse und Bereiche, bevor er sendet. Was die andere Seite ablehnt, wird
zurückgenommen; die Änderungen dahinter bleiben. Als Zeit kennt er nur die
Sample-Position des anderen Graphen. Einen Fehler, den erst das Übersetzen
findet, etwa einen Kreis, liefert `adopted`; `AudGraph` wirft ihn aus
`transaction`.

`sendMidi` spielt eine MIDI-Nachricht auf einem Knoten allein: an dem
Event-Eingang, der Sample-Position und unter der Id, die es nennt, oder am ersten
Eingang im nächsten Block. `cancel` nimmt zurück, was wartet, `closeNotes`
beendet, was an einem Eingang klingt. Schließt die Verbindung, beendet die andere
Seite gehaltene Noten, jede an ihrem Eingang, und was vorausgeschickt war, klingt
nicht mehr:

```dart
final merge = graph.createNode(AudNoteMerge.typeId, name: 'merge');
// ... connected to an instrument and adopted
graph.sendMidi(merge, [0x90, 60, 100], port: 3, at: AudTimestamp.sample(96000), id: 7);
graph.cancel(id: 7);                                    // it never sounds
graph.closeNotes(merge, port: 3);                       // the other inputs go on
print(graph.playsInputs);                               // false with an older version there
```

Einen Knoten, den der Editor nur für sich braucht, legt er mit `isTemporary` an.
Kein Dokument enthält ihn, weder das, das die andere Seite speichert, noch
`toDocument`, und die andere Seite entfernt ihn, wenn die Verbindung endet, wie
auch immer das geschieht:

```dart
final level = graph.createNode('aud.graph.tap', name: 'level', isTemporary: true);
graph.transaction((tx) => tx.connect(graph.io, level));
print(graph.isTemporary(level));                        // false with an older version there
```

### Der Realtime-Vertrag unter Test

Die nativen Tests in `test/native` laufen unter dem Address- und dem
Undefined-Behaviour-Sanitizer, unter Clangs RealtimeSanitizer, wenn ein
Compiler auf der Maschine ihn hat (LLVM aus Homebrew auf macOS; eine Probe
beweist, dass der Lauf eine Allokation im Audio-Thread fängt), und unter
dem Thread-Sanitizer. Stresstests prüfen Queue-Überlauf, späte Events,
eine Transaktion vor jedem Block mit Klick-Detektor, Routenwechsel bei
klingenden Noten, vollen Scheduler und Note-Tracker und einen Stream, der
auf eigenem Thread rendert. Ein Test, der exakte Abstände zwischen Renders
braucht, stellt die Render-Uhr selbst (`AUD_GRAPH_TEST_CLOCK`, nur in den
nativen Tests an), so dass weder ein Sanitizer noch eine ausgelastete
Maschine verschiebt, was er misst. Der Debug-Watchdog zählt Allokationen, Frees
und Log-Aufrufe im Audio-Thread - in einer App die der eigenen Bibliothek
des Graphen und jeden Aufruf der Host-API; `AudGraphFfi.watchdogEnabled`
und `watchdogViolations` lesen ihn. Er ist in den nativen Tests
eingeschaltet und in einer App, die Folgendes setzt:

```yaml
hooks:
  user_defines:
    aud_audio_graph:
      watchdog: true
```

### Dart-API

`aud_audio_graph.dart` ist plattformneutral und kompiliert für das Web
(web-001): `AudGraph` ist ein Interface, dessen Factory auf nativen
Plattformen ein `AudGraphFfi` erzeugt. `aud_audio_graph_ffi.dart` ergänzt
`AudGraphFfi` mit `pointer` und `hostApi`, den Render-Einstieg
`aud_graph_render`, den Headless Host, den Offline-Renderer und
WAV-Dateien.

```dart
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';

final graph = AudGraphFfi(sampleRate: 48000, maxFrames: 256, outputChannels: [2]);
final osc = graph.createNode('aud.graph.oscillator', name: 'osc');
final filter = graph.createNode('aud.graph.filter', name: 'filter');
graph.setParam(filter, 'cutoff', 800);                  // before the first commit: at once
final revision = graph.transaction((tx) {
  tx.connect(osc, filter);
  tx.connect(filter, graph.io);                          // graph.io is the graph itself
});
graph.start();
await graph.adopted(revision);                           // the realtime thread runs it
graph.fadeOutput(audible: false);                        // over fadeFrames; the graph renders on
print(graph.outputAudible);                              // what was asked for last
graph.sendEvent(osc, noteOn, at: AudTimestamp.beat(4));  // scheduled, pre-delivered by its lead
graph.closeNotes(osc);                                   // ends what sounds at its input 0
graph.transport(const AudTransportRequest.start());
graph.notifications.listen((n) => ...);                  // revisions, diagnostics, events, loads
graph.readTap(tap, frames: 512);                         // the recent signal of a tap node
final levels = graph.tapLevels(tap);                     // per channel: peak, rms, held, clipped
graph.sendMessage(tap, AudTap.clear);                    // forgets the clipped samples
graph.setParam(pan, AudPan.pan, -0.5, rampFrames: 240);  // half way to the left

final wav = AudOfflineRenderer(graph).renderWav(frames: 48000);
AudWavFile.write('out.wav', wav);

final document = graph.toDocument(name: 'Demo');         // JSON, schema in doc/schemas
final copy = AudGraph.fromDocument(document);       // an AudGraphFfi

final id = graph.setString(sampler, 'sfz_file', path);   // a load on a worker
final load = await graph.loadEnded(id);                  // AudLoad: result, progress, time
print(graph.loads);                                      // the running loads, the last 64 ended
print(graph.loadOf(id)?.message);                        // why it failed, what it could not do
graph.cancelLoad(id);                                    // false once it ended
graph.waitLoads(timeout: const Duration(seconds: 5));    // blocks: tests and offline renders
graph.sendMessage(sampler, AudOscMessage('/num_regions'));
graph.sendMessage(node, AudOscMessage('/x', [const AudOscInt64(5)])); // 64 bits, not 32
graph.messages.listen((m) => print(m.arguments));        // AudNodeMessage: the node's answers
print(graph.stats.messagesDropped);                      // answers beyond the limits or the queue
graph.cacheBudget = 128 << 20;                           // of the process
print(graph.cacheUsage.bytes);                           // AudCacheUsage
graph.waitTasks();                                       // every task of the process
host.waitLoads();                                        // the loads of the host's document

final source = graph.createEventSource(sampler,         // ticket 26: one producer at a time
    timing: AudSourceTiming.fixed, latencyNs: 27000000);
source.attach(1);                                        // the producer's token, before its first push
source.push(packet.words, hostTimeNs: AudClock.nowNs()); // false when the queue is full
source.latencyNs = 30000000;                             // C, from the next block on
source.release();                                        // notes off, pedals up
source.detach(1);                                        // after the last push; the next producer attaches
print(source.stats.latencyP99Ns);                        // percentiles of the histograms
print(graph.timing.periodP999Ns);                        // P of C = P + L + m
final gauge = graph.renderLoad();                        // ticket 29: the last second
print('${gauge.mean} ${gauge.p99} ${gauge.max}');        // shares of the block, 1 = all of it
print(gauge.overloadsTotal);                             // never reset, unlike graph.stats
print(graph.renderLoad(bufferFrames: 384).bufferP99);    // over a device buffer
print(graph.eventSources);                               // the live sources of the graph
source.address;                                          // for a native producer, with
AudEventSourceFfi.pushFunctionAddress;                   // the push, release and size functions
source.dispose();                                        // AudSourceDoneNotification follows
```

Die Benachrichtigungen tragen `AudLoadNotification` für die Loads und
`AudMessageNotification` für die Antworten eines Blocks; `AudGraphOptions`
setzt `messageCapacity` und `replyCapacity`.

`graph.send(command)` nimmt die typisierten Kommandos des Cores und
`graph.handleOsc(message)` die OSC-Nachrichten von osc-001; DSP-Pakete
registrieren ihre Node-Typen mit `graph.hostApi`; ein Stream von
`aud_audio_io` ruft `aud_graph_render` mit `graph.pointer` als
User-Pointer auf, so wie es `AudEngine` von `aud_audio` tut.

## Status

Die API folgt Semantic Versioning; die Änderungen jeder Version stehen im
[Changelog](CHANGELOG.md). Die Engine implementiert ABI 0.4 von `aud_audio_core`.

## Mitwirken

Folge dem [Develop Guide](doc/guides/develop-guide.md), dem
[Dart Code Guide](doc/guides/code-guide-dart.md) und dem
[Dart Test Guide](doc/guides/test-guide-dart.md).

`dart test` deckt die Dart-Seite ab und startet `scripts/test-native.js`,
das die nativen Tests von `test/native` unter jedem Sanitizer baut und
ausführt, den die Maschine hat (`--no-sanitize`, `--no-rtsan`, `--no-tsan`
und `--rtsan` wählen aus). Das Golden-Rendering in `test/goldens` wird mit
`UPDATE_GOLDENS=1` aktualisiert.

Die C-API steht in `src/aud_audio_graph.h`; die Bindings erzeugt
`dart run ffigen --config ffigen.yaml` neu.

## Lizenz

MIT — siehe [LICENSE](LICENSE).
