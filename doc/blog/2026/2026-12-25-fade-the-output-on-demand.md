<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Fade the output on demand, render without an input

## Motivation

- Whoever replaces the stream behind a graph cuts its signal. The cut is heard
  as a click, and the graph had no way to go silent first.
- A graph with input buses refused a render that brought none. A stream
  without an input could therefore not drive it at all.

## Strategy

- Ramp the output buses inside the engine, on the audio thread, where the ramp
  is exact to the frame.
- Read silence where a render brings no input, instead of refusing it.

## The fade

- `fadeOutput(audible: false)` ramps every output bus to silence over
  `fadeFrames` of the options, the same length the graph uses when connections
  change; `fadeOutput(audible: true)` ramps back.
- The call returns at once and takes effect with the next block. A fade that
  turns around goes on from where it is.
- The graph renders on meanwhile: the transport runs, taps and nodes without
  an output see their signal.
- `outputAudible` tells what was asked for last, so that two callers do not
  undo each other.
- A `prepare` ends a fade that is under way, since its frames belong to the old
  rate.

## The missing input

- A request with no input buses at all is valid for any graph; its nodes read
  zeros.
- A request with a wrong number of buses or channels is refused as before.

## Proof

- Native tests of the ramp frame by frame, across block borders and with a
  turn in the middle, under the address, the undefined behaviour, the realtime
  and the thread sanitizer.
- The 165 tests of the package pass; no test that was there was changed for it.

## Open Points

- The fade is linear. That is enough for a change of the stream; a musical
  fade belongs into a node.
