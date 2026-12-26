// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_core/aud_audio_core.dart';

import 'aud_graph_document.dart';
import 'aud_graph_node.dart';
import 'aud_graph_transaction.dart';
import 'aud_node_message.dart';

// #############################################################################
/// The part of a graph that builds sound: nodes, connections, settings and
/// messages. An app that writes its sound code against this interface runs it
/// on the graph of its own process, an `AudGraph`, and on the graph of a
/// plugin instance in another one, an `AudRemoteGraph`.
///
/// What belongs to the engine itself - the lifecycle, the loads, the taps,
/// event sources - is on `AudGraph` only.
abstract interface class AudGraphClient {
  /// The graph itself as a node: the handle 0. Its input buses are the outputs
  /// of [io], its output buses the inputs.
  AudNode get io;

  /// The registered node types.
  List<AudNodeDescriptor> get nodeTypes;

  /// The live nodes in creation order.
  List<AudNode> get nodes;

  /// The live node named [name], or null; [io] for the graph's own name.
  AudNode? nodeNamed(String name);

  /// The audio connections of the published topology.
  List<AudConnection> get connections;

  /// The event connections of the published topology.
  List<AudEventConnection> get eventConnections;

  /// The parameters known for [node], by id: those set from Dart, and those
  /// of the document it came with.
  Map<String, double> paramsOf(AudNode node);

  /// The string settings known for [node], by id.
  Map<String, String> stringsOf(AudNode node);

  /// Creates an instance of [typeId]; it renders from the next [transaction]
  /// on.
  ///
  /// - [name] the unique name; one made of the handle by default
  /// - [inputChannels], [outputChannels] the channels of each bus; null
  ///   takes the type's defaults
  /// - [delayFrames] the delay of a feedback node; 0 takes the largest block
  /// - [preset] parameters, string settings and state applied at once
  AudNode createNode(
    String typeId, {
    String? name,
    List<int>? inputChannels,
    List<int>? outputChannels,
    int delayFrames = 0,
    AudNodePreset? preset,
  });

  /// Runs [edits] inside a transaction and commits them as one revision;
  /// returns the number to await in [adopted]. When an edit throws, nothing
  /// of the transaction is applied and the error is rethrown.
  int transaction(void Function(AudGraphTransaction transaction) edits);

  /// Completes once the audio thread has adopted the transaction [revision]
  /// or a later one.
  Future<void> adopted(int revision);

  /// Sets a parameter of [node]: [param] is its index or its id. The change
  /// ramps over [rampFrames] and starts at [at], at once by default. A value
  /// outside the range of the parameter is an error: a remote graph throws an
  /// [AudGraphException] for it, a graph of this process leaves it to the
  /// node.
  void setParam(
    AudNode node,
    Object param,
    double value, {
    int rampFrames = 0,
    AudTimestamp at = const AudTimestamp.immediate(),
  });

  /// Applies the string setting [key] (its key or its id) to [node]. A value
  /// `asset:<id>` names an asset of [addAsset]; an unknown one throws an
  /// [ArgumentError]. Returns the id of the load the node started on a worker
  /// thread of this process, or 0.
  int setString(AudNode node, Object key, String value);

  /// Sends [message] to [node], which takes messages: its address is the path
  /// below the node's route. An [id] above zero lets the message be cancelled
  /// while it waits. The answers arrive on [messages].
  void sendMessage(
    AudNode node,
    AudOscMessage message, {
    AudTimestamp at = const AudTimestamp.immediate(),
    int id = 0,
  });

  /// The messages the nodes sent.
  Stream<AudNodeMessage> get messages;

  /// Adds the file [asset]; string settings name it `asset:<id>`.
  void addAsset(AudGraphAsset asset);

  /// The graph as a document named [name].
  AudGraphDocument toDocument({String name = ''});
}
