<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Add nodes no document has

## Motivation

- Who edits a graph while it plays sometimes needs a node for a moment only: a
  recorder, a level, an instrument to try
- Such a node was part of the document like any other. A document saved in that
  moment named it and its file, and did not load where the file or its folder
  was missing

## Strategy

- The edit that creates a node says that it is temporary, not the document: no
  document has one, so the schema stays what it is
- The node plays like any other. Only what is saved leaves it out
- Whoever edits learns whether a save would write something else now

## Temporary nodes in the headless host

- `{"op": "create", "node": {...}, "temporary": true}` creates one
- `aud_host_save` writes neither the node nor its connections. It does not park
  the node to read its state either
- `aud_host_describe` has all nodes, since it shows what the graph is
- `aud_host_is_temporary` tells which are temporary, `aud_host_changed_document`
  whether the last edits changed what is saved
- Loading another document takes temporary nodes along, like the rest of the
  graph

## Assets

- An asset that came for a temporary node is not saved either, and goes with it
- As soon as an edit lets a node that is saved name it, it belongs to the
  document. A preset of such a node does not find it
- An asset the document had for later, e.g. for a preset, is not lost when it
  was only tried

## AudRemoteGraph

- `createNode(..., isTemporary: true)` creates a temporary node in the other
  process, `isTemporary(node)` tells one
- `toDocument` leaves them out, with their files
- The other side names its temporary nodes with every document. One of an older
  version does not, and gets an ordinary node: it would refuse the edit
  otherwise

## Result

- Native tests compare the saved document before, during and after: it is the
  same, byte for byte

## Open Points

- `AudGraph` and its `toDocument` do not know temporary nodes: an app that saves
  the graph of its own process removes them itself
