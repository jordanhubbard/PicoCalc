"""Synthetic workbooks exercise the real cell mappings without publishing tail data."""

import importlib.util
import json
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / (name + ".py"))
    obj = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(obj)
    return obj


importer, xlsx = module("wb_import"), module("wb_xlsx")
NS = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
RNS = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"


def write_workbook(path, sheets):
    workbook = ET.Element("workbook", xmlns=NS)
    listed = ET.SubElement(workbook, "sheets")
    relations = ET.Element(
        "Relationships",
        xmlns="http://schemas.openxmlformats.org/package/2006/relationships",
    )
    with zipfile.ZipFile(path, "w") as archive:
        for i, (name, cells) in enumerate(sheets.items(), 1):
            ET.SubElement(
                listed,
                "sheet",
                name=name,
                sheetId=str(i),
                attrib={"{" + RNS + "}id": "r" + str(i)},
            )
            ET.SubElement(
                relations,
                "Relationship",
                Id="r" + str(i),
                Target=f"worksheets/sheet{i}.xml",
                Type=RNS + "/worksheet",
            )
            sheet = ET.Element("worksheet", xmlns=NS)
            data = ET.SubElement(sheet, "sheetData")
            rows = {}
            for address, value in cells.items():
                number = int("".join(c for c in address if c.isdigit()))
                if number not in rows:
                    rows[number] = ET.SubElement(data, "row", r=str(number))
                row = rows[number]
                cell = ET.SubElement(row, "c", r=address)
                if isinstance(value, str):
                    cell.set("t", "inlineStr")
                    ET.SubElement(ET.SubElement(cell, "is"), "t").text = value
                else:
                    if isinstance(value, tuple):
                        ET.SubElement(cell, "f").text, value = value
                    ET.SubElement(cell, "v").text = str(value)
            archive.writestr(f"xl/worksheets/sheet{i}.xml", ET.tostring(sheet))
        archive.writestr("xl/workbook.xml", ET.tostring(workbook))
        archive.writestr("xl/_rels/workbook.xml.rels", ET.tostring(relations))


def decathlon_fixture():
    return {
        "Takeoff loading": {"B2": "N198JJ synthetic workbook fixture"},
        "W&B source": {
            "C11": "N198JJ",
            "C10": 45000,
            "C31": 1000,
            "E31": 12000,
            "C27": 1000,
            "C28": -12,
            "C29": 6,
            "C30": 6,
            "E27": 12000,
            "E28": 120,
            "E29": -60,
            "E30": -60,
            "C42": 2000,
            "D42": 18,
            "E42": 20,
            "C43": 1600,
            "D43": 14,
            "E43": 20,
            "C44": 1200,
            "D44": 10,
            "E44": 20,
        },
        "Garmin setup": {
            "C30": 12,
            "C59": 8,
            "C60": 6,
            "C61": 2,
            "C26": -10,
            "C63": 8,
            "C64": 1008,
            "C65": 11920,
            "C23": 40,
            "C24": 70,
            "C25": 25,
            "C27": 40,
            "C28": 6,
            "C29": 100,
        },
        "Calculation checks": {"G9": "Review source"},
    }


def tiger_fixture():
    source = {
        "C15": "N74628",
        "C10": 45000,
        "D53": 1500,
        "F53": 126000,
        "D21": 1600,
        "F21": 136000,
    }
    for i in range(25, 36):
        source["C" + str(i)] = 150 if i == 25 else 0
        source["E" + str(i)] = 13000 if i == 25 else 0
    for i in range(40, 49):
        source["C" + str(i)] = 50 if i == 40 else 0
        source["E" + str(i)] = 3000 if i == 40 else 0
    setup = {
        "B2": "N74628 synthetic workbook fixture",
        "C26": 4,
        "C27": 3,
        "C32": ("AND(C27>=2,C27<=C49)", 1),
        "C16": 200,
        "C17": 150,
        "C18": 0,
        "C19": 0,
        "C20": 10,
        "C21": 60,
        "C23": 1918,
        "E23": 164640,
        "C6": 1918,
        "E6": 164640 / 1918,
    }
    for i, value in enumerate(
        [90, 125, 150, 95, 30, 6, 2, 2500, 100, 50, 2000, 80, 88, 95, 8], 35
    ):
        setup["C" + str(i)] = value
    return {"Takeoff loading": setup, "W&B": source}


