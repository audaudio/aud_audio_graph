// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of the edits of the headless host: one list of edits as one
// transaction while the graph renders, every refusal that leaves the document
// byte for byte the same, and a document that renders like the graph it was
// saved from.

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_json.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

// A directory with the two files the assets name.
struct Folder {
  std::string path;

  Folder() {
    const auto dir = std::filesystem::temp_directory_path() /
                     ("aud_edit_" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir);
    path = dir.generic_string();
    for (const char* name : {"/song.txt", "/other.txt", "/bad.txt"}) {
      FILE* file = std::fopen((path + name).c_str(), "w");
      if (file != nullptr) std::fclose(file);
    }
  }

  ~Folder() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }
};

struct Host {
  AudHost* host;
  uint32_t revision = 0;

  explicit Host(Fixture& f, const char* base = nullptr, uint64_t limit = 0) {
    AudHostOptions options{sizeof(AudHostOptions), base, limit, nullptr, nullptr};
    host = aud_host_create(f.graph, &options);
  }
  ~Host() { aud_host_destroy(host); }

  int32_t load(const std::string& text) {
    return aud_host_load(host, text.data(), text.size());
  }
  int32_t edit(const std::string& text) {
    return aud_host_edit(host, text.data(), text.size(), &revision);
  }
  std::string error() const { return aud_host_last_error(host); }
  bool complains(const char* part) const {
    return error().find(part) != std::string::npos;
  }
  std::vector<uint32_t> refused() {
    std::vector<uint32_t> places(16);
    const int32_t count = aud_host_refused_edits(host, places.data(), 16);
    places.resize(count < 0 ? 0 : count);
    return places;
  }
  std::string save() {
    size_t size = 0;
    aud_host_save(host, nullptr, 0, &size);
    std::string text(size + 1, '\0');
    AUD_CHECK(aud_host_save(host, &text[0], text.size(), &size) == AUD_OK);
    text.resize(size);
    return text;
  }
};

std::string quoted(const std::string& text) { return "\"" + text + "\""; }

// A constant of `a`, mono.
std::string constant(const std::string& id, float a,
                     const std::string& strings = "") {
  return "{\"op\": \"create\", \"node\": {\"id\": " + quoted(id) +
         ", \"type\": \"aud.test.preset\", \"preset\": {\"schema\": 1, "
         "\"type\": \"aud.test.preset\", \"params\": {\"a\": " +
         std::to_string(a) + "}" +
         (strings.empty() ? "" : ", \"strings\": {" + strings + "}") + "}}}";
}

std::string mixer(const std::string& id) {
  return "{\"op\": \"create\", \"node\": {\"id\": " + quoted(id) +
         ", \"type\": \"aud.graph.mixer\", \"inputChannels\": [1, 1, 1, 1, 1, "
         "1, 1, 1], \"outputChannels\": [1]}}";
}

std::string link(const char* op, const std::string& from, const std::string& to,
                 uint32_t toBus = 0) {
  return "{\"op\": " + quoted(op) + ", \"from\": " + quoted(from) +
         ", \"to\": " + quoted(to) + ", \"toBus\": " + std::to_string(toBus) +
         "}";
}

std::string removal(const std::string& id) {
  return "{\"op\": \"remove\", \"node\": " + quoted(id) + "}";
}

std::string param(const std::string& node, const std::string& id, double value) {
  return "{\"op\": \"param\", \"node\": " + quoted(node) +
         ", \"param\": " + quoted(id) + ", \"value\": " + std::to_string(value) +
         "}";
}

std::string text(const std::string& node, const std::string& key,
                 const std::string& value) {
  return "{\"op\": \"string\", \"node\": " + quoted(node) +
         ", \"key\": " + quoted(key) + ", \"value\": " + quoted(value) + "}";
}

std::string asset(const std::string& id, const std::string& path) {
  return "{\"op\": \"asset\", \"id\": " + quoted(id) +
         ", \"path\": " + quoted(path) + "}";
}

// The preset node, but it refuses a file named bad.
void registerStrict(Fixture& f) {
  static const AudNodeVTable vtable = [] {
    AudNodeVTable strict = kPresetVTable;
    strict.set_string = [](void* node, uint32_t key, const char* value) {
      if (std::strstr(value, "bad") != nullptr) {
        return static_cast<int32_t>(AUD_ERROR_INVALID_ARGUMENT);
      }
      return presetSetString(node, key, value);
    };
    return strict;
  }();
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor strict = kPresetDescriptor;
    strict.type_id = "aud.test.strict";
    strict.vtable = &vtable;
    return strict;
  }();
  const AudHostApi* api = aud_graph_host_api(f.graph);
  api->register_node_type(api->host, &descriptor);
}

std::string strict(const std::string& id, const std::string& file) {
  return "{\"op\": \"create\", \"node\": {\"id\": " + quoted(id) +
         ", \"type\": \"aud.test.strict\", \"preset\": {\"schema\": 1, "
         "\"type\": \"aud.test.strict\", \"strings\": {\"file\": " +
         quoted(file) + "}}}}";
}

std::string at(const std::string& node, const std::string& id, double value,
               int64_t position) {
  std::string edit = param(node, id, value);
  edit.pop_back();
  return edit + ", \"at\": " + std::to_string(position) + "}";
}

// The edit that creates a node, for a while only.
std::string temporary(std::string created) {
  created.pop_back();
  return created + ", \"temporary\": true}";
}

std::string listOf(const std::vector<std::string>& edits) {
  std::string list = "[";
  for (const std::string& edit : edits) {
    if (list.size() > 1) list += ", ";
    list += edit;
  }
  return list + "]";
}

// Two constants into a mixer.
std::string chain() {
  return listOf({mixer("mix"), constant("one", 0.25f), constant("two", 0.5f),
                 link("connect", "one", "mix", 0),
                 link("connect", "two", "mix", 1),
                 link("connect", "mix", "graph")});
}

// Renders until every fade is over and returns the constant that is left.
float settled(Fixture& f) {
  for (int i = 0; i < 4; ++i) f.render(256);
  return f.out[0][255];
}

}  // namespace

