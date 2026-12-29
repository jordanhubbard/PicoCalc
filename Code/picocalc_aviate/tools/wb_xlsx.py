"""Read the two supplied W&B workbook layouts without editing or recalculating them.

Mappings deliberately follow named sheets and cell addresses. Original numeric
moments, accounting conventions, missing inputs and assessment scope are retained.
No macros, external links, embedded images or spreadsheet formulas are executed.
"""

import hashlib
import io
import math
import posixpath
import xml.etree.ElementTree as ET
import zipfile
from datetime import datetime, timedelta

NS = {"s": "http://schemas.openxmlformats.org/spreadsheetml/2006/main"}
RID = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}id"


def require(ok, message):
    if not ok:
        raise ValueError(message)


class Workbook:
    def __init__(self, path):
        raw = path.read_bytes()
        require(len(raw) <= 16 * 1024 * 1024, "workbook exceeds 16 MiB")
        self.source = {
            "kind": "user-workbook",
            "path": str(path.resolve()),
            "sha256": hashlib.sha256(raw).hexdigest(),
            "cells": {},
        }
        self.sheets = {}
        with zipfile.ZipFile(io.BytesIO(raw)) as archive:

            def read(name):
                require(
                    archive.getinfo(name).file_size <= 2 * 1024 * 1024,
                    "worksheet XML exceeds bound",
                )
                return ET.fromstring(archive.read(name))

            strings = []
            if "xl/sharedStrings.xml" in archive.namelist():
                strings = [
                    "".join(t.text or "" for t in item.findall(".//s:t", NS))
                    for item in read("xl/sharedStrings.xml")
                ]
            rels = {
                r.attrib["Id"]: r.attrib["Target"]
                for r in read("xl/_rels/workbook.xml.rels")
            }
            for sheet in read("xl/workbook.xml").find("s:sheets", NS):
                target = rels[sheet.attrib[RID]]
                target = (
                    target.lstrip("/")
                    if target.startswith("/")
                    else posixpath.normpath("xl/" + target)
                )
                require(
                    target.startswith("xl/worksheets/"),
                    "unsupported worksheet relationship",
                )
                cells = {}
                for cell in read(target).findall(".//s:sheetData/s:row/s:c", NS):
                    value = cell.find("s:v", NS)
                    value = value.text if value is not None else None
                    formula = cell.find("s:f", NS)
                    if cell.get("t") == "s":
                        value = strings[int(value)]
                    elif cell.get("t") == "inlineStr":
                        value = "".join(
                            t.text or "" for t in cell.findall(".//s:t", NS)
                        )
                    cells[cell.attrib["r"]] = {
                        "value": value,
                        "formula": formula.text if formula is not None else None,
                        "type": cell.get("t"),
                    }
                self.sheets[sheet.attrib["name"]] = cells

    def cell(self, sheet, address):
        require(sheet in self.sheets, "missing worksheet: " + sheet)
        value = self.sheets[sheet].get(
            address, {"value": None, "formula": None, "type": None}
        )
        require(value["type"] != "e", "spreadsheet error at " + sheet + "!" + address)
        self.source["cells"][sheet + "!" + address] = value
        return value["value"]

    def number(self, sheet, address, optional=False):
        value = self.cell(sheet, address)
        if optional and value in (None, ""):
            return None
        try:
            result = float(value)
        except (ValueError, TypeError):
            raise ValueError(
                "missing numeric input: " + sheet + "!" + address
            ) from None
        require(math.isfinite(result), "nonfinite workbook value")
        return result

    def same(self, sheet, address, expected):
        actual = self.number(sheet, address)
        require(
            math.isclose(actual, expected, rel_tol=0, abs_tol=1e-8),
            "cached formula differs from source inputs: " + sheet + "!" + address,
        )

    def date(self, sheet, address):
        return (
            (datetime(1899, 12, 30) + timedelta(days=self.number(sheet, address)))
            .date()
            .isoformat()
        )


def station(key, name, kind, arm, maximum=None, **kwargs):
    return {
        "station_id": key,
        "name": name,
        "kind": kind,
        "arm_in": arm,
        "maximum_weight_lb": maximum,
        **kwargs,
    }


def from_xlsx(path, registration):
    try:
        book = Workbook(path)
    except (zipfile.BadZipFile, ET.ParseError, KeyError, IndexError) as error:
        raise ValueError("unsupported or corrupt workbook structure") from error
    if registration == "N198JJ":
        profile, audit = decathlon(book)
    elif registration == "N74628":
        profile, audit = tiger(book)
    else:
        raise ValueError("no workbook cell mapping for selected registration")
    require(
        str(book.cell("Takeoff loading", "B2")).startswith(registration),
        "workbook tail mismatch",
    )
    profile.update(
        schema="aviate/wb@1",
        registration=registration,
        takeoff_only=True,
        minimum_crew=1,
    )
    book.source.update(
        registration=registration,
        audit=audit,
        assessment="Takeoff W&B only; individual seat limits and fuel-burn/landing checks not supplied",
    )
    return profile, book.source


