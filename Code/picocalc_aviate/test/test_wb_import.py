"""Import contracts and independently captured Aviation SDK numerical vectors."""

import copy
import importlib.util
import json
import sqlite3
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("wb_import", ROOT / "tools/wb_import.py")
wb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wb)
DEMO = json.loads((ROOT / "aircraft/wb_demo.json").read_text())


def catalog(registration="TAIL1", prefix="one", weight=1500, moment=60000):
    c = copy.deepcopy(DEMO)
    c.update(
        state="entered",
        datum_id="fixture-datum",
        empty_weight_convention="basic-empty-includes-unusable",
        fuel_quantity_basis="usable",
        seat_count=3,
        seats=[
            {
                "seat_id": s["station_id"],
                "station_id": s["station_id"],
                "role": "pilot" if i == 0 else "occupant",
            }
            for i, s in enumerate(c["stations"][:3])
        ],
        required_crew_seat_ids=["pilot"],
    )
    for station in c["stations"]:
        station.pop("crew", None)
        station.pop("required", None)
    for rule in c["fuel_loading_rules"]:
        rule["kind"] = "maximum-imbalance"
    tail = {
        "id": prefix + "-tail",
        "kind": "tail",
        "revision": 2,
        "data": {
            "state": "entered",
            "registration": registration,
            "name": "Synthetic test tail",
            "configuration_id": prefix + "-config",
            "configuration_revision": 3,
            "current_empty_record_id": prefix + "-empty",
        },
    }
    config = {
        "id": prefix + "-config",
        "kind": "configuration",
        "revision": 3,
        "data": c,
    }
    empty = {
        "id": prefix + "-empty",
        "kind": "empty_record",
        "revision": 4,
        "data": {
            "state": "entered",
            "tail_id": tail["id"],
            "configuration_id": config["id"],
            "configuration_revision": 3,
            "empty_weight_lb": weight,
            "empty_position": {"kind": "moment", "moment_lb_in": moment},
            "datum_id": "fixture-datum",
            "empty_weight_convention": "basic-empty-includes-unusable",
            "measured_on": "2026-12-01",
        },
    }
    return [tail, config, empty]


class ImportTests(unittest.TestCase):
    def test_distinct_tail_empty_conditions(self):
        rows = catalog() + catalog("TAIL2", "two", 1527.25, 61001.125)
        before = copy.deepcopy(rows)
        one, source1 = wb.catalog_profile(rows, "TAIL1")
        two, source2 = wb.catalog_profile(rows, "TAIL2")
        self.assertEqual(two["empty_weight_lb"], 1527.25)
        self.assertEqual(two["empty_moment_lb_in"], 61001.125)
        self.assertNotEqual(wb.encode(one, source1)[1], wb.encode(two, source2)[1])
        self.assertEqual(rows, before)

    def test_stale_or_foreign_empty_is_refused(self):
        for field, value in [
            ("configuration_revision", 2),
            ("configuration_id", "foreign"),
            ("tail_id", "foreign"),
        ]:
            rows = catalog()
            rows[2]["data"][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                wb.catalog_profile(rows, "TAIL1")

    def test_empty_arm_preserves_signed_precision(self):
        rows = catalog()
        rows[2]["data"]["empty_position"] = {
            "kind": "arm",
            "arm_in": -3.141592653589793,
        }
        p, _ = wb.catalog_profile(rows, "TAIL1")
        self.assertEqual(p["empty_moment_lb_in"], -3.141592653589793 * 1500)

    def test_no_invented_datum_convention_or_fuel_basis(self):
        for field, value in [
            ("datum_id", None),
            ("empty_weight_convention", "unknown"),
            ("fuel_quantity_basis", "total"),
        ]:
            rows = catalog()
            rows[1]["data"][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                wb.catalog_profile(rows, "TAIL1")

    def test_shared_seat_station_limit_is_retained(self):
        rows = catalog()
        c = rows[1]["data"]
        c["seats"][1]["station_id"] = "pilot"
        c["stations"].pop(1)
        p, source = wb.catalog_profile(rows, "TAIL1")
        self.assertEqual(
            p["station_group_limits"][0]["station_ids"], ["pilot", "copilot"]
        )
        self.assertEqual(p["station_group_limits"][0]["maximum_weight_lb"], 300)
        wb.encode(p, source)

    def test_read_only_database_is_unchanged(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "library.sqlite3"
            with sqlite3.connect(path) as db:
                db.execute(
                    "CREATE TABLE wb_catalog_records (id TEXT, kind TEXT, revision INTEGER, payload TEXT)"
                )
                for row in catalog():
                    db.execute(
                        "INSERT INTO wb_catalog_records VALUES (?,?,?,?)",
                        (
                            row["id"],
                            row["kind"],
                            row["revision"],
                            json.dumps(row["data"]),
                        ),
                    )
            original = path.read_bytes()
            rows = wb.database_records(path)
            p, source = wb.catalog_profile(rows, "TAIL1")
            wb.encode(p, source)
            self.assertEqual(path.read_bytes(), original)
            missing = Path(tmp) / "missing.sqlite3"
            with self.assertRaises(sqlite3.Error):
                wb.database_records(missing)
            self.assertFalse(missing.exists())

    def test_unsupported_or_invalid_geometry_is_refused(self):
        for change in ("count", "nan", "curve", "group", "duplicate"):
            p = copy.deepcopy(DEMO)
            if change == "count":
                p["envelope"] *= 17
            elif change == "nan":
                p["empty_weight_lb"] = float("nan")
            elif change == "curve":
                p["fuel_tanks"][0]["arm_in"] = None
                p["fuel_tanks"][0]["moment_curve"] = [
                    {"usable_gallons": 1, "moment_lb_in": 20},
                    {"usable_gallons": 20, "moment_lb_in": 100},
                ]
            elif change == "group":
                p["station_group_limits"] = [
                    {
                        "name": "Missing",
                        "station_ids": ["unknown"],
                        "maximum_weight_lb": 120,
                    }
                ]
            else:
                p["stations"].append(p["stations"][0])
            with self.subTest(change=change), self.assertRaises(ValueError):
                wb.encode(p)

    def test_sdk_conformance_vectors(self):
        vectors = json.loads((ROOT / "test/wb_sdk_vectors.json").read_text())
        with tempfile.TemporaryDirectory() as tmp:
            for case in vectors["cases"]:
                with self.subTest(case=case["name"]):
                    data, _ = wb.encode(case["profile"])
                    target = Path(tmp) / "case.WBP"
                    target.write_bytes(data)
                    output = subprocess.check_output(
                        [
                            str(ROOT / "aviate"),
                            "wb-calc",
                            str(target),
                            *map(str, case["inputs"]),
                        ],
                        text=True,
                    )
                    result = json.loads(output)
                    self.assertEqual(result["path_ok"], case["path_ok"])
                    self.assertEqual(result["problems"] == 0, case["within_limits"])
                    for actual, expected in zip(result["phase"], case["phase"]):
                        for field in ("weight", "moment", "cg"):
                            self.assertAlmostEqual(
                                actual[field], expected[field], places=8
                            )


if __name__ == "__main__":
    unittest.main()