// ############################################################################

AUD_TEST(host_edit_builds_a_document_from_nothing) {
  Fixture f;
  Host h(f);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  AUD_CHECK(h.revision > 0 && h.error().empty());
  AUD_CHECK(aud_host_num_nodes(h.host) == 3);
  aud_graph_start(f.graph);
  AUD_CHECK_NEAR(settled(f), 0.75, 1e-6);
  AUD_CHECK(aud_graph_revision(f.graph) == h.revision);
  // The document is what was built, and loads into another graph.
  Fixture g;
  Host other(g);
  AUD_CHECK(other.load(h.save()) == AUD_OK);
  aud_graph_start(g.graph);
  AUD_CHECK_NEAR(settled(g), 0.75, 1e-6);
  AUD_CHECK(other.save() == h.save());
}

AUD_TEST(host_edit_adds_connects_and_removes_without_a_click) {
  Fixture f;
  Host h(f);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  aud_graph_start(f.graph);
  settled(f);
  const int32_t one = aud_host_node(h.host, "one");
  const auto smooth = [&]() {
    float last = f.out[0][255];
    for (int block = 0; block < 4; ++block) {
      f.render(256);
      for (uint32_t i = 0; i < 256; ++i) {
        AUD_CHECK(std::fabs(f.out[0][i] - last) < 0.01f);
        last = f.out[0][i];
      }
    }
  };
  const uint32_t before = h.revision;
  AUD_CHECK(h.edit(listOf({constant("three", 0.125f),
                           link("connect", "three", "mix", 2)})) == AUD_OK);
  AUD_CHECK(h.revision > before);
  smooth();
  AUD_CHECK_NEAR(f.out[0][255], 0.875, 1e-6);
  AUD_CHECK(h.edit(listOf({link("disconnect", "two", "mix", 1),
                           removal("three")})) == AUD_OK);
  smooth();
  AUD_CHECK_NEAR(f.out[0][255], 0.25, 1e-6);
  // The nodes nobody named are the same instances.
  AUD_CHECK(aud_host_node(h.host, "one") == one);
  AUD_CHECK(aud_host_node(h.host, "three") == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_param_index(h.host, aud_host_param_id("three", "a")) ==
            AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_num_nodes(h.host) == 3);
  // A node takes the place of another under its id, connections included.
  AUD_CHECK(h.edit(listOf({removal("one"), constant("one", 0.75f),
                           link("connect", "one", "mix", 0)})) == AUD_OK);
  smooth();
  AUD_CHECK_NEAR(f.out[0][255], 0.75, 1e-6);
  AUD_CHECK(aud_host_node(h.host, "one") != one);
  // A node made and removed by the same list never exists.
  const std::string saved = h.save();
  AUD_CHECK(h.edit(listOf({constant("gone", 1), param("gone", "a", 0.5),
                           link("connect", "gone", "mix", 3),
                           removal("gone")})) == AUD_OK);
  AUD_CHECK(h.save() == saved);
}

AUD_TEST(host_edit_sets_values_without_a_transaction) {
  Folder folder;
  Fixture f;
  Host h(f, folder.path.c_str());
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  Preset* two = g_lastPreset;
  aud_graph_start(f.graph);
  settled(f);
  const uint32_t before = h.revision;
  AUD_CHECK(h.edit("[]") == AUD_OK && h.revision == before);
  AUD_CHECK(h.edit(listOf({param("two", "a", 0.125), param("two", "a", 0.625),
                           text("two", "name", "first"),
                           text("two", "name", "last")})) == AUD_OK);
  AUD_CHECK(h.revision == before);
  AUD_CHECK_NEAR(settled(f), 0.875, 1e-6);
  AUD_CHECK(two->name == "last" && two->order == "name,");
  float value = 0;
  aud_host_get_param(h.host, aud_host_param_id("two", "a"), &value);
  AUD_CHECK(value == 0.625f);
  // The values of a new node are there before it sounds, later edits win.
  AUD_CHECK(h.edit(listOf({constant("new", 0.1f, "\"name\": \"preset\""),
                           param("new", "a", 0.0625), text("new", "name", "edit"),
                           asset("song", "song.txt"),
                           text("new", "file", "asset:song"),
                           link("connect", "new", "mix", 2)})) == AUD_OK);
  Preset* made = g_lastPreset;
  AUD_CHECK(made != two && made->a == 0.0625f && made->name == "edit");
  AUD_CHECK(made->order == "file,name," &&
            made->file == folder.path + "/song.txt");
}

AUD_TEST(host_edit_keeps_the_assets_that_are_used) {
  Folder folder;
  Fixture f;
  Host h(f, folder.path.c_str());
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"), asset("idle", "other.txt"),
                           constant("one", 0.5f, "\"file\": \"asset:song\"")})) ==
            AUD_OK);
  Preset* one = g_lastPreset;
  AUD_CHECK(aud_host_num_assets(h.host) == 2);
  // Another path under the same id reaches the node that names it.
  AUD_CHECK(h.edit(listOf({asset("song", "other.txt")})) == AUD_OK);
  AUD_CHECK(one->file == folder.path + "/other.txt");
  one->order.clear();
  AUD_CHECK(h.edit(listOf({asset("song", "other.txt")})) == AUD_OK);
  AUD_CHECK(one->order.empty());
  // The last use takes the asset along, one that was never used stays.
  AUD_CHECK(h.edit(listOf({text("one", "file", "none")})) == AUD_OK);
  AUD_CHECK(aud_host_num_assets(h.host) == 1);
  AUD_CHECK(h.save().find("\"song\"") == std::string::npos);
  // The change of an asset and of the string that named it, in one list.
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           text("one", "file", "asset:song")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({asset("song", "other.txt"),
                           text("one", "file", "plain")})) == AUD_OK);
  AUD_CHECK(one->file == "plain" && aud_host_num_assets(h.host) == 1);
  // In the other order as well.
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           text("one", "file", "asset:song")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({text("one", "file", "mine"),
                           asset("song", "other.txt")})) == AUD_OK);
  AUD_CHECK(one->file == "mine" && aud_host_num_assets(h.host) == 1);
}

