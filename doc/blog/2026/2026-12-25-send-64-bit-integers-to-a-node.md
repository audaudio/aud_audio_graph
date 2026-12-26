<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Send 64-bit integers to a node

## Motivation

- A message to a node carries integers of 32 or 64 bits. From Dart only the
  value decided: every `int` that fits went out with 32 bits.
- A node that takes 64 bits for an argument got a type it does not know.

## Strategy

- Follow the type of the argument: `AudOscInt64` of `aud_audio_core` states the
  width.
- Change the conversion to the native argument and nothing else.

## The conversion

- `AudOscInt64` becomes an `AUD_ARG_INT64`, whatever its value.
- A plain `int` goes as before: 32 bits if it fits, else 64.
- An integer of 64 bits in an answer of a node arrives as a plain `int`.

## Dependency updates

- `aud_audio_core` 1.1.0 has `AudOscInt64`.

## Proof

- A test reads the native argument of `AudOscInt64(5)` and of `5`. No test that
  was there changed.

## Open Points

- None.
