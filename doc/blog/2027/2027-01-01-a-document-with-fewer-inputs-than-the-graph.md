<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# A document with fewer inputs than the graph

## Motivation

- A graph document names the input and output buses it was written for. A host
  that opens it later may have a graph with more inputs than that
- Until now such a document was refused, unless it named no input at all. A
  saved graph with one input could not be opened in a graph with two, although
  nothing in it asks for the second one

## Strategy

- Match inputs by their place: those a document names are the first ones of the
  graph. Names would be clearer, but no older document has them
- Fill in the rest when the document is loaded, as it already happened for one
  without any input. From then on it is a document of this graph, and an edit
  may connect every input
- Keep the rule for what would be a mistake: more inputs than the graph has,
  other channels, other outputs
- Hold C and Dart to the same rule

## The headless host

| The document names | In a graph with the inputs 2, 2, 1 |
| --- | --- |
| nothing, `[]` | loads |
| `[2]`, `[2, 2]` | loads, its inputs are the first ones |
| `[2, 2, 1]` | loads |
| `[1]`, `[2, 1]` | refused, other channels |
| `[2, 2, 1, 2]` | refused, more inputs |

- `aud_host_load` checks that the inputs of the document are the beginning of
  those of the graph, and then gives the document all of them
- A connection is still checked against the inputs the document names. One from
  an input it leaves out is an error, although the graph has that input: the
  document contradicts itself
- `aud_host_save` and `aud_host_describe` write all inputs of the graph

## The graph in Dart

- `AudGraph.load` follows the same rule
- It now looks at every connection that starts at the graph, before it creates a
  node. It only did so for a document without inputs

## Result

- The C interface did not change; its comments say the rule
- New tests in C++ and in Dart load documents with fewer, with equal, with more
  and with other inputs, and with a connection from an input they do not name
- All 274 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Open Points

- A render call still brings all inputs or none. Who has some of them only puts
  silence into the others
- A document with more inputs than the graph is refused. There is no way to open
  it with the inputs that fit
- A connection that leads from an input of the graph straight to its output
  stays when another document is loaded. That was so before and is not repaired
  here