AUD_TEST(host_edit_never_saves_a_temporary_node) {
  Fixture f;
  Host h(f);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  AUD_CHECK(aud_graph_start(f.graph) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 1);
  AUD_CHECK_NEAR(settled(f), 0.75, 1e-6);
  const std::string saved = h.save();
  // It plays, sends events and takes values like any other.
  AUD_CHECK(h.edit(listOf({temporary(constant("try", 0.125f)),
                           link("connect", "try", "mix", 2),
                           "{\"op\": \"connectEvents\", \"from\": \"graph\", "
                           "\"to\": \"try\"}"})) == AUD_OK);
  AUD_CHECK(h.revision > 0 && aud_host_changed_document(h.host) == 0);
  AUD_CHECK_NEAR(settled(f), 0.875, 1e-6);
  AUD_CHECK(h.save() == saved);
  AUD_CHECK(h.edit(listOf({param("try", "a", 0.0625),
                           text("try", "name", "mine")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  AUD_CHECK_NEAR(settled(f), 0.8125, 1e-6);
  AUD_CHECK(h.save() == saved);
  // The host knows it all the same.
  const int32_t handle = aud_host_node(h.host, "try");
  AUD_CHECK(aud_host_is_temporary(h.host, handle) == 1);
  AUD_CHECK(aud_host_is_temporary(h.host, aud_host_node(h.host, "one")) == 0);
  AUD_CHECK(aud_host_is_temporary(h.host, 999999) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_is_temporary(nullptr, handle) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_changed_document(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  size_t size = 0;
  aud_host_describe(h.host, nullptr, 0, &size);
  std::string described(size + 1, '\0');
  AUD_CHECK(aud_host_describe(h.host, &described[0], described.size(), &size) ==
            AUD_OK);
  AUD_CHECK(described.find("\"try\"") != std::string::npos);
  // Its connections go like its values, and with it.
  AUD_CHECK(h.edit(listOf({link("disconnect", "try", "mix", 2),
                           "{\"op\": \"disconnectEvents\", \"from\": "
                           "\"graph\", \"to\": \"try\"}"})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  AUD_CHECK_NEAR(settled(f), 0.75, 1e-6);
  // One edit of another node is enough to change the document.
  AUD_CHECK(h.edit(listOf({param("try", "a", 0.5), param("one", "a", 0.5)})) ==
            AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 1);
  AUD_CHECK(h.edit(listOf({param("one", "a", 0.25)})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({removal("try")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  AUD_CHECK(aud_host_num_nodes(h.host) == 3);
  AUD_CHECK(h.save() == saved);
  // The one that takes its id is an ordinary node.
  AUD_CHECK(h.edit(listOf({constant("try", 0.5f)})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 1);
  AUD_CHECK(h.save().find("\"try\"") != std::string::npos);
  // What is refused changes nothing.
  AUD_CHECK(h.edit(listOf({removal("try"), removal("none")})) ==
            AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  std::string wrong = temporary(constant("more", 0.5f));
  wrong.replace(wrong.rfind("true"), 4, "1");
  AUD_CHECK(h.edit(listOf({wrong})) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(h.complains("temporary is a boolean"));
  // Another document takes all of them along.
  AUD_CHECK(h.edit(listOf({temporary(constant("more", 0.5f))})) == AUD_OK);
  AUD_CHECK(h.load(saved) == AUD_OK);
  AUD_CHECK(aud_host_node(h.host, "more") == AUD_ERROR_NOT_FOUND);
}

AUD_TEST(host_edit_never_saves_the_assets_of_a_temporary_node) {
  Folder folder;
  Fixture f;
  Host h(f, folder.path.c_str());
  const auto tried = [](const std::string& id, const std::string& file) {
    return temporary(constant(id, 0.5f, "\"file\": " + quoted(file)));
  };
  const auto saves = [&](const char* id) {
    return h.save().find(quoted(id)) != std::string::npos;
  };
  AUD_CHECK(h.edit(listOf({asset("idle", "other.txt"), constant("one", 0.5f)})) ==
            AUD_OK);
  const std::string saved = h.save();
  // The file it came with, also one it takes later or that moves.
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           tried("try", "asset:song")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0 && h.save() == saved);
  AUD_CHECK(aud_host_num_assets(h.host) == 2);
  AUD_CHECK(h.edit(listOf({asset("song", "other.txt")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0 && h.save() == saved);
  AUD_CHECK(h.edit(listOf({asset("next", "song.txt"),
                           text("try", "file", "asset:next")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0 && h.save() == saved);
  AUD_CHECK(aud_host_num_assets(h.host) == 2);
  // One the document had is not lost when it was only tried, and naming it again
  // is no change; another path is one.
  AUD_CHECK(h.edit(listOf({asset("idle", "other.txt"),
                           text("try", "file", "asset:idle")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  AUD_CHECK(h.save() == saved && aud_host_num_assets(h.host) == 1);
  AUD_CHECK(h.edit(listOf({asset("idle", "song.txt")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 1);
  AUD_CHECK(h.edit(listOf({asset("idle", "other.txt")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({removal("try")})) == AUD_OK);
  AUD_CHECK(h.save() == saved && aud_host_num_assets(h.host) == 1);
  // Nothing is left of a node that came and went in one list.
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           tried("try", "asset:song"), removal("try")})) ==
            AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 0 && h.save() == saved);
  AUD_CHECK(aud_host_num_assets(h.host) == 1);
  // A node that is saved makes the asset one of the document, until only the
  // temporary one is left.
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           tried("try", "asset:song")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({text("one", "file", "asset:song")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 1 && saves("song"));
  AUD_CHECK(h.edit(listOf({text("one", "file", "none")})) == AUD_OK);
  AUD_CHECK(aud_host_changed_document(h.host) == 1 && !saves("song"));
  AUD_CHECK(aud_host_num_assets(h.host) == 2);
  // A preset of another node does not know it: nothing would be left of the
  // file once the temporary node is gone. One of the node itself does.
  const std::string preset =
      "{\"schema\": 1, \"type\": \"aud.test.preset\", \"strings\": "
      "{\"file\": \"asset:song\"}}";
  AUD_CHECK(aud_host_check_preset(h.host, "one", preset.data(),
                                  preset.size()) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_host_apply_preset(h.host, "one", preset.data(),
                                  preset.size()) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(h.complains("unknown asset song"));
  AUD_CHECK(aud_host_apply_preset(h.host, "try", preset.data(),
                                  preset.size()) == AUD_OK);
  AUD_CHECK(h.edit(listOf({removal("try")})) == AUD_OK);
  AUD_CHECK(aud_host_num_assets(h.host) == 1);
}

AUD_TEST(host_edit_gives_a_temporary_node_no_say_in_the_document) {
  Folder folder;
  Fixture f;
  registerStrict(f);
  Host h(f, folder.path.c_str());
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           constant("one", 0.5f, "\"file\": \"asset:song\""),
                           temporary(strict("try", "asset:song"))})) == AUD_OK);
  // The node of the document takes the file, the temporary one refuses it.
  AUD_CHECK(h.edit(listOf({asset("song", "bad.txt")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(h.revision > 0 && h.refused() == std::vector<uint32_t>{0});
  AUD_CHECK(aud_host_changed_document(h.host) == 1);
  AUD_CHECK(h.save().find("bad.txt") != std::string::npos);
  // An asset of its own keeps the path the node plays.
  AUD_CHECK(h.edit(listOf({asset("mine", "song.txt"),
                           text("try", "file", "asset:mine")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({asset("mine", "bad.txt")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_changed_document(h.host) == 0);
  AudHostAsset found{};
  found.struct_size = sizeof(AudHostAsset);
  AUD_CHECK(aud_host_asset(h.host, 1, &found) == AUD_OK);
  AUD_CHECK(std::string(found.path) == "song.txt");
}

AUD_TEST(host_edit_leaves_a_document_that_loads_when_a_node_refuses) {
  Folder folder;
  Fixture f;
  registerStrict(f);
  Host h(f, folder.path.c_str());
  AUD_CHECK(h.edit(listOf({asset("song", "song.txt"),
                           strict("one", "asset:song")})) == AUD_OK);
  Preset* one = g_lastPreset;
  AUD_CHECK(h.edit(listOf({constant("two", 0.5f, "\"file\": \"asset:song\"")})) ==
            AUD_OK);
  Preset* two = g_lastPreset;
  const auto loads = [&] {
    Fixture g;
    registerStrict(g);
    Host other(g, folder.path.c_str());
    return other.load(h.save()) == AUD_OK;
  };
  // The path of an asset one of its nodes refuses: both keep the old one.
  AUD_CHECK(h.edit(listOf({asset("song", "bad.txt")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(h.revision > 0 && h.refused() == std::vector<uint32_t>({0}));
  AUD_CHECK(one->file == folder.path + "/song.txt" && two->file == one->file);
  AUD_CHECK(h.save().find("bad.txt") == std::string::npos && loads());
  // One edit for two nodes that refuse it.
  AUD_CHECK(h.edit(listOf({strict("three", "asset:song")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({param("one", "a", 0.5), asset("song", "bad.txt")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(h.refused() == std::vector<uint32_t>({1}));
  // A string that is refused: the node still names its asset.
  AUD_CHECK(h.edit(listOf({removal("two"), removal("three")})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({text("one", "file", "bad")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_num_assets(h.host) == 1 && loads());
  // So is one whose asset came along with it.
  AUD_CHECK(h.edit(listOf({asset("new", "bad.txt"),
                           text("one", "file", "asset:new")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_num_assets(h.host) == 1 && loads());
  AUD_CHECK(h.edit(listOf({text("one", "file", "good")})) == AUD_OK);
  AUD_CHECK(aud_host_num_assets(h.host) == 0 && loads());
}

AUD_TEST(host_finds_assets_at_the_places_of_its_program) {
  Folder shared;
  Folder base;
  struct Places {
    std::string folder;
    std::string found;
    static const char* resolve(void* user, const char* path) {
      auto* places = static_cast<Places*>(user);
      if (std::strncmp(path, "shared:", 7) != 0) return nullptr;
      places->found = places->folder + "/" + (path + 7);
      return places->found.c_str();
    }
  };
  Places places{shared.path, ""};
  Fixture f;
  AudHostOptions options{sizeof(AudHostOptions), base.path.c_str(), 0,
                         Places::resolve, &places};
  AudHost* host = aud_host_create(f.graph, &options);
  const std::string edits =
      listOf({asset("a", "shared:song.txt"), asset("b", "other.txt"),
              constant("one", 0.5f, "\"file\": \"asset:a\"")});
  AUD_CHECK(aud_host_edit(host, edits.data(), edits.size(), nullptr) == AUD_OK);
  Preset* one = g_lastPreset;
  AUD_CHECK(one->file == shared.path + "/song.txt");
  const std::string missing = listOf({asset("c", "shared:none.txt")});
  AUD_CHECK(aud_host_edit(host, missing.data(), missing.size(), nullptr) ==
            AUD_ERROR_NOT_FOUND);
  // The document keeps the name of the place, also after a relink.
  AUD_CHECK(aud_host_set_asset_path(host, "a", "shared:other.txt") == AUD_OK);
  AUD_CHECK(one->file == shared.path + "/other.txt");
  size_t size = 0;
  aud_host_save(host, nullptr, 0, &size);
  std::string saved(size + 1, '\0');
  AUD_CHECK(aud_host_save(host, &saved[0], saved.size(), &size) == AUD_OK);
  saved.resize(size);
  AUD_CHECK(saved.find("\"shared:other.txt\"") != std::string::npos);
  AUD_CHECK(saved.find(shared.path) == std::string::npos);
  // Another machine has the place elsewhere.
  Folder elsewhere;
  Places others{elsewhere.path, ""};
  options.resolve_user = &others;
  Fixture g;
  AudHost* other = aud_host_create(g.graph, &options);
  AUD_CHECK(aud_host_load(other, saved.data(), saved.size()) == AUD_OK);
  AUD_CHECK(g_lastPreset->file == elsewhere.path + "/other.txt");
  aud_host_destroy(other);
  aud_host_destroy(host);
}

AUD_TEST(host_edit_connects_events) {
  Fixture f;
  Host h(f);
  const std::string connect =
      "{\"op\": \"connectEvents\", \"from\": \"graph\", \"to\": \"two\"}";
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  Preset* two = g_lastPreset;
  aud_graph_start(f.graph);
  const AudEvent first = noteOn(60);
  f.render(256, nullptr, &first, 1);
  AUD_CHECK(two->held() == 0);
  AUD_CHECK(h.edit(listOf({connect, connect})) == AUD_OK);
  f.render(256);
  const AudEvent second = noteOn(62);
  f.render(256, nullptr, &second, 1);
  AUD_CHECK(two->held() == 1 && two->sounding[62]);
  // A connection that is there already changes nothing.
  const std::string saved = h.save();
  const uint32_t before = h.revision;
  AUD_CHECK(h.edit(listOf({connect})) == AUD_OK);
  AUD_CHECK(h.revision == before && h.save() == saved);
  AUD_CHECK(h.edit("[{\"op\": \"disconnectEvents\", \"from\": \"graph\", "
                   "\"to\": \"two\"}]") == AUD_OK);
  AUD_CHECK(h.revision > before);
  AUD_CHECK(h.save().find("\"eventConnections\": []") != std::string::npos);
  f.render(256);
  const AudEvent third = noteOn(64);
  f.render(256, nullptr, &third, 1);
  AUD_CHECK(!two->sounding[64]);
}

AUD_TEST(host_edit_ends_a_note_on_the_direct_events_it_cuts) {
  Fixture f;
  Host h(f);
  using Words = std::vector<uint32_t>;
  const auto edit = [&](const std::string& op) {
    return h.edit("[{\"op\": " + quoted(op) +
                  ", \"from\": \"graph\", \"to\": \"graph\"}]");
  };
  AUD_CHECK(edit("connectEvents") == AUD_OK);
  aud_graph_start(f.graph);
  AUD_CHECK(handedOut(f, {noteOn(64)}) == Words({noteOn(64).words[0]}));
  AUD_CHECK(edit("disconnectEvents") == AUD_OK);
  AUD_CHECK(handedOut(f) == Words({noteOff(64).words[0]}));
  AUD_CHECK(handedOut(f, {noteOff(64)}).empty());
}

AUD_TEST(host_edit_changes_the_latency_flag_of_a_connection) {
  Fixture f;
  Host h(f);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  const uint32_t before = h.revision;
  const std::string low =
      "[{\"op\": \"connect\", \"from\": \"one\", \"to\": \"mix\", "
      "\"lowLatency\": true}]";
  AUD_CHECK(h.edit(low) == AUD_OK && h.revision > before);
  AUD_CHECK(h.save().find("\"lowLatency\": true") != std::string::npos);
  const uint32_t after = h.revision;
  AUD_CHECK(h.edit(low) == AUD_OK && h.revision == after);
}

AUD_TEST(host_edit_refuses_a_list_as_a_whole) {
  Folder folder;
  Fixture f;
  Host h(f, folder.path.c_str());
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  aud_graph_start(f.graph);
  settled(f);
  const std::string saved = h.save();
  const int32_t nodes = aud_graph_nodes(f.graph, nullptr, 0);
  const std::string good = param("one", "a", 1);
  struct Case {
    std::string edits;
    int32_t code;
    const char* message;
  };
  const std::vector<Case> cases = {
      {"{", AUD_ERROR_INVALID_ARGUMENT, "invalid JSON"},
      {"{}", AUD_ERROR_INVALID_ARGUMENT, "must be a list"},
      {listOf({good, "7"}), AUD_ERROR_INVALID_ARGUMENT, "edit 1: an edit needs"},
      {listOf({good, "{\"op\": \"jump\"}"}), AUD_ERROR_INVALID_ARGUMENT,
       "edit 1: unknown edit jump"},
      {listOf({good, "{\"op\": \"create\"}"}), AUD_ERROR_INVALID_ARGUMENT,
       "create needs a node"},
      {listOf({good, constant("one", 0)}), AUD_ERROR_INVALID_ARGUMENT,
       "duplicate node id one"},
      {listOf({good, "{\"op\": \"create\", \"node\": {\"id\": \"x\", \"type\": "
                     "\"aud.no.type\"}}"}),
       AUD_ERROR_UNKNOWN_TYPE, "unknown node type"},
      {listOf({good, constant("x", 2)}), AUD_ERROR_INVALID_ARGUMENT,
       "outside its range"},
      {listOf({good, removal("x")}), AUD_ERROR_NOT_FOUND, "unknown node x"},
      {listOf({good, "{\"op\": \"remove\"}"}), AUD_ERROR_INVALID_ARGUMENT,
       "needs a node"},
      {listOf({good, "{\"op\": \"remove\", \"node\": \"one\", \"x\": 1}"}),
       AUD_ERROR_INVALID_ARGUMENT, "unknown key x"},
      {listOf({good, removal("one"), good}), AUD_ERROR_NOT_FOUND,
       "edit 2: unknown node one"},
      {listOf({good, link("connect", "one", "x")}), AUD_ERROR_NOT_FOUND,
       "unknown node x"},
      {listOf({good, link("connect", "one", "mix", 9)}),
       AUD_ERROR_INVALID_ARGUMENT, "no such bus"},
      {listOf({good, link("disconnect", "one", "mix", 5)}), AUD_ERROR_NOT_FOUND,
       "one is not connected to mix"},
      {listOf({good, "{\"op\": \"connectEvents\", \"from\": \"one\", \"to\": "
                     "\"two\"}"}),
       AUD_ERROR_INVALID_ARGUMENT, "no such event port"},
      {listOf({good, "{\"op\": \"disconnectEvents\", \"from\": \"graph\", "
                     "\"to\": \"two\"}"}),
       AUD_ERROR_NOT_FOUND, "graph is not connected to two"},
      {listOf({good, param("one", "a", 2)}), AUD_ERROR_INVALID_ARGUMENT,
       "outside its range"},
      {listOf({good, param("one", "x", 0)}), AUD_ERROR_NOT_FOUND,
       "unknown param x"},
      {listOf({good, "{\"op\": \"param\", \"node\": \"one\", \"param\": \"a\"}"}),
       AUD_ERROR_INVALID_ARGUMENT, "param needs"},
      {listOf({good, "{\"op\": \"param\", \"node\": \"one\", \"param\": \"a\", "
                     "\"value\": 0, \"rampFrames\": -1}"}),
       AUD_ERROR_INVALID_ARGUMENT, "param needs"},
      {listOf({good, text("one", "x", "")}), AUD_ERROR_NOT_FOUND,
       "unknown string key x"},
      {listOf({good, "{\"op\": \"string\", \"node\": \"one\", \"key\": 1}"}),
       AUD_ERROR_INVALID_ARGUMENT, "string needs"},
      {listOf({good, text("one", "file", "asset:x")}), AUD_ERROR_NOT_FOUND,
       "unknown asset x"},
      {listOf({good, asset("x", "missing.txt")}), AUD_ERROR_NOT_FOUND,
       "asset x not found"},
      {listOf({good, "{\"op\": \"asset\", \"id\": \"x\"}"}),
       AUD_ERROR_INVALID_ARGUMENT, "needs an id and a path"},
      // Refused by the engine, with a node that was created already.
      {listOf({good, constant("x", 1), link("connect", "x", "mix", 4),
               mixer("loop"), link("connect", "mix", "loop"),
               link("connect", "loop", "mix", 5)}),
       AUD_ERROR_CYCLE, "do not compile"},
  };
  for (const Case& c : cases) {
    const int32_t result = h.edit(c.edits);
    AUD_CHECK(result == c.code);
    AUD_CHECK(h.complains(c.message));
    if (result != c.code || !h.complains(c.message)) {
      std::printf("%s\n  %d %s\n", c.edits.c_str(), result, h.error().c_str());
    }
    AUD_CHECK(h.revision == 0);
    AUD_CHECK(h.save() == saved);
    AUD_CHECK(aud_graph_nodes(f.graph, nullptr, 0) == nodes);
  }
  AUD_CHECK_NEAR(settled(f), 0.75, 1e-6);
  AUD_CHECK(aud_host_edit(h.host, nullptr, 0, nullptr) ==
            AUD_ERROR_INVALID_ARGUMENT);
  uint32_t revision = 7;
  AUD_CHECK(aud_host_edit(nullptr, "[]", 2, &revision) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(revision == 0);
  // While somebody else holds a transaction, only values can be set.
  AUD_CHECK(aud_graph_begin(f.graph) == AUD_OK);
  AUD_CHECK(h.edit(listOf({removal("two")})) == AUD_ERROR_STATE);
  AUD_CHECK(h.save() == saved);
  AUD_CHECK(h.edit(listOf({good})) == AUD_OK);
  AUD_CHECK(aud_graph_rollback(f.graph) == AUD_OK);
}

AUD_TEST(host_edit_applies_the_rest_when_a_queue_is_full) {
  Fixture f(0, 1, 256, [](AudGraphConfig& c) { c.param_queue_capacity = 32; });
  Host h(f);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  Preset* two = g_lastPreset;
  aud_graph_start(f.graph);
  settled(f);
  std::vector<std::string> edits;
  for (int i = 0; i < 32; ++i) edits.push_back(param("one", "b", i));
  AUD_CHECK(h.edit(listOf(edits)) == AUD_OK);
  // The queue is full; the topology and the string are in all the same.
  const uint32_t before = h.revision;
  AUD_CHECK(h.edit(listOf({constant("three", 0.0625f),
                           link("connect", "three", "mix", 2),
                           param("two", "a", 0.25), text("two", "name", "in"),
                           param("two", "b", 3)})) == AUD_ERROR_QUEUE_FULL);
  AUD_CHECK(h.revision > before);
  AUD_CHECK(h.complains("edit 2: node two refused param a"));
  AUD_CHECK(h.complains("edit 4: node two refused param b"));
  AUD_CHECK(h.refused() == std::vector<uint32_t>({2, 4}));
  AUD_CHECK(aud_host_refused_edits(h.host, nullptr, 0) == 2);
  AUD_CHECK(aud_host_refused_edits(h.host, nullptr, 1) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_host_refused_edits(nullptr, nullptr, 0) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(two->name == "in");
  float value = 0;
  aud_host_get_param(h.host, aud_host_param_id("two", "a"), &value);
  AUD_CHECK(value == 0.5f);
  AUD_CHECK_NEAR(settled(f), 0.8125, 1e-6);
}

AUD_TEST(host_edit_sets_a_parameter_at_its_time) {
  Fixture f;
  Host h(f);
  // The recorder notes the parameter events it gets with their offsets.
  AUD_CHECK(h.edit("[{\"op\": \"create\", \"node\": {\"id\": \"rec\", \"type\": "
                   "\"aud.test.recorder\"}}]") == AUD_OK);
  aud_graph_start(f.graph);
  f.render(256);
  const aud::Json* params = nullptr;
  aud::Json types;
  size_t size = 0;
  aud_host_node_types(h.host, nullptr, 0, &size);
  std::string list(size + 1, '\0');
  aud_host_node_types(h.host, &list[0], list.size(), &size);
  AUD_CHECK(aud::parseJson(list.data(), size, &types, nullptr));
  for (const aud::Json& type : types.array) {
    if (type.find("typeId")->string == "aud.test.recorder") {
      params = type.find("params");
    }
  }
  const std::string id = params->array[0].find("id")->string;
  const auto timed = [&](const std::string& node, const std::string& at) {
    return "{\"op\": \"param\", \"node\": " + quoted(node) + ", \"param\": " +
           quoted(id) + ", \"value\": 0.5, \"at\": " + at + "}";
  };
  g_records.clear();
  AUD_CHECK(h.edit(listOf({timed("rec", "300")})) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 1);
  AUD_CHECK(!g_records.empty() &&
            g_records[0].position + g_records[0].offset == 300);
  // Of a node the same list creates.
  g_records.clear();
  AUD_CHECK(h.edit(listOf({"{\"op\": \"create\", \"node\": {\"id\": \"new\", "
                           "\"type\": \"aud.test.recorder\"}}",
                           timed("new", "600")})) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 1);
  AUD_CHECK(!g_records.empty() &&
            g_records[0].position + g_records[0].offset == 600);
  AUD_CHECK(h.edit(listOf({timed("rec", "0.5")})) ==
            AUD_ERROR_INVALID_ARGUMENT);
  // Further ahead than the scheduler looks.
  AUD_CHECK(h.edit(listOf({timed("rec", "900000000")})) == AUD_ERROR_LOOKAHEAD);
  AUD_CHECK(h.revision > 0 && h.refused() == std::vector<uint32_t>({0}));
}

AUD_TEST(host_edit_knows_what_timed_parameters_come_to) {
  Fixture f;
  Host h(f);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  Preset* two = g_lastPreset;
  aud_graph_start(f.graph);
  f.render(256);
  const uint32_t id = aud_host_param_id("two", "a");
  const auto agree = [&](float expected) {
    float value = -1;
    aud_host_get_param(h.host, id, &value);
    AUD_CHECK(value == expected);
    for (int i = 0; i < 8; ++i) f.render(256);
    AUD_CHECK(two->a == expected);
  };
  const auto now = [&] { return aud_graph_sample_position(f.graph); };
  // The latest one counts, not the last in the list.
  AUD_CHECK(h.edit(listOf({at("two", "a", 0.75, now() + 1000),
                           at("two", "a", 0.25, now() + 500)})) == AUD_OK);
  agree(0.75f);
  // What is set meanwhile sounds until the event comes.
  AUD_CHECK(h.edit(listOf({at("two", "a", 0.5, now() + 1000)})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({param("two", "a", 0.125)})) == AUD_OK);
  AUD_CHECK(aud_host_set_param(h.host, id, 0.0625f, 0) == AUD_OK);
  agree(0.5f);
  // Once it came, and with a time that is over, the next one counts.
  AUD_CHECK(h.edit(listOf({at("two", "a", 0.25, now() - 100)})) == AUD_OK);
  agree(0.25f);
  AUD_CHECK(h.edit(listOf({param("two", "a", 0.125)})) == AUD_OK);
  agree(0.125f);
  AUD_CHECK(h.edit(listOf({at("two", "a", 0.75, INT64_MIN + 1024)})) == AUD_OK);
  agree(0.75f);
}

AUD_TEST(host_describes_the_document_without_the_states) {
  Fixture f;
  Host h(f);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  Preset* two = g_lastPreset;
  two->stateCallNs = 1;
  size_t size = 0;
  AUD_CHECK(aud_host_describe(h.host, nullptr, 0, &size) ==
            AUD_ERROR_BUFFER_TOO_SMALL);
  std::string text(size + 1, '\0');
  AUD_CHECK(aud_host_describe(h.host, &text[0], text.size(), &size) == AUD_OK);
  AUD_CHECK(aud_host_describe(nullptr, nullptr, 0, &size) ==
            AUD_ERROR_INVALID_ARGUMENT);
  text.resize(size);
  AUD_CHECK(text.find("\"state\"") == std::string::npos);
  AUD_CHECK(h.save().find("\"state\"") != std::string::npos);
  Fixture g;
  Host other(g);
  AUD_CHECK(other.load(text) == AUD_OK);
  AUD_CHECK(aud_host_num_nodes(other.host) == 3);
}

AUD_TEST(host_edit_keeps_the_document_within_its_length) {
  Fixture f;
  Host h(f, nullptr, 20000);
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  const std::string saved = h.save();
  const std::string half(8000, 'x');
  AUD_CHECK(h.edit(listOf({text("one", "name", half)})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({text("two", "name", half + half)})) ==
            AUD_ERROR_CAPACITY);
  AUD_CHECK(h.complains("longer than 20000 bytes") && h.revision == 0);
  // A text takes the place of another, and what goes makes room.
  AUD_CHECK(h.edit(listOf({text("one", "name", half)})) == AUD_OK);
  AUD_CHECK(h.edit(listOf({removal("one"), text("two", "name", half)})) ==
            AUD_OK);
  // A quotation mark takes two bytes in the text of the document.
  std::string quotes;
  for (int i = 0; i < 12000; ++i) quotes += "\\\"";
  AUD_CHECK(h.edit(listOf({text("two", "name", quotes)})) ==
            AUD_ERROR_CAPACITY);
  AUD_CHECK(h.edit(listOf({param("two", "a", 0.5)})) == AUD_OK);
  // Ids count as texts do.
  const std::string id(15000, 'n');
  AUD_CHECK(h.edit(listOf({constant(id, 0.5f)})) == AUD_ERROR_CAPACITY);
}

AUD_TEST(host_edit_shortens_a_document_that_was_too_long) {
  Fixture f;
  Host h(f);
  const std::string half(8000, 'x');
  AUD_CHECK(h.edit(chain()) == AUD_OK);
  AUD_CHECK(h.edit(listOf({text("one", "name", half + half)})) == AUD_OK);
  Fixture g;
  Host limited(g, nullptr, 10000);
  AUD_CHECK(limited.load(h.save()) == AUD_OK);
  AUD_CHECK(limited.edit(listOf({text("one", "name", half + half + "x")})) ==
            AUD_ERROR_CAPACITY);
  AUD_CHECK(limited.edit(listOf({link("disconnect", "one", "mix")})) == AUD_OK);
  AUD_CHECK(limited.edit(listOf({text("one", "name", half + half.substr(99))})) ==
            AUD_OK);
}

AUD_TEST(host_lists_the_node_types) {
  Fixture f;
  Host h(f);
  size_t size = 0;
  AUD_CHECK(aud_host_node_types(h.host, nullptr, 0, &size) ==
            AUD_ERROR_BUFFER_TOO_SMALL);
  std::string list(size + 1, '\0');
  AUD_CHECK(aud_host_node_types(h.host, &list[0], list.size(), &size) == AUD_OK);
  AUD_CHECK(aud_host_node_types(nullptr, nullptr, 0, &size) ==
            AUD_ERROR_INVALID_ARGUMENT);
  aud::Json types;
  AUD_CHECK(aud::parseJson(list.data(), size, &types, nullptr));
  AUD_CHECK(types.array.size() ==
            static_cast<size_t>(aud_graph_num_node_types(f.graph)));
  const aud::Json* preset = nullptr;
  const aud::Json* merge = nullptr;
  for (const aud::Json& type : types.array) {
    if (type.find("typeId")->string == "aud.test.preset") preset = &type;
    if (type.find("typeId")->string == AUD_GRAPH_NOTE_MERGE_TYPE_ID) {
      merge = &type;
    }
  }
  AUD_CHECK(merge != nullptr && merge->find("eventInputs")->array.size() ==
                                    AUD_NOTE_MERGE_NUM_INPUTS);
  AUD_CHECK(preset != nullptr);
  AUD_CHECK(preset->find("version")->number == 2);
  AUD_CHECK(preset->find("params")->array[1].find("max")->number == 100);
  AUD_CHECK(preset->find("stringKeys")->array[0].find("key")->number ==
            kPresetKeyFile);
  AUD_CHECK(preset->find("eventInputs")->array.size() == 1);
  AUD_CHECK(preset->find("capabilities")->array.size() == 6);
}

// ############################################################################
// Random edits

namespace {

// Random edits of up to eight constants into a tree of two mixers.
struct Editor {
  std::mt19937 random;
  bool there[8] = {};
  bool linked[8] = {};

  explicit Editor(uint32_t seed) : random(seed) {}

  uint32_t below(uint32_t n) { return random() % n; }
  float level() { return static_cast<float>(below(17)) / 128.0f; }

  std::string next() {
    std::vector<std::string> edits;
    const uint32_t count = 1 + below(4);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t k = below(8);
      const std::string id = "n" + std::to_string(k);
      const std::string mix = k < 4 ? "mix" : "sub";
      const uint32_t bus = k < 4 ? k + 1 : k - 4;
      if (!there[k]) {
        edits.push_back(constant(id, level()));
        there[k] = true;
        linked[k] = false;
      } else if (!linked[k]) {
        edits.push_back(link("connect", id, mix, bus));
        linked[k] = true;
      } else if (below(3) == 0) {
        edits.push_back(removal(id));
        there[k] = false;
      } else if (below(3) == 0) {
        edits.push_back(link("disconnect", id, mix, bus));
        linked[k] = false;
      } else if (below(2) == 0) {
        edits.push_back(param(id, "a", level()));
      } else {
        edits.push_back(text(id, "name", std::to_string(random())));
      }
    }
    return listOf(edits);
  }
};

std::string tree() {
  return listOf({mixer("mix"), mixer("sub"), link("connect", "sub", "mix"),
                 link("connect", "mix", "graph")});
}

}  // namespace

AUD_TEST(host_edit_saves_what_the_live_graph_plays) {
  for (const uint32_t block : {64u, 1000u}) {
    Fixture f(0, 1, block);
    Host h(f);
    Editor editor(block);
    AUD_CHECK(h.edit(tree()) == AUD_OK);
    aud_graph_start(f.graph);
    for (int i = 0; i < 200; ++i) {
      const std::string edits = editor.next();
      const int32_t result = h.edit(edits);
      AUD_CHECK(result == AUD_OK);
      if (result != AUD_OK) std::printf("%s\n", h.error().c_str());
      f.render(block);
    }
    // The fades and ramps end, then both render sample for sample the same.
    f.renderFrames(4 * kFade + 2048, block);
    Fixture g(0, 1, block);
    Host other(g);
    AUD_CHECK(other.load(h.save()) == AUD_OK);
    aud_graph_start(g.graph);
    g.renderFrames(4 * kFade + 2048, block);
    const std::vector<float> live = f.renderFrames(3000, block);
    const std::vector<float> loaded = g.renderFrames(3000, block);
    AUD_CHECK(live == loaded);
    AUD_CHECK(live[0] > 0);
    AUD_CHECK(other.save() == h.save());
    AUD_CHECK(aud_graph_nodes(f.graph, nullptr, 0) >=
              aud_host_num_nodes(h.host));
  }
}

AUD_TEST(host_edit_changes_the_graph_while_a_thread_renders) {
  Fixture f;
  Host h(f);
  Editor editor(3);
  AUD_CHECK(h.edit(tree()) == AUD_OK);
  aud_graph_start(f.graph);
  std::atomic<bool> stop{false};
  std::atomic<bool> clicked{false};
  std::thread stream([&] {
    float last = 0;
    while (!stop.load(std::memory_order_acquire)) {
      f.render(128);
      // Every constant fades in and out over at least kFade frames; a
      // parameter jumps by up to an eighth per edit.
      for (uint32_t i = 0; i < 128; ++i) {
        if (std::fabs(f.out[0][i] - last) > 0.6f) clicked = true;
        last = f.out[0][i];
      }
    }
  });
  uint32_t revision = h.revision;
  for (int i = 0; i < 1000; ++i) {
    const int32_t result = h.edit(editor.next());
    AUD_CHECK(result == AUD_OK || result == AUD_ERROR_QUEUE_FULL);
    AUD_CHECK(h.revision >= revision);
    revision = h.revision;
    if (i % 50 == 0) h.save();
  }
  const auto until =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (aud_graph_revision(f.graph) < revision &&
         std::chrono::steady_clock::now() < until) {
    std::this_thread::yield();
  }
  AUD_CHECK(aud_graph_revision(f.graph) >= revision);
  stop.store(true, std::memory_order_release);
  stream.join();
  AUD_CHECK(!clicked);
}
