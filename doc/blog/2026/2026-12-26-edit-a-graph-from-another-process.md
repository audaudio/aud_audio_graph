<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Edit a graph from another process

## Motivation

- The headless host loads a document and plays it. To change a node meant to load
  a new document, which ends every tone
- Code that builds sound with `AudGraph` works in one process only
- No node filtered keys or shifted notes

## Strategy

- Let every edit go through the headless host: it owns the ids, the checks and
  the document it saves
- Check a whole list of edits on a copy before the graph is touched
- Put the part of `AudGraph` that builds sound into an interface of its own, and
  let one suite of tests hold for both graphs

## Edits of the headless host

- `aud_host_edit` takes a JSON list: create, remove, connect, disconnect, events,
  param, string, asset. It is one transaction
- An edit may use what one before it made. A node can be removed and created again
  under its id in one list
- A list with one edit that does not fit changes nothing. A value a full queue
  refuses is left out; `aud_host_refused_edits` names its place
- Lists that set values only commit nothing
- An asset goes with its last use, so that a document names no file nobody plays
- `aud_host_describe` writes the document without the state blobs, for a reader
  that must not park a node

## AudGraphClient and AudRemoteGraph

- `AudGraphClient`: nodes, transactions, parameters, strings, messages, the
  document
- `AudRemoteGraph` keeps a copy of the document, checks types, buses and ranges
  before it sends, and returns at once
- What the other side refuses is taken back; edits behind it stay
- `adopted` completes when the audio thread over there renders the change

```mermaid
flowchart LR
  A[app code] --> C[AudGraphClient]
  C --> G[AudGraph]
  C --> R[AudRemoteGraph] -- JSON --> H[aud_host_edit]
```

## The note map

- `aud.graph.note_map` takes chosen channels and keys, shifts them and can put them
  on one channel
- It keeps what a note on became until its note off. The pitches a MIDI 2.0 note
  carries shift with it

## Proof

- Two graphs render sample for sample the same after 200 random edits, one live,
  one loaded from the saved document, for blocks of 64 and 1,000 frames
- 1,000 lists of edits while a thread renders, under the thread sanitizer
- 20 random runs of notes and parameter changes leave no note open
- 11 tests hold for `AudGraph` and `AudRemoteGraph` without a condition on the kind

## Open Points

- A cycle is found by the compiler only: `AudRemoteGraph` reports it with
  `adopted`, `AudGraph` throws it from `transaction`
