<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Take back and order events to the block

## Motivation

- The graph promises that every note it delivers ends, and that an event plays
  at its time unless it is taken back. Three cases broke that promise
- They are rare and end in the same way: a tone sounds that nobody asked for, or
  one stays until something else ends it

## Strategy

- Each fault got a native test that shows it before the engine was touched
- Two of the three concern a node that is parked: while the control thread saves
  or loads its state, the blocks leave the node out, and its events wait for its
  next block
- Two random tests stand beside the cases. One compares a node that is parked
  again and again with one that never is

## An event due in the block of the call

- The control thread sends a note for sample 100 and takes it back at once. Both
  reach the engine in the block from 64 to 128. The event was put into that
  block before the call was read, and the call looked only at what waits for a
  later one. The note sounded
- Now the block reads the calls first. An event sent before a call that names it
  is gone before it is placed, so nothing is left of it: it closes no note, and
  the host never sees it
- An event without a time does not wait and still plays. So a note off sent at
  once stays safe from a call that takes back everything

## Events that waited for a parked node

- They all arrive at the start of the node's next block, and the engine sorted
  them there like events of one moment, by when they were sent. A note off sent
  before its note on, for a later time, came first, and the tone stayed
- Now they keep the order of their times and go before everything else in that
  block. This holds as well for what a node in front hands on

## The release of an event source

- When a source goes, the engine ends the notes at its input. It knew those the
  node had received, not one that still waited for the parked node. That one
  began afterwards, with nobody left to end it
- Now the release ends it too, with one note off right behind it
- A release stops when the table of the block is full and goes on in the next
  one. That is still so: a test fills the table and counts every note off

## Result

- 13 new native tests under the address, the realtime and the thread sanitizer.
  What the existing ones expect is unchanged
- The C API and the Dart API are the same

## Open Points

- Events that are late, all at once, are still sorted by when they were sent.
  This happens when the stream jumps ahead
- A stop of the graph does not end a note that waits for a parked node
- A parameter set while a node is parked can win over one set right after the
  call
