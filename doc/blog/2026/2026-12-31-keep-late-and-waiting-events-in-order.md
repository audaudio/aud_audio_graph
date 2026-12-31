<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Keep late and waiting events in order

## Motivation

- An event can reach its node behind its time: the stream jumps, the control
  thread is late, or the state of the node is saved or loaded just then and the
  node is parked for it
- Three faults of the graph showed in such moments. A tone stayed or began after
  a stop, and a parameter kept an old value

## Strategy

- Look for the cause of each fault and for other cases of the same cause: ten
  came together
- Write the tests first, and compare random runs with one that is in time
- Leave everything as it is for a node that gets its events in time

## Late events

- A late event goes to the start of the block and keeps how far behind it is, in
  frames. That orders sample, host and beat times among each other
- Late events come before those of the block, behind the note offs of a stop or
  a reset. The first note off by time ends a running note, whenever it was sent
- The same holds for events that are not late but nearer than the lead of their
  node

## A stop while notes wait

- When the graph stops or prepares, or the transport stops or seeks and resets
  the node, the notes that wait for a parked node are taken out. They never
  sound
- What sounds gets one note off, also when an earlier one was among those that
  waited. For that the graph keeps apart which notes a node really got
- Controllers and parameters that wait stay

## Two values of a parameter

- A value without a ramp is set by a call at once, as before. When an event for
  the same parameter is still on its way, the value follows as an event too, in
  its place, so that the one set last holds
- The event may be a ramp, a change that waited or is late, or one in the buffer
  of a node with a fixed block size

## Result

- 273 native tests pass under the address and undefined behaviour, the realtime
  and the thread sanitizer. 21 of them are new, and 18 of those fail with 1.7.0
- One test changed: it wanted every note sent during a state call to arrive, and
  a seek now takes out those that wait. It counts controllers instead
- A random test found a fault in the first version of the repair: a stop took
  out the note off of a running note

## Open Points

- Events that are late when they are sent and leave the graph straight to its
  own event output come in the order they were sent
- When the table of a block is full, the event that repeats a parameter value is
  dropped and counted like any other
- Nothing of this was built on Windows yet
