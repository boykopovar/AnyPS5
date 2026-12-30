import importlib.util
import re
import unittest
from pathlib import Path

SPEC = importlib.util.spec_from_file_location("progress", Path(__file__).resolve().parents[1] / "progress.py")
progress = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(progress)


class ProgressRenderSliverTests(unittest.TestCase):
    def test_render_with_sliver_group(self):
        libraries = {"done": 301, "total": 301, "percent": 100, "groups": [
            {"name": "libA", "label": "libA", "done": 300, "todo": 0},
            {"name": "libB", "label": "libB", "done": 1, "todo": 0}]}
        shaders = {"done": 0, "total": 0, "percent": 0, "groups": []}
        svg = progress.render(libraries, shaders)
        self.assertIn("<svg", svg)
        self.assertIn(">libA</text>", svg)
        self.assertNotIn(">lib</text>", svg)

    SHADERS = {"done": 1, "total": 2, "percent": 50.0, "groups": [{"name": "SOP1", "label": "SOP1", "done": 1, "todo": 1}]}

    def many_libraries(self):
        groups = [{"name": "libBig", "label": "Big", "done": 5000, "todo": 5000}]
        groups += [{"name": f"libMid{i}", "label": f"Mid{i}", "done": 20, "todo": 20} for i in range(40)]
        groups += [{"name": f"libSmall{i}", "label": f"Small{i}", "done": i % 2, "todo": 1} for i in range(100)]
        groups.append({"name": "libAlias", "label": "Alias", "done": 0, "todo": 0, "shared_sources": "libSmall7"})
        return progress.summarize(groups)

    def test_every_library_gets_one_labelled_tile_in_one_tier(self):
        libraries = self.many_libraries()
        tiers = progress.library_tiers(libraries)
        self.assertEqual(len(tiers), 3)
        names = [g["name"] for tier in tiers for g in progress.map_groups(tier)]
        self.assertEqual(sorted(names), sorted(g["name"] for g in progress.map_groups(libraries)))
        self.assertEqual(sum(tier["total"] for tier in tiers), libraries["total"])
        svg = progress.render(libraries, self.SHADERS)
        for title, tier in zip(progress.LIBRARY_TIERS, tiers):
            self.assertIn(f'>{title}: {tier["percent"]}% ({tier["done"]}/{tier["total"]})</text>', svg)
        self.assertIn(f'>System libraries*: {libraries["percent"]}% ({libraries["done"]}/{libraries["total"]})</text>', svg)
        for name in names:
            self.assertEqual(svg.count(f"<title>{name}: "), 1)
        self.assertEqual(svg.count("<g><title>lib"), svg.count("</text>\n</g>", 0, svg.index("GPU shader instructions")))
        self.assertIn("<title>libSmall7: 1/2 (50%); shared by libAlias</title>", svg)

    def test_small_tier_is_a_grid_in_name_order(self):
        tiers = progress.library_tiers(self.many_libraries())
        grid, height = progress.tile_grid("Small system libraries", tiers[2], 0)
        labels = re.findall(r'paint-order="stroke">(Small\d+)</text>', "\n".join(grid))
        self.assertEqual(labels, sorted(labels, key=str.lower))
        self.assertEqual(height, progress.HEADER + -(-len(labels) // progress.GRID_COLUMNS) * progress.GRID_ROW)

    def test_few_libraries_draw_no_empty_tiers(self):
        libraries = progress.summarize([{"name": "libBig", "label": "Big", "done": 600, "todo": 0},
                                        {"name": "libSmall", "label": "Small", "done": 0, "todo": 400}])
        self.assertEqual(len(progress.library_tiers(libraries)), 1)
        svg = progress.render(libraries, self.SHADERS)
        self.assertIn(">Large system libraries: 60.0% (600/1000)</text>", svg)
        self.assertNotIn("Medium system libraries", svg)
        self.assertNotIn("Small system libraries", svg)

    DEJAVU_WIDTHS = {"C": 8.4, "D": 9.2, "G": 9.3, "M": 10.4, "W": 11.9, "a": 7.4, "b": 7.6, "d": 7.6, "e": 7.4, "g": 7.6,
                     "i": 3.3, "l": 3.3, "m": 11.7, "n": 7.6, "o": 7.3, "r": 4.9, "w": 9.8, ".": 3.8}

    def test_library_labels_end_inside_their_tiles(self):
        names = ("CommonGame", "WebWindow", "CommonDialogModeWindow", "illegalmodel", "ModeCommonGame", "MiddlewareCommon")
        for copies in (1, 6, 12):
            data = progress.summarize([{"name": f"{name}{i}", "label": name, "done": 1, "todo": 1}
                                       for name in names for i in range(copies)])
            grid, _ = progress.tile_grid("Small", data, 0)
            for drawn in (progress.render(data, self.SHADERS).split(">GPU shader")[0], "\n".join(grid)):
                tiles = re.findall(r'<rect x="([\d.]+)" y="[\d.]+" width="([\d.]+)" height="[\d.]+" fill="none"[^>]*>\n'
                                   r'<text x="([\d.]+)"[^>]*>([^<]+)<', drawn)
                self.assertEqual(len(tiles), len(names) * copies)
                for left, width, start, label in tiles:
                    end = float(start) + sum(self.DEJAVU_WIDTHS[c] for c in label)
                    self.assertLessEqual(end, float(left) + float(width) - 1, label)

    def test_cut_library_labels_are_marked_and_keep_both_ends(self):
        names = ("Web", "WebTrophyStreaming", "VideoStreamingEngineAudioOnly", "VideoStreamingEngine_sys")
        for width in (40, 60, 1000 / progress.GRID_COLUMNS):
            labels = [progress.library_label({"label": name}, width, progress.GRID_ROW) for name in names]
            self.assertEqual(labels[0], "Web")
            for name, label in zip(names[1:], labels[1:]):
                with self.subTest(name=name, width=width):
                    self.assertRegex(label, r"^\w+\.\.\w+$")
                    start, end = label.split("..")
                    self.assertTrue(name.startswith(start) and name.endswith(end), label)
        self.assertEqual(len(set(labels)), len(names))

    def test_colliding_library_labels_keep_distinct_letters(self):
        for names in (("AudioMixerAlpha", "AudioMixtureAlpha"), ("SaveData.native", "SaveDataDialog.native"),
                      ("VideoCoreInterface", "VideoCoreServerInterface")):
            with self.subTest(names=names):
                groups = [{"name": "libSce" + name, "label": name, "done": count, "todo": 0}
                          for name, count in zip(("Big", "Medium", *names), (1200, 40, 1, 1))]
                peers = [{"name": f"lib{i}", "label": str(i), "done": 1, "todo": 0} for i in range(14)]
                for layout in (groups, groups[2:] + peers):
                    svg = progress.render(progress.summarize(layout), self.SHADERS)
                    labels = re.findall(r'<title>libSce[^:]+:.*?font-size="12"[^>]*>([^<]*)<', svg, re.S)
                    cuts = [label for label in labels if ".." in label]
                    self.assertEqual(len(set(cuts)), 2)
                    for name, label in zip(names, cuts):
                        start, end = label.split("..")
                        self.assertTrue(start and end and name.startswith(start) and name.endswith(end))

    def test_shader_maps_keep_their_label_rule(self):
        forms = [{"name": name, "label": name, "done": count, "todo": 0}
                 for name, count in (("VOPC", 300), ("VOP1 in VOP3", 60), ("SOPC", 8))]
        shaders = progress.summarize(forms)
        rects = progress.squarify([g["done"] for g in forms], 0, progress.HEADER, progress.PANEL_WIDTH, progress.MAP_HEIGHT)
        expected = [progress.tile_label(g, w, h) for g, (_, _, w, h) in zip(forms, rects)]
        svg = progress.render(progress.summarize([]), shaders)
        self.assertEqual(re.findall(r'font-size="12"[^>]*>([^<]*)<', svg), [label for label in expected if label])
        self.assertEqual(progress.tile_label({"label": "SOPC"}, 31, 40), "SOP")

    def test_cells_without_area(self):
        self.assertEqual(progress.cells(5, 0, 0, 0, 10), [])
        self.assertEqual(progress.cells(5, 0, 0, -1, 10), [])


if __name__ == "__main__":
    unittest.main()
