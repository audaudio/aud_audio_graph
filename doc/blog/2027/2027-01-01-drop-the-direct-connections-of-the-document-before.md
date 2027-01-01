<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Drop the direct connections of the document before

## Motivation

- The headless host replaces a graph document while the graph plays. What the
  document before brought has to be gone afterwards
- One thing stayed: a connection from an input of the graph straight to an
  output. The input was then heard beside the new document
- With an input of 1.0 and a new document that leads it through a mixer at half
  level, the output was 1.5 instead of 0.5. An event went out twice, once
  through the new nodes and once past them

## Cause

- `aud_host_load` removed the nodes of the document before and left it to the
  graph to drop their connections with them
- A connection from the graph to the graph belongs to no node, so nothing
  removed it. That holds for audio and for events
- `aud_host_edit` was right all along: it looks for connections that are gone
  although both their ends stay, and removes those one by one

## Strategy

- Use the rule of the edits for a load too, instead of writing a second one
- Cut only what the new document does not name. A connection that both documents
  have is never touched, so it cannot click and no note is lost on it
- Cut inside the transaction of the load. When the document is refused after
  that, the rollback takes the cut back with everything else

## The headless host

| The document before | The new document | The direct connection |
| --- | --- | --- |
| has it | does not name it | fades out, its events stop |
| has it | names it too | plays on without a gap |
| has it | is refused | plays on without a gap |
| got it by an edit | does not name it | fades out, its events stop |

- The way out and the way in overlap as they do for nodes: the direct audio
  fades out while the new way fades in
- Inputs and outputs are told apart by bus. Of two direct connections only the
  one goes that the new document leaves out

## The graph in Dart

- `AudGraph.load` did not change. It knows no document before: it adds the nodes
  and connections of a document to what the graph has and takes nothing away. In
  a graph that has some already all of them stay, not only the direct ones

## Result

- The C interface did not change; the comment of `aud_host_load` names the rule
- Five new native tests: three failed before the repair, two hold what has to
  stay - a connection that both documents name, and a refused document
- All 279 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Open Points

- A note that is held through a direct event connection while that connection is
  cut gets no note off at the output of the graph: the key is released when the
  way is gone. An edit that disconnects it has done the same so far. A node in
  between closes its notes and hands the note offs on