def decathlon(b):
    source, setup = "W&B source", "Garmin setup"
    require(b.cell(source, "C11") == "N198JJ", "source registration mismatch")
    empty = b.number(source, "C31")
    moment = b.number(source, "E31")
    b.same(
        source, "C31", math.fsum(b.number(source, "C" + str(r)) for r in range(27, 31))
    )
    b.same(
        source, "E31", math.fsum(b.number(source, "E" + str(r)) for r in range(27, 31))
    )
    gross, acro = b.number(source, "C42"), b.number(source, "C43")
    breakpoint = b.number(source, "C44")
    fwd, aft = b.number(source, "D44"), b.number(source, "E44")
    top_fwd = b.number(source, "D42")
    require(
        0 < empty < breakpoint < acro <= gross and fwd <= top_fwd < aft,
        "invalid category envelope",
    )
    b.same(
        source,
        "D43",
        fwd + (acro - breakpoint) * (top_fwd - fwd) / (gross - breakpoint),
    )
    require(
        b.number(source, "E43") == aft == b.number(source, "E42"),
        "different category aft limits unsupported",
    )
    restore = b.number(setup, "C30")
    reference, onboard, density = (b.number(setup, c) for c in ("C59", "C60", "C61"))
    oil_arm = b.number(setup, "C26")
    require(
        restore > 0 and density > 0 and reference > 0,
        "invalid drainable oil references",
    )
    oil_added = restore + (onboard - reference) * density
    b.same(setup, "C63", oil_added)
    b.same(setup, "C64", empty + oil_added)
    b.same(setup, "C65", moment + oil_added * oil_arm)
    pilot_arm = b.number(setup, "C22", optional=True)
    require(pilot_arm is None or pilot_arm > 0, "pilot seat arm must be positive")
    passenger_arm, baggage_arm, fuel_arm = (
        b.number(setup, c) for c in ("C23", "C24", "C25")
    )
    capacity, fuel_density, baggage_max = (
        b.number(setup, c) for c in ("C27", "C28", "C29")
    )
    defaults = [
        b.number("Takeoff loading", "C" + str(i), optional=True) for i in (18, 19, 20)
    ]
    fuel_lb = b.number("Takeoff loading", "C21", optional=True)
    date = b.date(source, "C10")
    review = b.cell("Calculation checks", "G9")
    profile = {
        "name": "8KCAB Super Decathlon",
        "basis": date
        + "; licensed empty + oil"
        + ("; source review flagged" if str(review).startswith("Review") else ""),
        "empty_weight_lb": empty,
        "empty_moment_lb_in": moment,
        "weight_limits": {"ramp_lb": gross, "takeoff_lb": gross},
        "acrobatic_maximum_lb": acro,
        "positive_editable_arms": True,
        "stations": [
            station(
                "pilot",
                "Front pilot + parachute",
                "occupant",
                pilot_arm,
                crew=True,
                required=True,
                editable_arm=True,
            ),
            station("rear", "Rear + parachute", "occupant", passenger_arm),
            station("baggage", "Baggage", "baggage", baggage_arm, baggage_max),
        ],
        "fuel_tanks": [
            {
                "tank_id": "usable",
                "name": "Usable fuel",
                "usable_capacity_gal": capacity,
                "density_lb_per_gal": fuel_density,
                "arm_in": fuel_arm,
            }
        ],
        "envelope": [
            {"weight_lb": empty, "forward_in": fwd, "aft_in": aft},
            {"weight_lb": breakpoint, "forward_in": fwd, "aft_in": aft},
            {"weight_lb": gross, "forward_in": top_fwd, "aft_in": aft},
        ],
        "oil": {
            "reference_qt": reference,
            "base_lb": restore,
            "density_lb_per_qt": density,
            "arm_in": oil_arm,
            "minimum_qt": max(0, reference - restore / density),
            "maximum_qt": reference,
            "default_qt": onboard,
        },
        "default_load": {
            "station_lb": [w if w is not None else 0 for w in defaults],
            "fuel_gal": [fuel_lb / fuel_density if fuel_lb is not None else 0],
        },
    }
    if b.cell(setup, "B73") == "Actual pilot seat position":
        forward, aft_arm = (b.number(setup, c) for c in ("C74", "C75"))
        require(0 < forward < aft_arm, "invalid pilot seat arm endpoints")
        selection = b.cell(setup, "C73")
        require(
            selection in (None, "Select", "Forward", "Aft", "Manual"),
            "invalid pilot seat position selection",
        )
        manual = b.number(setup, "C76", optional=True)
        expected = {"Forward": forward, "Aft": aft_arm, "Manual": manual}.get(selection)
        require(expected is None or 0 < expected <= 1e5, "invalid manual pilot arm")
        require(
            (expected is None and pilot_arm is None)
            or (
                expected is not None
                and pilot_arm is not None
                and math.isclose(expected, pilot_arm, abs_tol=1e-8)
            ),
            "pilot arm cache disagrees with seat selection; recalculate workbook",
        )
        profile["stations"][0]["seat_arm_presets"] = {
            "forward_in": forward,
            "aft_in": aft_arm,
            "source": "American Champion SL448 p.2; chart-derived approximate arms",
        }
    return profile, {
        "date": date,
        "recorded_empty_lb": empty,
        "recorded_empty_moment": moment,
        "oil_adjustment_lb": oil_added,
        "operating_empty_lb": empty + oil_added,
        "operating_empty_moment": moment + oil_added * oil_arm,
        "pilot_arm_missing": pilot_arm is None,
        "source_check": review,
        "note": "Recorded moment retained; wheel-derived CG discrepancy is not repaired or hidden.",
    }


