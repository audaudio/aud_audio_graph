<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Play every input of a node from another process

## Motivation

- A node can have an event input per source since the note merge. A graph in
  another process could play the first one only, at once, and take nothing back
- A second set of tests for notes at several inputs, written on its own, found
  cases in which a note stayed open

## Strategy

- Give the remote graph what the local one has: an input, a time, an id, a way
  to take events back and a way to close an input
- Let the other side say what it can, and never send what it would not
  understand
- Repair the faults in the engine and not in the node: they hold for every node

## Every input of a remote node

- `AudRemoteGraph.sendMidi` takes an event input, a sample position and an id.
  `cancel` takes back what waits, `closeNotes` ends what sounds at an input
- `playsInputs` tells whether the other side can do that. Before one that
  cannot, a call that needs it throws and sends nothing
- When the link closes, the other side ends the held notes, each at its input,
  and what was sent ahead does not sound
- `aud_graph_cancel_ids` takes back a range of ids at once: who keeps a range to
  itself takes back all it sent and nothing of others

## Notes that stayed open

- A note that began in MIDI 2.0 and ended in MIDI 1.0 stayed in the tracker of
  its node until the next stop, and 256 of them left no room for others. The
  tracker counts a note once now, whatever the kind
- A removed node hands on the note offs it gets while it goes. Where a new
  connection makes a circle of its route, the route is given up, and its notes
  end like those of a removed connection
- An input that was closed right after it had struck a running note again got one
  note off for both. The running note ends in front of the new one now

## Result

- 252 native tests pass, also under the address and the thread sanitizer. Five of
  them fail with the engine as it was
- The tests of version 1.6.1 pass, those of the class behind the note merge over
  an adapter: the node does what it did

## Open Points

- Two connections into one input are one source to the engine: when one goes,
  the notes of both end
- The RealtimeSanitizer did not run: no compiler on the development machine has
  it. The debug watchdog found no allocation on the audio thread
- Nothing of this was built on Windows yet
