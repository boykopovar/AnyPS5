import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
try:
    import runtime_call_graph
except ModuleNotFoundError:
    runtime_call_graph = None


def edge(calls=1, consumer="game.guest.prx", consumer_offset="0x120", address="0x1120",
         library="libSceAudioOut", name="sceAudioOutOutput", provider="libSceAudioOut.guest.prx",
         provider_offset="0x80", provider_address="0x3080"):
    return {"calls": calls,
            "consumer": {"module": consumer, "offset": consumer_offset, "address": address},
            "import": {"library": library, "name": name},
            "provider": {"module": provider, "offset": provider_offset, "address": provider_address}}


def document(edges=None):
    return {"version": 1, "total_calls": 12, "dropped_callsite_events": 0,
            "edges": [edge(), edge(calls=4, consumer="engine.guest.prx", consumer_offset="0x50",
                                   address="0x1050", name="sceAudioOutInit"), *(edges or [])]}


class RuntimeCallGraphModuleTests(unittest.TestCase):
    def test_graph_module_is_available(self):
        self.assertIsNotNone(runtime_call_graph, "runtime_call_graph.py must be available to its test suite")


@unittest.skipIf(runtime_call_graph is None, "runtime_call_graph.py is not present")
class RuntimeCallGraphTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name) / "graph.json"

    def write(self, value):
        self.path.write_text(json.dumps(value), encoding="utf-8")
        return self.path

    def test_loader_aggregates_duplicate_edges_and_sorts_by_calls(self):
        graph = runtime_call_graph.load_graph(self.write(document([edge(calls=2)])))
        self.assertEqual(graph["total_calls"], 12)
        self.assertEqual([item["calls"] for item in graph["edges"]], [4, 3])
        self.assertEqual(graph["edges"][1]["import"]["name"], "sceAudioOutOutput")

    def test_comparison_ignores_relocation_and_reports_provider_changes(self):
        before_edge = edge(consumer="game.guest.prx", consumer_offset="0x120", address="0x1120",
                           provider="provider-a.prx", provider_offset="0x80", provider_address="0x3080")
        relocated = edge(consumer="game.guest.prx", consumer_offset="0x120", address="0x9120",
                         provider="provider-a.prx", provider_offset="0x80", provider_address="0xa080")
        changed = {**relocated, "provider": {"module": "provider-b.prx", "offset": "0x80", "address": "0xb080"}}
        baseline = runtime_call_graph.validate_graph({**document(), "edges": [before_edge]}, "baseline")
        current = runtime_call_graph.validate_graph({**document(), "edges": [relocated, changed]}, "current")
        comparison = runtime_call_graph.compare_graphs(baseline, current)
        self.assertEqual(comparison["changes"], [{
            "consumer": {"module": "game.guest.prx", "offset": "0x120"},
            "import": {"library": "libSceAudioOut", "name": "sceAudioOutOutput"},
            "added": [{"module": "provider-b.prx", "offset": "0x80"}],
            "removed": []}])

    def test_comparison_separates_unresolved_evidence_and_dropped_events(self):
        unknown = edge(consumer=None, consumer_offset=None, address="0x9980", provider=None,
                       provider_offset=None, provider_address="0xabc0")
        baseline = runtime_call_graph.validate_graph({**document(), "dropped_callsite_events": 2,
                                                      "edges": [unknown]}, "baseline")
        current = runtime_call_graph.validate_graph({**document(), "dropped_callsite_events": 3,
                                                     "edges": []}, "current")
        result = runtime_call_graph.compare_graphs(baseline, current)
        self.assertEqual(result["changes"], [])
        self.assertEqual(result["baseline"]["dropped_callsite_events"], 2)
        self.assertEqual(result["current"]["dropped_callsite_events"], 3)
        self.assertEqual(result["unresolved"]["baseline"], [unknown])
        self.assertEqual(result["unresolved"]["current"], [])
        self.assertIn("1 unresolved edges", runtime_call_graph.comparison_report(result))

    def test_equal_rank_edges_use_provider_address_for_full_and_limited_order(self):
        high = edge(consumer=None, consumer_offset=None, address="0x9980", provider=None,
                    provider_offset=None, provider_address="0x20")
        low = {**high, "provider": {**high["provider"], "address": "0x10"}}
        for records in ([high, low], [low, high]):
            with self.subTest(order=[record["provider"]["address"] for record in records]):
                value = {**document(), "edges": records}
                graph = runtime_call_graph.validate_graph(value, "graph")
                limited = runtime_call_graph.validate_graph(value, "graph", limit=1)
                self.assertEqual([record["provider"]["address"] for record in graph["edges"]], ["0x10", "0x20"])
                self.assertEqual([record["provider"]["address"] for record in limited["edges"]], ["0x10"])

    def test_loader_accepts_utf8_bom(self):
        self.path.write_bytes(json.dumps(document()).encode("utf-8-sig"))
        graph = runtime_call_graph.load_graph(self.path)
        self.assertEqual(graph["total_calls"], 12)
        self.assertEqual(len(graph["edges"]), 2)

    def test_loader_rejects_duplicate_json_fields(self):
        top_level = '{"version": 1, "total_calls": 1, "total_calls": 2, "dropped_callsite_events": 0, "edges": []}'
        nested_edge = json.dumps(edge())[:-1] + ', "calls": 2}'
        nested = '{"version": 1, "total_calls": 1, "dropped_callsite_events": 0, "edges": [' + nested_edge + ']}'
        for raw in (top_level, nested):
            with self.subTest(raw=raw):
                self.path.write_text(raw, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "duplicate JSON field"):
                    runtime_call_graph.load_graph(self.path)

    def test_redirected_output_keeps_unicode_module_names(self):
        name = "音声.guest.prx"
        self.write(document([edge(consumer=name)]))
        for options in ([], ["--json"]):
            with self.subTest(options=options):
                done = subprocess.run([sys.executable, runtime_call_graph.__file__, str(self.path), *options],
                                      env={**os.environ, "PYTHONIOENCODING": "ascii:strict"},
                                      capture_output=True, timeout=10)
                self.assertEqual(done.returncode, 0, done.stderr)
                self.assertIn(name, done.stdout.decode("utf-8"))

    def test_unresolved_images_keep_the_runtime_address(self):
        item = edge(consumer=None, consumer_offset=None, address="0x9980", provider=None, provider_offset=None,
                    provider_address="0xabc0")
        graph = runtime_call_graph.load_graph(self.write(document([item])))
        unresolved = next(record for record in graph["edges"] if record["consumer"]["address"] == "0x9980")
        self.assertEqual(unresolved["consumer"], {"module": None, "offset": None, "address": "0x9980"})
        self.assertIsNone(unresolved["provider"]["module"])
        self.assertEqual(unresolved["provider"]["address"], "0xabc0")

    def test_report_filters_and_limits_edges(self):
        graph = runtime_call_graph.load_graph(self.write(document([edge(library="libSceNet")])))
        text = runtime_call_graph.report(graph, limit=1, library="libSceAudioOut")
        self.assertIn("4 calls across 1 shown edges", text)
        self.assertIn("sceAudioOutInit", text)
        self.assertNotIn("sceAudioOutOutput", text)
        self.assertIn("sceAudioOutInit", runtime_call_graph.report(graph, consumer="engine.guest.prx"))
        self.assertIn("sceAudioOutOutput", runtime_call_graph.report(graph, provider="libSceAudioOut.guest.prx"))

    def test_report_can_focus_on_unresolved_images(self):
        unresolved = edge(consumer=None, consumer_offset=None, address="0x9980", provider=None, provider_offset=None,
                          provider_address="0xabc0")
        graph = runtime_call_graph.load_graph(self.write(document([unresolved])))
        text = runtime_call_graph.report(graph, unresolved_only=True)
        self.assertIn("&lt;unresolved&gt; (0x9980)", text)
        self.assertIn("&lt;unresolved&gt; (0xabc0)", text)
        self.assertNotIn("engine.guest.prx", text)

    def test_unresolved_endpoint_selectors_keep_both_and_legacy_semantics(self):
        caller_only = edge(calls=1, consumer=None, consumer_offset=None, address="0x9910", name="sceCallerOnly")
        provider_only = edge(calls=3, provider=None, provider_offset=None, provider_address="0x9930", name="sceProviderOnly")
        both = edge(calls=2, consumer=None, consumer_offset=None, address="0x9920", name="sceBothMissing",
                    provider=None, provider_offset=None, provider_address="0x9940")
        provider_only["import"]["library"] = "libSceNet"
        tool = Path(runtime_call_graph.__file__)

        selections = ((["--unresolved-endpoint", "consumer"], {"sceCallerOnly", "sceBothMissing"}, 2),
                      (["--unresolved-endpoint", "provider"], {"sceProviderOnly", "sceBothMissing"}, 2),
                      (["--unresolved-endpoint", "both"], {"sceBothMissing"}, 1),
                      (["--unresolved"], {"sceCallerOnly", "sceProviderOnly", "sceBothMissing"}, 3))
        self.write(document([caller_only, provider_only, both]))
        for options, names, count in selections:
            for json_output in (False, True):
                arguments = [*options] + (["--json"] if json_output else [])
                with self.subTest(options=options, json_output=json_output):
                    done = subprocess.run([sys.executable, str(tool), str(self.path), *arguments],
                                          capture_output=True, text=True, timeout=10)
                    self.assertEqual(done.returncode, 0, done.stderr)
                    if json_output:
                        data = json.loads(done.stdout)
                        self.assertEqual(len(data["edges"]), count)
                        self.assertEqual({item["import"]["name"] for item in data["edges"]}, names)
                    else:
                        self.assertIn(f"{count} shown edges", done.stdout)
                        for name in names:
                            self.assertIn(name, done.stdout)

        filtered = runtime_call_graph.load_graph(self.path, library="libSceAudioOut", limit=1,
                                                 unresolved_endpoint="provider")
        self.assertEqual([item["import"]["name"] for item in filtered["edges"]], ["sceBothMissing"])

        conflict = subprocess.run([sys.executable, str(tool), str(self.path), "--unresolved",
                                   "--unresolved-endpoint", "consumer"], capture_output=True, text=True, timeout=10)
        self.assertEqual(conflict.returncode, 2)
        self.assertEqual(conflict.stdout, "")
        self.assertIn("cannot be combined", conflict.stderr)

    def test_unresolved_endpoint_selection_rejects_conflicting_api_flags(self):
        with self.assertRaisesRegex(ValueError, "cannot be combined"):
            runtime_call_graph.validate_graph(document(), "graph.json", unresolved_only=True,
                                              unresolved_endpoint="consumer")

    def test_markdown_cells_escape_pipes_and_newlines(self):
        graph = runtime_call_graph.load_graph(self.write(document([edge(name="line|one\ntwo")])))
        text = runtime_call_graph.report(graph, library="libSceAudioOut")
        self.assertIn("line&#124;one two", text)

    def test_markdown_cells_escape_html_and_keep_plain_names(self):
        item = edge(consumer="my_game.guest.prx", library="libc", name="std::vector<int*>::at(int&)")
        text = runtime_call_graph.report(runtime_call_graph.load_graph(self.write(document([item]))), library="libc")
        self.assertIn("| my_game.guest.prx+0x120 | libc / std::vector&lt;int&#42;&gt;::at(int&amp;) |", text)

    def test_json_output_keeps_names_unescaped(self):
        self.write(document([edge(library="libc", name="std::vector<int>::at")]))
        done = subprocess.run([sys.executable, runtime_call_graph.__file__, str(self.path), "--json", "--library", "libc"],
                              capture_output=True, text=True, timeout=10)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(json.loads(done.stdout)["edges"][0]["import"]["name"], "std::vector<int>::at")

    def test_rejects_unsupported_version(self):
        value = document()
        value["version"] = 2
        with self.assertRaisesRegex(ValueError, "unsupported graph format"):
            runtime_call_graph.load_graph(self.write(value))

    def test_rejects_invalid_graph_shapes_and_import_names(self):
        for value, message in (
                ([], "expected a graph object"),
                ({**document(), "edges": {}}, "expected an array"),
                (document([edge(name="")]), "non-empty name"),
                (document([{**edge(), "import": "bad"}]), "expected an object")):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, message):
                runtime_call_graph.load_graph(self.write(value))

    def test_rejects_non_integer_version(self):
        value = document()
        value["version"] = 1.0
        with self.assertRaisesRegex(ValueError, "unsupported graph format"):
            runtime_call_graph.load_graph(self.write(value))

    def test_rejects_boolean_counts(self):
        value = document()
        value["total_calls"] = True
        with self.assertRaisesRegex(ValueError, "non-negative integer"):
            runtime_call_graph.load_graph(self.write(value))

    def test_rejects_zero_call_edges(self):
        with self.assertRaisesRegex(ValueError, "positive count"):
            runtime_call_graph.load_graph(self.write(document([edge(calls=0)])))

    def test_rejects_unpaired_module_and_offset(self):
        item = edge(consumer=None, consumer_offset="0x123")
        with self.assertRaisesRegex(ValueError, "both be resolved or both be null"):
            runtime_call_graph.load_graph(self.write(document([item])))

    def test_rejects_malformed_offsets(self):
        item = edge(provider_offset="0X10")
        with self.assertRaisesRegex(ValueError, "lowercase hexadecimal"):
            runtime_call_graph.load_graph(self.write(document([item])))

    def test_filtered_load_aggregates_before_ranking_and_validates_excluded_edges(self):
        matching = [edge(calls=5), edge(calls=5), edge(calls=9, address="0x1180")]
        excluded = edge(calls=50, library="libSceNet")
        graph = runtime_call_graph.load_graph(self.write(document(matching + [excluded])),
                                              library="libSceAudioOut", limit=1)
        self.assertEqual([item["calls"] for item in graph["edges"]], [11])
        excluded["provider"]["offset"] = "invalid"
        with self.assertRaisesRegex(ValueError, "lowercase hexadecimal"):
            runtime_call_graph.load_graph(self.write(document(matching + [excluded])),
                                          library="libSceAudioOut", limit=0)

    def test_cli_applies_filters_before_limiting_json_edges(self):
        self.write({**document([edge(calls=10, provider="other.guest.prx")]), "total_calls": 15})
        tool = Path(runtime_call_graph.__file__)
        run = subprocess.run([sys.executable, str(tool), str(self.path), "--json",
                              "--provider", "libSceAudioOut.guest.prx", "--limit", "1"],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        result = json.loads(run.stdout)
        self.assertEqual(result["total_calls"], 15)
        self.assertEqual([item["import"]["name"] for item in result["edges"]], ["sceAudioOutInit"])

    def test_cli_compares_two_graphs_and_rejects_filters(self):
        before = {**document(), "edges": [edge(provider="provider-a.prx")]}
        after = {**document(), "edges": [edge(provider="provider-b.prx")]}
        self.write(before)
        other = Path(self.tmp.name) / "current.json"
        other.write_text(json.dumps(after), encoding="utf-8")
        tool = Path(runtime_call_graph.__file__)
        run = subprocess.run([sys.executable, str(tool), str(self.path), "--compare", str(other), "--json"],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        result = json.loads(run.stdout)
        self.assertEqual(result["changes"][0]["added"], [{"module": "provider-b.prx", "offset": "0x80"}])
        self.assertEqual(result["changes"][0]["removed"], [{"module": "provider-a.prx", "offset": "0x80"}])
        invalid = subprocess.run([sys.executable, str(tool), str(self.path), "--compare", str(other), "--limit", "1"],
                                 capture_output=True, text=True)
        self.assertEqual(invalid.returncode, 2)
        self.assertIn("cannot be combined", invalid.stderr)

    def test_cli_writes_markdown_and_json_and_rejects_missing_files(self):
        self.write(document())
        tool = Path(runtime_call_graph.__file__)
        done = subprocess.run([sys.executable, str(tool), str(self.path)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("# Runtime import provider graph", done.stdout)
        machine = subprocess.run([sys.executable, str(tool), str(self.path), "--json"], capture_output=True, text=True)
        self.assertEqual(machine.returncode, 0, machine.stderr)
        self.assertEqual(json.loads(machine.stdout)["version"], 1)
        missing = subprocess.run([sys.executable, str(tool), str(self.path / "missing")], capture_output=True, text=True)
        self.assertEqual(missing.returncode, 2)
        self.assertIn("cannot read graph", missing.stderr)
        invalid_limit = subprocess.run([sys.executable, str(tool), str(self.path), "--limit", "-1"],
                                       capture_output=True, text=True)
        self.assertEqual(invalid_limit.returncode, 2)
        self.assertIn("--limit must be non-negative", invalid_limit.stderr)

    def test_runs_as_a_package_module(self):
        self.write(document())
        root = Path(runtime_call_graph.__file__).resolve().parents[1]
        run = subprocess.run([sys.executable, "-m", "tools.runtime_call_graph", str(self.path)],
                             cwd=root, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertIn("# Runtime import provider graph", run.stdout)


if __name__ == "__main__":
    unittest.main()
