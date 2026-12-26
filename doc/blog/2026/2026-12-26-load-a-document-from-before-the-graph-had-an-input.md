<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Load a document from before the graph had an input

## Motivation

- A graph that gets an audio input refused every document that was saved before: the
  buses did not match. Whoever kept such a document lost what it played
- The levels of a tap in another process did not arrive: `AudTapLevels.fromMessage`
  did not know the count of 64 bits

## Strategy

- A document without inputs says nothing about inputs. Nothing in it listens to them,
  so it fits a graph that has some
- Read a number however wide it came

## Implementation

- `aud_host_load` and `AudGraphFfi.load` take a document whose `inputChannels` are
  empty as one of the graph. Saved again, it names the inputs of the graph. Another
  number of channels is refused as before
- `AudTapLevels.fromMessage` reads `clipped` as an int or as an `AudOscInt64`
- New is `AudRemoteGraph.sendMidi`: a message for one node alone, e.g. to try an
  instrument. New is `aud_host_check_preset`, too: whether a preset fits, without
  applying it

## Result

- Both are tested, the document in C++ and in Dart

## Open Points

- A document with inputs does not load into a graph without
