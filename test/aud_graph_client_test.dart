// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:test/test.dart';

import 'helpers/aud_graph_client_suite.dart';

// The suite runs for `AudRemoteGraph` in aud_remote_graph_test.dart.
void main() {
  Future<GraphSubject> local() async {
    final graph = AudGraphFfi(
      listen: false,
      maxFrames: 256,
      outputChannels: const [1],
    );
    addTearDown(graph.dispose);
    graph.start();
    return (
      graph: graph,
      engine: graph,
      settle: () async {
        for (var i = 0; i < 4; i++) {
          AudOfflineRenderer(graph).render(frames: 256);
          graph.pump();
          await Future<void>.delayed(Duration.zero);
        }
      },
    );
  }

  testAudGraphClient('AudGraph', local);
}
