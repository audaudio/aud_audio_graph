// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of the headless host (plugin-002, ticket 20): loading
// documents with presets and assets, saving and restoring the state, the
// stable parameter ids, latency and tail, the events for the host, and
// every refusal that leaves the graph untouched.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_json.hpp"
#include "aud_test.hpp"
#include "aud_transport.h"

using namespace aud_test_fixture;

namespace {

// A directory with the asset of the reference document.
struct TempDir {
  std::string path;
  std::vector<std::string> files;

  TempDir() {
    const auto dir = std::filesystem::temp_directory_path() /
                     ("aud_host_" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);
    path = dir.generic_string();
    write("song.txt");
  }

  ~TempDir() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }

  void write(const std::string& name) {
    const std::string file = path + "/" + name;
    FILE* handle = std::fopen(file.c_str(), "w");
    if (handle != nullptr) {
      std::fputs("la\n", handle);
      std::fclose(handle);
    }
    files.push_back(file);
  }
};

// The state blob of aud.test.preset: its internal offset.
std::string presetState(float offset) {
  uint8_t bytes[sizeof(float)];
  std::memcpy(bytes, &offset, sizeof(float));
  return aud::base64Encode(bytes, sizeof(bytes));
}

// The reference chain with a preset node and an asset.
std::string referenceDocument(const std::string& state = presetState(0.125f)) {
  return std::string(R"({
  "schema": 1,
  "name": "Reference chain",
  "outputChannels": [1],
  "assets": [{ "id": "song", "path": "song.txt" }],
  "nodes": [
    { "id": "osc", "type": "aud.graph.oscillator",
      "preset": { "schema": 1, "type": "aud.graph.oscillator",
                  "params": { "frequency": 20, "waveform": 2, "amplitude": 0.5 } } },
    { "id": "preset", "type": "aud.test.preset",
      "preset": { "schema": 1, "type": "aud.test.preset", "nodeVersion": 2,
                  "params": { "a": 0.25 },
                  "strings": { "file": "asset:song", "name": "Hello" },
                  "state": ")") +
         state + R"(", "stateVersion": 3 } },
    { "id": "mixer", "type": "aud.graph.mixer",
      "inputChannels": [1, 1, 1, 1, 1, 1, 1, 1], "outputChannels": [1] }
  ],
  "connections": [
    { "from": "osc", "to": "mixer" },
    { "from": "preset", "to": "mixer", "toBus": 1 },
    { "from": "mixer", "to": "graph" }
  ],
  "eventConnections": [{ "from": "graph", "to": "osc" }],
  "transport": { "tempo": 100, "numerator": 3, "denominator": 4,
                 "loopStart": 0, "loopEnd": 4 }
})";
}

AudHost* hostOf(Fixture& f, const TempDir& dir) {
  AudHostOptions options{sizeof(AudHostOptions), dir.path.c_str(), 0, nullptr, nullptr};
  return aud_host_create(f.graph, &options);
}

int32_t load(AudHost* host, const std::string& text) {
  return aud_host_load(host, text.data(), text.size());
}

std::string saved(AudHost* host) {
  size_t size = 0;
  const int32_t probe = aud_host_save(host, nullptr, 0, &size);
  AUD_CHECK(probe == AUD_ERROR_BUFFER_TOO_SMALL);
  std::string text(size + 1, '\0');
  AUD_CHECK(aud_host_save(host, &text[0], text.size(), &size) == AUD_OK);
  text.resize(size);
  return text;
}

bool contains(const char* text, const char* part) {
  return std::strstr(text, part) != nullptr;
}

const aud::Json& at(const aud::Json& list, size_t index) {
  return list.array[index];
}

// A document of a graph with one mono input and output whose input leads straight to its
// output, the audio as well as the events.
const std::string kDirectDocument =
    R"({"schema": 1, "inputChannels": [1], "outputChannels": [1],
        "connections": [{"from": "graph", "to": "graph"}],
        "eventConnections": [{"from": "graph", "to": "graph"}]})";

// The same graph with a node in between: a mixer at half level, an emitter for the events.
const std::string kHalfDocument =
    R"({"schema": 1, "inputChannels": [1], "outputChannels": [1],
        "nodes": [{"id": "mixer", "type": "aud.graph.mixer",
                   "inputChannels": [1, 1, 1, 1, 1, 1, 1, 1], "outputChannels": [1],
                   "preset": {"schema": 1, "type": "aud.graph.mixer",
                              "params": {"master": 0.5}}},
                  {"id": "echo", "type": "aud.test.emitter"}],
        "connections": [{"from": "graph", "to": "mixer"}, {"from": "mixer", "to": "graph"}],
        "eventConnections": [{"from": "graph", "to": "echo"}, {"from": "echo", "to": "graph"}]})";

// The sample that lies farthest from `value`.
float farthestFrom(float value, const std::vector<float>& samples) {
  return *std::max_element(samples.begin(), samples.end(), [&](float a, float b) {
    return std::fabs(a - value) < std::fabs(b - value);
  });
}

// Plays ones into the graph.
void playOnes(Fixture& f) {
  for (auto& channel : f.in) std::fill(channel.begin(), channel.end(), 1.0f);
}

// How often an event that comes in leaves the graph again in the same block.
uint32_t timesHandedOn(Fixture& f, const AudEvent& event) {
  AudEvent out[4];
  AudHostRenderRequest request{};
  AUD_CHECK(f.renderHost(256, out, 4, &request, &event, 1) == AUD_OK);
  for (uint32_t i = 0; i < request.num_output_events; ++i) {
    AUD_CHECK(out[i].words[0] == event.words[0]);
  }
  return request.num_output_events;
}

}  // namespace

// ############################################################################