class WorkbookTests(unittest.TestCase):
    def convert(self, tmp, tail, sheets):
        path = Path(tmp) / "source.xlsx"
        write_workbook(path, sheets)
        original = path.read_bytes()
        profile, source = xlsx.from_xlsx(path, tail)
        self.assertEqual(path.read_bytes(), original)
        target = Path(tmp) / (tail + ".WBP")
        target.write_bytes(importer.encode(profile, source)[0])
        return profile, source, target

    def test_missing_arm_and_licensed_oil_are_preserved(self):
        with tempfile.TemporaryDirectory() as tmp:
            p, source, target = self.convert(tmp, "N198JJ", decathlon_fixture())
            self.assertEqual(p["empty_weight_lb"], 1000)
            self.assertEqual(p["empty_moment_lb_in"], 12000)
            self.assertIsNone(p["stations"][0]["arm_in"])
            self.assertTrue(source["audit"]["pilot_arm_missing"])
            self.assertEqual(source["audit"]["oil_adjustment_lb"], 8)
            args = [
                str(ROOT / "aviate"),
                "wb-calc",
                str(target),
                "180",
                "0",
                "0",
                "0",
                "0",
                "0",
            ]
            bad = subprocess.run(args, text=True, capture_output=True, check=False)
            self.assertNotEqual(bad.returncode, 0)
            self.assertIn("missing station arm", bad.stderr)
            result = json.loads(
                subprocess.check_output([*args, "--arm=0:20"], text=True)
            )
            self.assertFalse(result["path_checked"])
            self.assertIsNone(result["path_ok"])
            self.assertAlmostEqual(result["phase"][1]["weight"], 1188)
            self.assertAlmostEqual(result["phase"][1]["moment"], 15520)
            self.assertEqual(source["audit"]["source_check"], "Review source")

    def test_seat_presets_and_cached_selection(self):
        for choice, arm in (
            ("Select", None),
            ("Forward", 13),
            ("Aft", 16),
            ("Manual", 14.5),
        ):
            sheets = decathlon_fixture()
            sheets["Garmin setup"].update(
                {
                    "B73": "Actual pilot seat position",
                    "C73": choice,
                    "C74": 13,
                    "C75": 16,
                    "C76": 14.5,
                    "C22": arm,
                }
            )
            if arm is None:
                del sheets["Garmin setup"]["C22"]
            with self.subTest(choice=choice), tempfile.TemporaryDirectory() as tmp:
                p, _, target = self.convert(tmp, "N198JJ", sheets)
                self.assertEqual(int.from_bytes(target.read_bytes()[6:8], "little"), 3)
                self.assertEqual(p["stations"][0]["seat_arm_presets"]["aft_in"], 16)
                args = [
                    str(ROOT / "aviate"),
                    "wb-calc",
                    str(target),
                    "180",
                    "0",
                    "0",
                    "0",
                    "0",
                    "0",
                ]
                result = subprocess.run(args, text=True, capture_output=True, check=False)
                if arm is None:
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("missing station arm", result.stderr)
                else:
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertAlmostEqual(
                        json.loads(result.stdout)["phase"][1]["moment"],
                        11920 + 180 * arm,
                    )
                sheets["Garmin setup"]["C22"] = 99
                with self.assertRaisesRegex(ValueError, "cache disagrees"):
                    self.convert(tmp, "N198JJ", sheets)

    def test_recorded_oil_and_saved_load_match(self):
        with tempfile.TemporaryDirectory() as tmp:
            p, source, target = self.convert(tmp, "N74628", tiger_fixture())
            self.assertEqual(p["empty_moment_lb_in"], 126000)
            self.assertEqual(p["default_load"]["station_lb"], [200, 150, 0, 0, 10])
            args = [
                str(ROOT / "aviate"),
                "wb-calc",
                str(target),
                "200",
                "150",
                "0",
                "0",
                "10",
                "10",
                "0",
                "0",
            ]
            result = json.loads(subprocess.check_output(args, text=True))
            self.assertEqual(result["problems"], 0)
            expected = source["audit"]["expected_takeoff"]
            for key in ("weight", "moment", "cg"):
                self.assertAlmostEqual(result["phase"][1][key], expected[key], places=8)
            low = json.loads(subprocess.check_output([*args, "--oil=2"], text=True))
            self.assertAlmostEqual(low["phase"][1]["weight"], 1916)
            self.assertAlmostEqual(low["phase"][1]["moment"], 164580)

    def test_stale_formula_cache_is_refused(self):
        sheets = tiger_fixture()
        sheets["Takeoff loading"]["C23"] = 1919
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "stale.xlsx"
            write_workbook(path, sheets)
            with self.assertRaisesRegex(ValueError, "cached formula differs"):
                xlsx.from_xlsx(path, "N74628")

    def test_invalid_oil_settings_are_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            p, _, _ = self.convert(tmp, "N74628", tiger_fixture())
            p["oil"]["density_lb_per_qt"] = 101
            with self.assertRaises(ValueError):
                importer.encode(p)
            p["oil"] = {}
            with self.assertRaises(ValueError):
                importer.encode(p)

    def test_wrong_tail_is_refused(self):
        sheets = tiger_fixture()
        sheets["W&B"]["C15"] = "OTHER"
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wrong.xlsx"
            write_workbook(path, sheets)
            with self.assertRaisesRegex(ValueError, "registration mismatch"):
                xlsx.from_xlsx(path, "N74628")


if __name__ == "__main__":
    unittest.main()