def tiger(b):
    source, setup = "W&B", "Takeoff loading"
    require(b.cell(source, "C15") == "N74628", "source registration mismatch")
    empty, moment = b.number(source, "D53"), b.number(source, "F53")
    previous_w, previous_m = b.number(source, "D21"), b.number(source, "F21")
    removed_w = math.fsum(b.number(source, "C" + str(i)) for i in range(25, 36))
    removed_m = math.fsum(b.number(source, "E" + str(i)) for i in range(25, 36))
    added_w = math.fsum(b.number(source, "C" + str(i)) for i in range(40, 49))
    added_m = math.fsum(b.number(source, "E" + str(i)) for i in range(40, 49))
    b.same(source, "D53", previous_w - removed_w + added_w)
    b.same(source, "F53", previous_m - removed_m + added_m)
    front, rear, bag, fuel_arm, oil_arm = (
        b.number(setup, "C" + str(i)) for i in range(35, 40)
    )
    fuel_density, oil_density, gross, bag_max, capacity = (
        b.number(setup, "C" + str(i)) for i in range(40, 45)
    )
    breakpoint, fwd, top_fwd, aft, oil_capacity = (
        b.number(setup, "C" + str(i)) for i in range(45, 50)
    )
    included, onboard = b.number(setup, "C26"), b.number(setup, "C27")
    require(
        fuel_density > 0
        and oil_density > 0
        and 0 < breakpoint < gross
        and fwd <= top_fwd < aft,
        "invalid loading geometry",
    )
    # Two quarts is the sheet's explicit C32 validation bound, not an inferred AFM minimum.
    require(
        "C27>=2" in (b.sheets[setup]["C32"]["formula"] or "").replace(" ", ""),
        "oil validation formula changed; review the cell mapping",
    )
    b.cell(setup, "C32")
    minimum_oil = 2
    floor = empty + (minimum_oil - included) * oil_density
    weights = [b.number(setup, "C" + str(i)) for i in range(16, 21)]
    fuel_lb = b.number(setup, "C21")
    oil_delta = (onboard - included) * oil_density
    total = math.fsum([empty, *weights, fuel_lb, oil_delta])
    total_moment = math.fsum(
        [
            moment,
            weights[0] * front,
            weights[1] * front,
            weights[2] * rear,
            weights[3] * rear,
            weights[4] * bag,
            fuel_lb * fuel_arm,
            oil_delta * oil_arm,
        ]
    )
    b.same(setup, "C23", total)
    b.same(setup, "E23", total_moment)
    b.same(setup, "C6", total)
    b.same(setup, "E6", total_moment / total)
    date = b.date(source, "C10")
    return {
        "name": "Grumman AA-5B Tiger",
        "basis": date
        + "; recorded empty includes "
        + f"{included:g}"
        + " qt oil; takeoff only",
        "empty_weight_lb": empty,
        "empty_moment_lb_in": moment,
        "weight_limits": {"ramp_lb": gross, "takeoff_lb": gross},
        "stations": [
            station("pilot", "Pilot", "occupant", front, crew=True, required=True),
            station("front", "Front passenger", "occupant", front),
            station("rear-left", "Rear passenger left", "occupant", rear),
            station("rear-right", "Rear passenger right", "occupant", rear),
            station("baggage", "Baggage", "baggage", bag, bag_max),
        ],
        "fuel_tanks": [
            {
                "tank_id": "usable",
                "name": "Usable fuel",
                "usable_capacity_gal": capacity,
                "density_lb_per_gal": fuel_density,
                "arm_in": fuel_arm,
            }
        ],
        "envelope": [
            {"weight_lb": min(empty, floor), "forward_in": fwd, "aft_in": aft},
            {"weight_lb": breakpoint, "forward_in": fwd, "aft_in": aft},
            {"weight_lb": gross, "forward_in": top_fwd, "aft_in": aft},
        ],
        "oil": {
            "reference_qt": included,
            "base_lb": 0,
            "density_lb_per_qt": oil_density,
            "arm_in": oil_arm,
            "minimum_qt": minimum_oil,
            "maximum_qt": oil_capacity,
            "default_qt": onboard,
        },
        "default_load": {"station_lb": weights, "fuel_gal": [fuel_lb / fuel_density]},
    }, {
        "date": date,
        "recorded_empty_lb": empty,
        "recorded_empty_moment": moment,
        "oil_adjustment_lb": oil_delta,
        "expected_takeoff": {
            "weight": total,
            "moment": total_moment,
            "cg": total_moment / total,
        },
        "note": "Includes the owner-confirmed oil basis; uses recorded moment, not rounded CG.",
    }
