<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Add a pan and a tap that holds its peak

## Motivation

- A mixer page needs two things the graph did not have: a control that places
  a sound between left and right, and a meter that shows every peak.
- `tapMeter` reads the last block only. A display redraws every 16 ms, a block
  lasts 3 ms: four of five blocks were never seen, and a short peak got lost.
- Whoever wanted a held peak, an average or an overload light had to compute
  them from samples that arrive too late and with gaps.

## Strategy

- Measure where every sample passes: on the audio thread, inside the tap.
- Keep what was there. `readTap` and `tapMeter` answer as before, bit for bit.
- Offer the levels twice, to be asked for or to be sent, because one reader and
  many readers need different things.
- Write the pan as an ordinary node of the package, with a ramp.

## The tap becomes an ordinary node

- The tap was a special case inside the engine: its own kind of job, its own
  state. It is now a node like the others, so it can have parameters and take
  messages.
- Its samples and its meter of the last block did not change, and no test that
  was there was edited for this step.

## The levels

- `tapLevels` returns per channel the highest sample since the last call, the
  RMS over 300 ms, a held peak and the number of clipped samples.
- The held peak stays for `hold` seconds and then falls by 20 dB per second.
- `limit` is the level a sample counts as clipped from; the message `/clear`
  sets the count to 0.
- The numbers do not depend on the block size: the sums close every 10 ms of
  signal, not at the end of a block.
- Reading starts the next peak, so a tap has one reader.

## The levels as messages

- With `interval` above 0 the tap sends `/levels` per channel, at most 60 times
  a second. `AudTapLevels.fromMessage` reads them.
- That suits several listeners, or a listener without a clock of its own. For
  many taps polling is better, since all answers share one queue.

## The pan

- `aud.graph.pan` moves a mono signal at constant power, 3 dB down in the
  middle; at the ends the other side is exactly 0.
- A stereo signal is balanced: one side fades, the other stays, and the middle
  changes nothing.
- A mono source stays mono only with `inputChannels: const [1]`. Otherwise the
  graph spreads it to both sides first, and the pan sees stereo.

## Proof

- Native tests against numbers calculated a second time in the test, for blocks
  of 1 to 512 frames, under the address, the undefined behaviour, the realtime
  and the thread sanitizer.
- A golden render of a pan that sweeps; the goldens that were there did not
  change.
- The example app shows a meter that moves.

## Open Points

- A document that sets the new parameters of a tap does not load in an engine
  before 1.2.0.
- The times of the held peak are chosen after common meters; how they feel with
  music is still to be judged by eye and ear.
- The levels are sample peaks. Peaks between the samples are not calculated.