AUD_TEST(host_loads_a_document_and_applies_presets) {
  TempDir dir;
  Fixture f;
  AudHost* host = hostOf(f, dir);
  AUD_CHECK(host != nullptr && aud_host_graph(host) == f.graph);
  AUD_CHECK(aud_host_create(nullptr, nullptr) == nullptr);
  AudHostOptions bad{4, nullptr, 0, nullptr, nullptr};
  AUD_CHECK(aud_host_create(f.graph, &bad) == nullptr);
  AUD_CHECK(aud_host_graph(nullptr) == nullptr);
  AUD_CHECK(std::string(aud_host_last_error(nullptr)).empty());
  const std::string text = referenceDocument();
  AUD_CHECK(load(host, text) == AUD_OK);
  AUD_CHECK(std::string(aud_host_last_error(host)).empty());
  AUD_CHECK(aud_host_num_nodes(host) == 3);
  const int32_t osc = aud_host_node(host, "osc");
  const int32_t preset = aud_host_node(host, "preset");
  AUD_CHECK(osc > 0 && preset > osc);
  AUD_CHECK(aud_host_node(host, "nothing") == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_node(host, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(std::string(aud_host_node_id(host, preset)) == "preset");
  AUD_CHECK(aud_host_node_id(host, 999) == nullptr);
  AUD_CHECK(aud_host_node_id(nullptr, preset) == nullptr);
  // The preset: the strings, the state blob, the parameters.
  Preset* p = g_lastPreset;
  AUD_CHECK(p->a == 0.25f && p->b == 10.0f && p->offset == 0.125f && p->loads == 1);
  AUD_CHECK(p->file == dir.path + "/song.txt" && p->name == "Hello");
  // The parameters, by stable id.
  AUD_CHECK(aud_host_num_params(host) == 14);
  // FNV-1a with the top bit cleared: pinned, a plugin state depends on it.
  AUD_CHECK(aud_host_param_id("osc", "frequency") == 0x3697a565u);
  AUD_CHECK(aud_host_param_id("mixer", "master") == 0x50c7d2b5u);
  AUD_CHECK(aud_host_param_id("preset", "a") == 0x6ea46fe6u);
  AUD_CHECK(aud_host_param_id(nullptr, "x") == 0 && aud_host_param_id("x", nullptr) == 0);
  const uint32_t frequency = aud_host_param_id("osc", "frequency");
  const int32_t index = aud_host_param_index(host, frequency);
  AUD_CHECK(index >= 0);
  AudHostParam param{};
  param.struct_size = sizeof(AudHostParam);
  AUD_CHECK(aud_host_param(host, static_cast<uint32_t>(index), &param) == AUD_OK);
  AUD_CHECK(param.id == frequency && param.node == osc && param.index == 0);
  AUD_CHECK(std::string(param.node_id) == "osc" && std::string(param.param_id) == "frequency");
  AUD_CHECK(param.descriptor != nullptr && param.descriptor->min_value == 20.0f);
  AUD_CHECK(param.value == 20.0f);
  AUD_CHECK(aud_host_param(host, 99, &param) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_param(host, 0, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_param_index(host, 12345) == AUD_ERROR_NOT_FOUND);
  uint32_t last = 0;
  for (uint32_t i = 0; i < 14; ++i) {
    AUD_CHECK(aud_host_param(host, i, &param) == AUD_OK);
    AUD_CHECK(i == 0 || param.id > last);
    last = param.id;
  }
  float value = 0;
  AUD_CHECK(aud_host_get_param(host, frequency, &value) == AUD_OK && value == 20.0f);
  AUD_CHECK(aud_host_get_param(host, 12345, &value) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_get_param(host, frequency, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_set_param(host, 12345, 1, 0) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_set_param(nullptr, frequency, 30, 0) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_set_param(host, frequency, 2.0f, 0) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_set_param(host, frequency, std::nanf(""), 0) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_set_param(host, frequency, 30.0f, 0) == AUD_OK);
  AUD_CHECK(aud_host_get_param(host, frequency, &value) == AUD_OK && value == 30.0f);
  AUD_CHECK(aud_host_get_param(nullptr, frequency, &value) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_param_index(nullptr, frequency) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_param(nullptr, 0, &param) == AUD_ERROR_INVALID_ARGUMENT);
  const uint32_t a = aud_host_param_id("preset", "a");
  AUD_CHECK(aud_host_set_param(host, a, 0.3f, 0) == AUD_OK);
  AUD_CHECK(aud_host_latency(host) == 0 && aud_host_tail(host) == 0);
  AUD_CHECK(aud_host_latency(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_tail(nullptr) == 0);
  // The chain renders: the square wave plus the preset node's a + offset.
  aud_graph_start(f.graph);
  f.render(256);
  AUD_CHECK_NEAR(f.out[0][100], 0.5 + 0.3 + 0.125, 1e-6);
  // The nodes in document order.
  AUD_CHECK(aud_host_node_at(host, 0) == osc && aud_host_node_at(host, 1) == preset);
  AUD_CHECK(aud_host_node_at(host, 3) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_node_at(nullptr, 0) == AUD_ERROR_INVALID_ARGUMENT);
  const AudGraphTransportState t = f.transport();
  AUD_CHECK(t.tempo == 100 && t.numerator == 3 && t.denominator == 4 && t.looping == 1);
  AUD_CHECK(aud_beats_from_ticks(t.loop_end) == 4);
  // The assets.
  AUD_CHECK(aud_host_num_assets(host) == 1);
  AudHostAsset asset{};
  asset.struct_size = sizeof(AudHostAsset);
  AUD_CHECK(aud_host_asset(host, 0, &asset) == AUD_OK);
  AUD_CHECK(std::string(asset.id) == "song" && std::string(asset.path) == "song.txt");
  AUD_CHECK(std::string(asset.resolved) == dir.path + "/song.txt" && asset.exists == 1);
  AUD_CHECK(aud_host_asset(host, 1, &asset) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_asset(host, 0, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_num_nodes(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_num_params(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_num_assets(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  aud_host_destroy(host);
  aud_host_destroy(nullptr);
  // The nodes stay with the graph.
  AUD_CHECK(aud_graph_nodes(f.graph, nullptr, 0) == 3);
}

AUD_TEST(host_saves_the_state_and_restores_it) {
  TempDir dir;
  Fixture f;
  AudHost* host = hostOf(f, dir);
  AUD_CHECK(load(host, referenceDocument()) == AUD_OK);
  AUD_CHECK(aud_host_set_param(host, aud_host_param_id("preset", "a"), 0.3f, 0) == AUD_OK);
  aud_graph_start(f.graph);
  f.render(256);  // the queued parameter reaches the node
  size_t size = 0;
  AUD_CHECK(aud_host_save(host, nullptr, 0, &size) == AUD_ERROR_BUFFER_TOO_SMALL);
  AUD_CHECK(size > 100);
  AUD_CHECK(aud_host_save(host, nullptr, 0, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_save(nullptr, nullptr, 0, &size) == AUD_ERROR_INVALID_ARGUMENT);
  std::vector<char> short_(size);
  AUD_CHECK(aud_host_save(host, short_.data(), size, &size) == AUD_ERROR_BUFFER_TOO_SMALL);
  const std::string text = saved(host);
  AUD_CHECK(text.back() == '\n');
  aud::Json doc;
  std::string error;
  AUD_CHECK(aud::parseJson(text.data(), text.size(), &doc, &error));
  AUD_CHECK(doc.find("schema")->number == 1);
  AUD_CHECK(doc.find("name")->string == "Reference chain");
  AUD_CHECK(doc.find("inputChannels")->array.empty());
  AUD_CHECK(at(*doc.find("outputChannels"), 0).number == 1);
  const aud::Json& assets = *doc.find("assets");
  AUD_CHECK(assets.array.size() == 1 && at(assets, 0).find("id")->string == "song" &&
            at(assets, 0).find("path")->string == "song.txt");
  const aud::Json& nodes = *doc.find("nodes");
  AUD_CHECK(nodes.array.size() == 3);
  const aud::Json& preset = *at(nodes, 1).find("preset");
  AUD_CHECK(at(nodes, 1).find("id")->string == "preset");
  AUD_CHECK(at(nodes, 1).find("inputChannels")->array.empty());
  AUD_CHECK(at(*at(nodes, 1).find("outputChannels"), 0).number == 1);
  AUD_CHECK(preset.find("schema")->number == 1 && preset.find("nodeVersion")->number == 2);
  AUD_CHECK(preset.find("type")->string == "aud.test.preset");
  AUD_CHECK(preset.find("params")->find("a")->number == static_cast<double>(0.3f));
  AUD_CHECK(preset.find("params")->find("b")->number == 10);
  AUD_CHECK(preset.find("strings")->find("file")->string == "asset:song");
  AUD_CHECK(preset.find("strings")->find("name")->string == "Hello");
  AUD_CHECK(preset.find("stateVersion")->number == 3);
  AUD_CHECK(preset.find("state")->string == presetState(0.125f));
  const aud::Json& mixer = *at(nodes, 2).find("preset");
  AUD_CHECK(mixer.find("strings") == nullptr && mixer.find("state") == nullptr);
  AUD_CHECK(mixer.find("params")->object.size() == 9);
  const aud::Json& connections = *doc.find("connections");
  AUD_CHECK(connections.array.size() == 3);
  AUD_CHECK(at(connections, 1).find("toBus")->number == 1 && at(connections, 0).find("toBus") == nullptr);
  AUD_CHECK(at(*doc.find("eventConnections"), 0).find("from")->string == "graph");
  const aud::Json& transport = *doc.find("transport");
  AUD_CHECK(transport.find("tempo")->number == 100 && transport.find("numerator")->number == 3);
  AUD_CHECK(transport.find("loopStart")->number == 0 && transport.find("loopEnd")->number == 4);
  // A second host restores the text to the same state: it saves the same.
  Fixture g;
  AudHost* second = hostOf(g, dir);
  AUD_CHECK(load(second, text) == AUD_OK);
  AUD_CHECK(g_lastPreset->a == 0.3f && g_lastPreset->b == 10.0f &&
            g_lastPreset->offset == 0.125f);
  AUD_CHECK(g_lastPreset->name == "Hello" && g_lastPreset->file == dir.path + "/song.txt");
  aud_graph_start(g.graph);
  g.render(256);
  AUD_CHECK(saved(second) == text);
  AUD_CHECK_NEAR(g.out[0][100], 0.5 + 0.3 + 0.125, 1e-6);
  aud_host_destroy(second);
  // The preset of one node, and a node without state.
  size = 0;
  AUD_CHECK(aud_host_node_preset(host, "osc", nullptr, 0, &size) == AUD_ERROR_BUFFER_TOO_SMALL);
  std::string one(size + 1, '\0');
  AUD_CHECK(aud_host_node_preset(host, "osc", &one[0], one.size(), &size) == AUD_OK);
  one.resize(size);
  aud::Json oscPreset;
  AUD_CHECK(aud::parseJson(one.data(), one.size(), &oscPreset, nullptr));
  AUD_CHECK(oscPreset.find("params")->find("frequency")->number == 20);
  AUD_CHECK(oscPreset.find("state") == nullptr);
  AUD_CHECK(aud_host_node_preset(host, "nothing", &one[0], one.size(), &size) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(contains(aud_host_last_error(host), "unknown node nothing"));
  AUD_CHECK(aud_host_node_preset(host, nullptr, &one[0], one.size(), &size) == AUD_ERROR_INVALID_ARGUMENT);
  aud_host_destroy(host);
}

AUD_TEST(host_refuses_documents_that_do_not_fit) {
  TempDir dir;
  Fixture f;
  AudHost* host = hostOf(f, dir);
  struct Case {
    const char* json;
    int32_t code;
    const char* message;
  };
  const Case cases[] = {
      {"not json", AUD_ERROR_INVALID_ARGUMENT, "invalid JSON"},
      {"[]", AUD_ERROR_INVALID_ARGUMENT, "must be an object"},
      {"{\"schema\": 2}", AUD_ERROR_INVALID_ARGUMENT, "schema must be 1"},
      {"{\"schema\": 1, \"foo\": 1}", AUD_ERROR_INVALID_ARGUMENT, "unknown key foo"},
      {"{\"schema\": 1, \"name\": 3}", AUD_ERROR_INVALID_ARGUMENT, "name must be a string"},
      {"{\"schema\": 1, \"outputChannels\": [0]}", AUD_ERROR_INVALID_ARGUMENT, "channel counts"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": 3}", AUD_ERROR_INVALID_ARGUMENT, "nodes must be a list"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [3]}", AUD_ERROR_INVALID_ARGUMENT, "must be an object"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\"}, {\"id\": \"a\", \"type\": \"aud.graph.filter\"}]}",
       AUD_ERROR_INVALID_ARGUMENT, "duplicate node id a"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"graph\", \"type\": \"aud.graph.filter\"}]}",
       AUD_ERROR_INVALID_ARGUMENT, "must not be named graph"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"1bad\", \"type\": \"aud.graph.filter\"}]}",
       AUD_ERROR_INVALID_ARGUMENT, "needs an id"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"Filter\"}]}",
       AUD_ERROR_INVALID_ARGUMENT, "needs a type"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.nothing.x\"}]}",
       AUD_ERROR_UNKNOWN_TYPE, "unknown node type aud.nothing.x"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"foo\": 1}]}",
       AUD_ERROR_INVALID_ARGUMENT, "unknown key foo in node a"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"delayFrames\": -1}]}",
       AUD_ERROR_INVALID_ARGUMENT, "delayFrames of a"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"inputChannels\": [1, 1]}]}",
       AUD_ERROR_FORMAT, "do not fit"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"outputChannels\": [64]}]}",
       AUD_ERROR_FORMAT, "unsupported channel count"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": 1}]}",
       AUD_ERROR_INVALID_ARGUMENT, "must be an object"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.gain\"}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "type of the preset of node a"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.filter\", \"params\": {\"nope\": 1}}}]}",
       AUD_ERROR_NOT_FOUND, "unknown param nope of node a"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.filter\", \"params\": {\"cutoff\": 5}}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "outside its range"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.filter\", \"params\": {\"cutoff\": \"x\"}}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "map ids to numbers"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.filter\", \"strings\": {\"x\": \"y\"}}}]}",
       AUD_ERROR_NOT_FOUND, "unknown string key x of node a"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"strings\": {\"file\": 1}}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "map ids to strings"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"strings\": {\"file\": \"asset:nope\"}}}]}",
       AUD_ERROR_NOT_FOUND, "unknown asset nope"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.filter\", \"state\": \"AA==\", \"stateVersion\": 1}}]}",
       AUD_ERROR_UNSUPPORTED, "has no state"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"state\": \"AA==\", \"stateVersion\": 2}}]}",
       AUD_ERROR_STATE_VERSION, "state version of node a is 2, not 3"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"state\": \"$$\", \"stateVersion\": 3}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "no base64"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"state\": \"AA==\"}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "integer stateVersion"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"stateVersion\": 3}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "needs a state"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, \"type\": \"aud.test.preset\", \"state\": \"AA==\", \"stateVersion\": 3}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "refused its state"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 2, \"type\": \"aud.graph.filter\"}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "schema of the preset of node a must be 1"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\", \"preset\": {\"schema\": 1, \"type\": \"aud.graph.filter\", \"nodeVersion\": -1}}]}",
       AUD_ERROR_INVALID_ARGUMENT, "nodeVersion"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"assets\": 1}", AUD_ERROR_INVALID_ARGUMENT, "assets must be a list"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"assets\": [{\"id\": \"x\"}]}", AUD_ERROR_INVALID_ARGUMENT, "needs an id and a path"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"assets\": [{\"id\": \"x\", \"path\": \"a\"}, {\"id\": \"x\", \"path\": \"b\"}]}",
       AUD_ERROR_INVALID_ARGUMENT, "duplicate asset id x"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"assets\": [{\"id\": \"x\", \"path\": \"missing.txt\"}]}",
       AUD_ERROR_NOT_FOUND, "asset x not found"},
      {"{\"schema\": 1, \"outputChannels\": [2]}", AUD_ERROR_FORMAT, "do not match the graph"},
      {"{\"schema\": 1}", AUD_ERROR_FORMAT, "do not match the graph"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"connections\": [{\"from\": \"z\", \"to\": \"graph\"}]}",
       AUD_ERROR_NOT_FOUND, "unknown node z"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"connections\": [{\"from\": \"graph\"}]}",
       AUD_ERROR_INVALID_ARGUMENT, "needs from and to"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\"}], \"connections\": [{\"from\": \"a\", \"to\": \"graph\", \"fromBus\": 5}]}",
       AUD_ERROR_INVALID_ARGUMENT, "no such bus between a and graph"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\"}], \"connections\": [{\"from\": \"a\", \"to\": \"graph\", \"lowLatency\": 1}]}",
       AUD_ERROR_INVALID_ARGUMENT, "lowLatency must be a boolean"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\"}], \"eventConnections\": [{\"from\": \"graph\", \"to\": \"a\", \"toPort\": 3}]}",
       AUD_ERROR_INVALID_ARGUMENT, "no such event port"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"a\", \"type\": \"aud.graph.filter\"}, {\"id\": \"b\", \"type\": \"aud.graph.filter\"}], \"connections\": [{\"from\": \"a\", \"to\": \"b\"}, {\"from\": \"b\", \"to\": \"a\"}, {\"from\": \"b\", \"to\": \"graph\"}]}",
       AUD_ERROR_CYCLE, "does not compile"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"transport\": {\"tempo\": 0}}", AUD_ERROR_INVALID_ARGUMENT, "invalid transport"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"transport\": {\"loopStart\": 1}}", AUD_ERROR_INVALID_ARGUMENT, "invalid transport"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"transport\": {\"loopStart\": 4, \"loopEnd\": 4}}", AUD_ERROR_INVALID_ARGUMENT, "invalid transport"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"transport\": {\"swing\": 1}}", AUD_ERROR_INVALID_ARGUMENT, "unknown key swing"},
      {"{\"schema\": 1, \"outputChannels\": [1], \"transport\": 4}", AUD_ERROR_INVALID_ARGUMENT, "invalid transport"},
  };
  for (const Case& c : cases) {
    const int32_t result = aud_host_load(host, c.json, std::strlen(c.json));
    AUD_CHECK(result == c.code);
    AUD_CHECK(contains(aud_host_last_error(host), c.message));
    AUD_CHECK(aud_host_num_nodes(host) == 0);
    AUD_CHECK(aud_graph_nodes(f.graph, nullptr, 0) == 0);
  }
  AUD_CHECK(aud_host_load(host, nullptr, 0) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(contains(aud_host_last_error(host), "no document text"));
  AUD_CHECK(aud_host_load(nullptr, "{}", 2) == AUD_ERROR_INVALID_ARGUMENT);
  // Two node ids whose parameter ids collide, found by a search over
  // n0, n1, ...: FNV-1a over such ids collides first near 750000 of them.
  AUD_CHECK(aud_host_param_id("n512789", "a") == aud_host_param_id("n749192", "a"));
  const char* colliding =
      "{\"schema\": 1, \"outputChannels\": [1], \"nodes\": ["
      "{\"id\": \"n512789\", \"type\": \"aud.test.preset\"}, "
      "{\"id\": \"n749192\", \"type\": \"aud.test.preset\"}]}";
  AUD_CHECK(aud_host_load(host, colliding, std::strlen(colliding)) == AUD_ERROR_DUPLICATE_TYPE);
  AUD_CHECK(contains(aud_host_last_error(host), "n512789/a and n749192/a collide") ||
            contains(aud_host_last_error(host), "n749192/a and n512789/a collide"));
  AUD_CHECK(aud_host_num_nodes(host) == 0);
  // A refused document leaves a loaded one alone.
  AUD_CHECK(load(host, referenceDocument()) == AUD_OK);
  AUD_CHECK(aud_host_load(host, cases[8].json, std::strlen(cases[8].json)) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_num_nodes(host) == 3 && aud_graph_nodes(f.graph, nullptr, 0) == 3);
  aud_host_destroy(host);
}

AUD_TEST(host_loads_a_document_from_before_the_graph_had_an_input) {
  TempDir dir;
  Fixture f(2, 1);
  AudHost* host = hostOf(f, dir);
  for (const char* json : {"{\"schema\": 1, \"outputChannels\": [1]}",
                           "{\"schema\": 1, \"inputChannels\": [], \"outputChannels\": [1]}"}) {
    AUD_CHECK(load(host, json) == AUD_OK);
    // It is saved as one of this graph.
    AUD_CHECK(!contains(saved(host).c_str(), "\"inputChannels\": []") && contains(saved(host).c_str(), "inputChannels"));
  }
  const char* other = "{\"schema\": 1, \"inputChannels\": [1], \"outputChannels\": [1]}";
  AUD_CHECK(load(host, other) == AUD_ERROR_FORMAT);
  aud_host_destroy(host);
}

AUD_TEST(host_loads_a_document_with_fewer_inputs_than_the_graph) {
  TempDir dir;
  const std::vector<uint32_t> channels = {2, 2, 1};
  Fixture f(0, 1, 256, [&](AudGraphConfig& config) {
    config.num_input_buses = static_cast<uint32_t>(channels.size());
    config.input_channels = channels.data();
  });
  AudHost* host = hostOf(f, dir);
  // A document with a filter of `channels` channels that listens to the input `bus`.
  const auto document = [](const std::string& inputs, int bus, int channels) {
    return "{\"schema\": 1, \"inputChannels\": " + inputs +
           ", \"outputChannels\": [1], \"nodes\": [{\"id\": \"low\", \"type\": "
           "\"aud.graph.filter\", \"inputChannels\": [" + std::to_string(channels) +
           "], \"outputChannels\": [" + std::to_string(channels) +
           "]}], \"connections\": [{\"from\": \"graph\", \"fromBus\": " +
           std::to_string(bus) + ", \"to\": \"low\"}]}";
  };
  const auto inputsOf = [&] {
    aud::Json json;
    const std::string text = saved(host);
    AUD_CHECK(aud::parseJson(text.data(), text.size(), &json, nullptr));
    std::vector<uint32_t> inputs;
    for (const aud::Json& count : json.find("inputChannels")->array) {
      inputs.push_back(static_cast<uint32_t>(count.number));
    }
    return inputs;
  };
  // Those it names are the first ones; it is saved with all of them.
  for (const std::string& json : {document("[2]", 0, 2), document("[2, 2]", 1, 2),
                                  document("[2, 2, 1]", 2, 1)}) {
    AUD_CHECK(load(host, json) == AUD_OK);
    AUD_CHECK(inputsOf() == channels);
    AUD_CHECK(contains(saved(host).c_str(), "\"from\": \"graph\""));
  }
  // An input it does not name has no connection in it, though the graph has it.
  for (const std::string& json : {document("[2]", 1, 2), document("[2]", 2, 1),
                                  document("[]", 0, 2), document("[2, 2, 1]", 3, 2)}) {
    AUD_CHECK(load(host, json) == AUD_ERROR_INVALID_ARGUMENT);
    AUD_CHECK(contains(aud_host_last_error(host), "no such bus between graph and low"));
  }
  // More inputs, or others.
  for (const char* inputs : {"[2, 2, 1, 2]", "[1]", "[2, 1]", "[2, 2, 2]"}) {
    AUD_CHECK(load(host, document(inputs, 0, 2)) == AUD_ERROR_FORMAT);
    AUD_CHECK(contains(aud_host_last_error(host), "do not match the graph"));
  }
  AUD_CHECK(load(host, "{\"schema\": 1, \"inputChannels\": [2], \"outputChannels\": [2]}") ==
            AUD_ERROR_FORMAT);
  // What was refused left the loaded document alone. The document has the inputs of
  // the graph once it is loaded: an edit may connect each of them.
  AUD_CHECK(aud_host_num_nodes(host) == 1);
  AUD_CHECK(load(host, document("[2]", 0, 2)) == AUD_OK);
  const std::string edit =
      "[{\"op\": \"create\", \"node\": {\"id\": \"mono\", \"type\": \"aud.graph.filter\", "
      "\"inputChannels\": [1], \"outputChannels\": [1]}}, {\"op\": \"connect\", \"from\": "
      "\"graph\", \"fromBus\": 2, \"to\": \"mono\"}]";
  uint32_t revision = 0;
  AUD_CHECK(aud_host_edit(host, edit.data(), edit.size(), &revision) == AUD_OK);
  aud_host_destroy(host);
}

AUD_TEST(host_replaces_the_document_while_rendering) {
  TempDir dir;
  Fixture f;
  AudHost* host = hostOf(f, dir);
  const char* loud =
      "{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"osc\", "
      "\"type\": \"aud.graph.oscillator\", \"preset\": {\"schema\": 1, \"type\": "
      "\"aud.graph.oscillator\", \"params\": {\"frequency\": 20, \"waveform\": 2, "
      "\"amplitude\": 0.5}}}], \"connections\": [{\"from\": \"osc\", \"to\": \"graph\"}]}";
  const char* quiet =
      "{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"osc\", "
      "\"type\": \"aud.graph.oscillator\", \"preset\": {\"schema\": 1, \"type\": "
      "\"aud.graph.oscillator\", \"params\": {\"frequency\": 20, \"waveform\": 2, "
      "\"amplitude\": 0.25}}}], \"connections\": [{\"from\": \"osc\", \"to\": \"graph\"}]}";
  AUD_CHECK(aud_host_load(host, loud, std::strlen(loud)) == AUD_OK);
  const int32_t first = aud_host_node(host, "osc");
  aud_graph_start(f.graph);
  f.render(256);
  AUD_CHECK_NEAR(f.out[0][100], 0.5, 1e-6);
  AUD_CHECK(aud_host_load(host, quiet, std::strlen(quiet)) == AUD_OK);
  const int32_t second = aud_host_node(host, "osc");
  AUD_CHECK(second != first && aud_host_num_nodes(host) == 1);
  // The old chain fades out, the new one fades in: the sum stays smooth.
  f.render(256);
  for (uint32_t i = 1; i < 256; ++i) {
    AUD_CHECK(std::fabs(f.out[0][i] - f.out[0][i - 1]) < 0.01f);
  }
  f.render(256);
  AUD_CHECK_NEAR(f.out[0][100], 0.25, 1e-6);
  AUD_CHECK(f.countNotifications(AUD_NOTIFY_NODE_DONE) == 1);
  AUD_CHECK(aud_graph_nodes(f.graph, nullptr, 0) == 1);
  aud_host_destroy(host);
}

// ............................................................................
// Connections from the input of the graph straight to its output: they belong to no node

AUD_TEST(host_drops_the_direct_audio_of_the_document_before) {
  TempDir dir;
  Fixture f(1, 1);
  AudHost* host = hostOf(f, dir);
  playOnes(f);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  aud_graph_start(f.graph);
  f.render(256);
  f.render(256);
  AUD_CHECK_NEAR(f.out[0][100], 1.0, 1e-6);
  AUD_CHECK(load(host, kHalfDocument) == AUD_OK);
  // The direct way fades out while the way through the mixer fades in.
  const std::vector<float> change = f.renderFrames(512);
  float largestStep = 0;
  for (size_t i = 1; i < change.size(); ++i) {
    largestStep = std::max(largestStep, std::fabs(change[i] - change[i - 1]));
  }
  AUD_CHECK(largestStep < 0.01f);
  AUD_CHECK_NEAR(*std::max_element(change.begin(), change.end()), 1.0, 1e-6);
  AUD_CHECK_NEAR(change.back(), 0.5, 1e-6);
  // One that an edit made goes as well.
  const std::string edit = R"([{"op": "connect", "from": "graph", "to": "graph"}])";
  uint32_t revision = 0;
  AUD_CHECK(aud_host_edit(host, edit.data(), edit.size(), &revision) == AUD_OK);
  AUD_CHECK_NEAR(f.renderFrames(512).back(), 1.5, 1e-6);
  AUD_CHECK(load(host, kHalfDocument) == AUD_OK);
  AUD_CHECK_NEAR(f.renderFrames(512).back(), 0.5, 1e-6);
  // A document without connections is silent.
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  AUD_CHECK_NEAR(f.renderFrames(512).back(), 1.0, 1e-6);
  AUD_CHECK(load(host, "{\"schema\": 1, \"outputChannels\": [1]}") == AUD_OK);
  AUD_CHECK(f.renderFrames(512).back() == 0.0f);
  aud_host_destroy(host);
}

AUD_TEST(host_drops_the_direct_audio_of_one_bus_only) {
  TempDir dir;
  const std::vector<uint32_t> mono = {1, 1};
  Fixture f(1, 1, 256, [&](AudGraphConfig& config) {
    config.num_input_buses = config.num_output_buses = 2;
    config.input_channels = config.output_channels = mono.data();
  });
  AudHost* host = hostOf(f, dir);
  const auto document = [](const std::string& connections) {
    return "{\"schema\": 1, \"inputChannels\": [1, 1], \"outputChannels\": [1, 1], "
           "\"connections\": [" + connections + "]}";
  };
  const std::string first = R"({"from": "graph", "to": "graph"})";
  const std::string second = R"({"from": "graph", "fromBus": 1, "to": "graph", "toBus": 1})";
  // The first input carries ones, the second one quarters.
  std::vector<float> ones(256, 1.0f), quarters(256, 0.25f), a(256), b(256);
  float* in[] = {ones.data(), quarters.data()};
  float* out[] = {a.data(), b.data()};
  const AudAudioBus inputs[] = {{sizeof(AudAudioBus), 1, &in[0]}, {sizeof(AudAudioBus), 1, &in[1]}};
  const AudAudioBus outputs[] = {{sizeof(AudAudioBus), 1, &out[0]}, {sizeof(AudAudioBus), 1, &out[1]}};
  const auto render = [&] {
    AudRenderRequest request = f.renderRequest(256);
    request.num_input_buses = request.num_output_buses = 2;
    request.inputs = inputs;
    request.outputs = outputs;
    AUD_CHECK(aud_graph_render(f.graph, &request) == AUD_OK);
  };
  AUD_CHECK(load(host, document(first + ", " + second)) == AUD_OK);
  aud_graph_start(f.graph);
  render();
  render();
  AUD_CHECK_NEAR(a[255], 1.0, 1e-6);
  AUD_CHECK_NEAR(b[255], 0.25, 1e-6);
  // The one the next document names again plays on, sample by sample.
  AUD_CHECK(load(host, document(second)) == AUD_OK);
  for (int block = 0; block < 2; ++block) {
    render();
    AUD_CHECK_NEAR(farthestFrom(0.25f, b), 0.25, 1e-6);
  }
  AUD_CHECK(a[255] == 0.0f);
  aud_host_destroy(host);
}

AUD_TEST(host_drops_the_direct_events_of_the_document_before) {
  TempDir dir;
  Fixture f(1, 1);
  AudHost* host = hostOf(f, dir);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  aud_graph_start(f.graph);
  AUD_CHECK(timesHandedOn(f, noteOn(64)) == 1);
  AUD_CHECK(timesHandedOn(f, noteOff(64)) == 1);
  // Through the emitter only, not beside it as well.
  AUD_CHECK(load(host, kHalfDocument) == AUD_OK);
  AUD_CHECK(timesHandedOn(f, noteOn(65)) == 1);
  AUD_CHECK(timesHandedOn(f, noteOff(65)) == 1);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  f.render(256);
  AUD_CHECK(load(host, "{\"schema\": 1, \"outputChannels\": [1]}") == AUD_OK);
  AUD_CHECK(timesHandedOn(f, noteOn(66)) == 0);
  aud_host_destroy(host);
}

AUD_TEST(host_ends_a_note_on_the_direct_events_of_the_document_before) {
  TempDir dir;
  Fixture f(1, 1);
  AudHost* host = hostOf(f, dir);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  aud_graph_start(f.graph);
  using Words = std::vector<uint32_t>;
  const Words on = {noteOn(64).words[0]};
  const Words off = {noteOff(64).words[0]};
  AUD_CHECK(handedOut(f, {noteOn(64)}) == on);
  AUD_CHECK(load(host, "{\"schema\": 1, \"outputChannels\": [1]}") == AUD_OK);
  // In the block that adopts the document, once; the key comes up later.
  AUD_CHECK(handedOut(f) == off);
  AUD_CHECK(handedOut(f, {noteOff(64)}).empty());
  aud_host_destroy(host);
}

AUD_TEST(host_ends_what_the_nodes_of_the_document_before_sent_out) {
  TempDir dir;
  Fixture f(1, 1);
  AudHost* host = hostOf(f, dir);
  AUD_CHECK(load(host, kHalfDocument) == AUD_OK);
  aud_graph_start(f.graph);
  const uint32_t down = ccWord(64, 127);
  const AudEvent pedal = aud_event_ump(&down, 1, 0, 0);
  AUD_CHECK(handedOut(f, {noteOn(64), pedal}).size() == 2);
  AUD_CHECK(load(host, "{\"schema\": 1, \"outputChannels\": [1]}") == AUD_OK);
  // The note and the pedal, in the block that adopts the document, once.
  std::vector<uint32_t> ended = handedOut(f);
  std::sort(ended.begin(), ended.end());
  AUD_CHECK(ended ==
            std::vector<uint32_t>({noteOff(64).words[0], ccWord(64, 0)}));
  for (int i = 0; i < 8; ++i) AUD_CHECK(handedOut(f).empty());
  aud_host_destroy(host);
}

AUD_TEST(host_keeps_the_direct_connections_the_next_document_names) {
  TempDir dir;
  Fixture f(1, 1);
  AudHost* host = hostOf(f, dir);
  playOnes(f);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  aud_graph_start(f.graph);
  f.render(256);
  f.render(256);
  // A note that began before the change ends after it, and no sample is missing.
  AUD_CHECK(timesHandedOn(f, noteOn(64)) == 1);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  AUD_CHECK(timesHandedOn(f, noteOff(64)) == 1);
  std::vector<float> played(f.out[0].begin(), f.out[0].begin() + 256);
  const std::vector<float> rest = f.renderFrames(512);
  played.insert(played.end(), rest.begin(), rest.end());
  AUD_CHECK_NEAR(farthestFrom(1.0f, played), 1.0, 1e-6);
  aud_host_destroy(host);
}

AUD_TEST(host_keeps_the_direct_connections_when_it_refuses_a_document) {
  TempDir dir;
  Fixture f(1, 1);
  AudHost* host = hostOf(f, dir);
  playOnes(f);
  AUD_CHECK(load(host, kDirectDocument) == AUD_OK);
  const std::string before = saved(host);
  aud_graph_start(f.graph);
  f.render(256);
  f.render(256);
  // Refused when it is read, and refused by the commit, after the graph was changed.
  const std::string unread = R"({"schema": 1, "outputChannels": [1], "foo": 1})";
  const std::string cycle =
      R"({"schema": 1, "inputChannels": [1], "outputChannels": [1],
          "nodes": [{"id": "a", "type": "aud.graph.filter"}, {"id": "b", "type": "aud.graph.filter"}],
          "connections": [{"from": "a", "to": "b"}, {"from": "b", "to": "a"},
                          {"from": "b", "to": "graph"}]})";
  AUD_CHECK(timesHandedOn(f, noteOn(64)) == 1);
  AUD_CHECK(load(host, unread) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(load(host, cycle) == AUD_ERROR_CYCLE);
  AUD_CHECK(saved(host) == before && aud_graph_nodes(f.graph, nullptr, 0) == 0);
  AUD_CHECK(timesHandedOn(f, noteOff(64)) == 1);
  std::vector<float> played(f.out[0].begin(), f.out[0].begin() + 256);
  const std::vector<float> rest = f.renderFrames(512);
  played.insert(played.end(), rest.begin(), rest.end());
  AUD_CHECK_NEAR(farthestFrom(1.0f, played), 1.0, 1e-6);
  aud_host_destroy(host);
}

AUD_TEST(host_applies_presets_and_relinks_assets) {
  TempDir dir;
  Fixture f;
  AudHost* host = hostOf(f, dir);
  AUD_CHECK(load(host, referenceDocument()) == AUD_OK);
  Preset* p = g_lastPreset;
  const uint32_t b = aud_host_param_id("preset", "b");
  const char* preset =
      "{\"schema\": 1, \"type\": \"aud.test.preset\", \"params\": {\"b\": 55}, "
      "\"strings\": {\"name\": \"World\"}}";
  AUD_CHECK(aud_host_apply_preset(host, "preset", preset, std::strlen(preset)) == AUD_OK);
  float value = 0;
  AUD_CHECK(aud_host_get_param(host, b, &value) == AUD_OK && value == 55.0f);
  AUD_CHECK(p->name == "World" && p->file == dir.path + "/song.txt");
  // The strings go in the order of the node's string keys, not of the JSON.
  p->order.clear();
  const char* reversed =
      "{\"schema\": 1, \"type\": \"aud.test.preset\", "
      "\"strings\": {\"name\": \"World\", \"file\": \"asset:song\"}}";
  AUD_CHECK(aud_host_apply_preset(host, "preset", reversed, std::strlen(reversed)) == AUD_OK);
  AUD_CHECK(p->order == "file,name,");
  AUD_CHECK(aud_host_apply_preset(host, "nothing", preset, std::strlen(preset)) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_apply_preset(host, "preset", "{", 1) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_apply_preset(host, nullptr, preset, 1) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_apply_preset(host, "preset", nullptr, 1) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_apply_preset(nullptr, "preset", preset, 1) == AUD_ERROR_INVALID_ARGUMENT);
  const char* bad =
      "{\"schema\": 1, \"type\": \"aud.test.preset\", \"params\": {\"b\": 1, \"nope\": 2}}";
  AUD_CHECK(aud_host_apply_preset(host, "preset", bad, std::strlen(bad)) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_get_param(host, b, &value) == AUD_OK && value == 55.0f);
  // A check says the same and changes nothing.
  const char* other =
      "{\"schema\": 1, \"type\": \"aud.test.preset\", \"params\": {\"b\": 7}}";
  AUD_CHECK(aud_host_check_preset(host, "preset", other, std::strlen(other)) == AUD_OK);
  AUD_CHECK(aud_host_get_param(host, b, &value) == AUD_OK && value == 55.0f);
  AUD_CHECK(aud_host_check_preset(host, "preset", bad, std::strlen(bad)) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_check_preset(host, "nothing", other, std::strlen(other)) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_check_preset(nullptr, "preset", other, 1) == AUD_ERROR_INVALID_ARGUMENT);
  // A state blob through the preset.
  const std::string withState =
      "{\"schema\": 1, \"type\": \"aud.test.preset\", \"state\": \"" +
      presetState(0.5f) + "\", \"stateVersion\": 3}";
  AUD_CHECK(aud_host_apply_preset(host, "preset", withState.data(), withState.size()) == AUD_OK);
  AUD_CHECK(p->offset == 0.5f && p->loads == 2);
  // The preset of the node as it is now.
  size_t size = 0;
  aud_host_node_preset(host, "preset", nullptr, 0, &size);
  std::string text(size + 1, '\0');
  AUD_CHECK(aud_host_node_preset(host, "preset", &text[0], text.size(), &size) == AUD_OK);
  text.resize(size);
  aud::Json json;
  AUD_CHECK(aud::parseJson(text.data(), text.size(), &json, nullptr));
  AUD_CHECK(json.find("params")->find("b")->number == 55);
  AUD_CHECK(json.find("strings")->find("name")->string == "World");
  AUD_CHECK(json.find("strings")->find("file")->string == "asset:song");
  AUD_CHECK(json.find("params")->find("a")->number == 0.25);
  AUD_CHECK(json.find("state")->string == presetState(0.5f));
  // Relinking an asset applies the strings that name it again.
  dir.write("other.txt");
  AUD_CHECK(aud_host_set_asset_path(host, "song", "other.txt") == AUD_OK);
  AUD_CHECK(p->file == dir.path + "/other.txt");
  AudHostAsset asset{};
  asset.struct_size = sizeof(AudHostAsset);
  AUD_CHECK(aud_host_asset(host, 0, &asset) == AUD_OK);
  AUD_CHECK(std::string(asset.path) == "other.txt" && asset.exists == 1);
  // An absolute path inside the base directory is saved relative to it.
  const std::string absolute = dir.path + "/song.txt";
  AUD_CHECK(aud_host_set_asset_path(host, "song", absolute.c_str()) == AUD_OK);
  AUD_CHECK(aud_host_asset(host, 0, &asset) == AUD_OK);
  AUD_CHECK(std::string(asset.path) == "song.txt" && std::string(asset.resolved) == absolute);
  AUD_CHECK(p->file == absolute);
  AUD_CHECK(aud_host_set_asset_path(host, "song", "missing.txt") == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(contains(aud_host_last_error(host), "asset song not found"));
  AUD_CHECK(p->file == absolute);
  AUD_CHECK(aud_host_set_asset_path(host, "nope", "song.txt") == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_set_asset_path(host, "song", "") == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_set_asset_path(nullptr, "song", "x") == AUD_ERROR_INVALID_ARGUMENT);
  // The saved document carries the relinked path.
  aud::Json doc;
  const std::string all = saved(host);
  AUD_CHECK(aud::parseJson(all.data(), all.size(), &doc, nullptr));
  AUD_CHECK(at(*doc.find("assets"), 0).find("path")->string == "song.txt");
  aud_host_destroy(host);
}

AUD_TEST(host_inspects_documents_without_a_graph) {
  AudHostDocumentInfo info{};
  info.struct_size = sizeof(AudHostDocumentInfo);
  const std::string text = referenceDocument();
  AUD_CHECK(aud_host_inspect(text.data(), text.size(), &info) == AUD_OK);
  AUD_CHECK(info.schema == 1 && info.num_input_buses == 0 && info.num_output_buses == 1);
  AUD_CHECK(info.output_channels[0] == 1 && info.num_nodes == 3 && info.num_assets == 1);
  AUD_CHECK(std::string(info.name) == "Reference chain");
  const char* bare = "{\"schema\": 1, \"inputChannels\": [2, 1]}";
  AUD_CHECK(aud_host_inspect(bare, std::strlen(bare), &info) == AUD_OK);
  AUD_CHECK(info.num_input_buses == 2 && info.input_channels[1] == 1);
  AUD_CHECK(info.num_output_buses == 1 && info.output_channels[0] == 2);
  AUD_CHECK(info.num_nodes == 0 && info.num_assets == 0 && info.name[0] == '\0');
  const char* bad[] = {"nope", "[]", "{\"schema\": 2}", "{\"schema\": 1, \"outputChannels\": 1}",
                       "{\"schema\": 1, \"nodes\": 1}", "{\"schema\": 1, \"name\": 1}"};
  for (const char* json : bad) {
    AUD_CHECK(aud_host_inspect(json, std::strlen(json), &info) == AUD_ERROR_INVALID_ARGUMENT);
  }
  std::string wide = "{\"schema\": 1, \"outputChannels\": [";
  for (int i = 0; i < 17; ++i) wide += i == 0 ? "1" : ", 1";
  wide += "]}";
  AUD_CHECK(aud_host_inspect(wide.data(), wide.size(), &info) == AUD_ERROR_CAPACITY);
  AUD_CHECK(aud_host_inspect(nullptr, 0, &info) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_inspect(bare, std::strlen(bare), nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  info.struct_size = 4;
  AUD_CHECK(aud_host_inspect(bare, std::strlen(bare), &info) == AUD_ERROR_INVALID_ARGUMENT);
}

AUD_TEST(host_renders_and_hands_out_the_events) {
  TempDir dir;
  Fixture f;
  AudHost* host = hostOf(f, dir);
  const char* json =
      "{\"schema\": 1, \"outputChannels\": [1], \"nodes\": [{\"id\": \"echo\", "
      "\"type\": \"aud.test.emitter\"}], \"eventConnections\": [{\"from\": "
      "\"graph\", \"to\": \"echo\"}, {\"from\": \"echo\", \"to\": \"graph\"}]}";
  AUD_CHECK(aud_host_load(host, json, std::strlen(json)) == AUD_OK);
  aud_graph_start(f.graph);
  AudEvent in = noteOn(64);
  in.sample_offset = 7;
  AudEvent out[2];
  f.hostRequest = f.renderRequest(256, nullptr, &in, 1);
  AudHostRenderRequest request{sizeof(AudHostRenderRequest), 0, &f.hostRequest, out, 2, 0, 0, 0};
  AUD_CHECK(aud_host_render(host, &request) == AUD_OK);
  AUD_CHECK(request.num_output_events == 1 && out[0].sample_offset == 7);
  AUD_CHECK(aud_ump_note(out[0].words[0]) == 64);
  AUD_CHECK(aud_host_render(nullptr, &request) == AUD_ERROR_INVALID_ARGUMENT);
  aud_host_destroy(host);
}
