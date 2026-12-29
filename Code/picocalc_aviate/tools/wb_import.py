#!/usr/bin/env python3
"""Copy selected Aviation catalog records or W&B workbooks into offline WBP1 files.

Reads sources only. No network requests, source edits, or review grants.
Private snapshots and binaries belong in .deps/wb, outside version control.
"""

import argparse
import hashlib
import json
import math
import re
import sqlite3
import struct
import unicodedata
import zlib
from pathlib import Path

MAX_BYTES = 8192
PHASES = ("ramp_lb", "takeoff_lb", "landing_lb", "zero_fuel_lb")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def num(value, label, low=-1e12, high=1e12):
    require(
        type(value) in (int, float) and math.isfinite(value) and low <= value <= high,
        label + " is missing or outside device bounds",
    )
    return float(value)


def label(value, size):
    require(isinstance(value, str) and value.strip(), "a display label is missing")
    result = unicodedata.normalize("NFKD", value).encode("ascii", "replace").decode()
    result = "".join(c if 32 <= ord(c) <= 126 else " " for c in result)
    return result[: size - 1].encode().ljust(size, b"\0")


def encode(profile, identity=None):
    """Encode the public portable schema; all numerical source values stay exact doubles."""
    require(profile.get("schema") == "aviate/wb@1", "expected aviate/wb@1 profile")
    registration = profile["registration"]
    require(
        isinstance(registration, str) and re.fullmatch(r"[A-Z0-9-]{1,8}", registration),
        "registration must fit an 8.3 filename",
    )
    canonical = json.dumps(
        identity if identity is not None else profile,
        sort_keys=True,
        separators=(",", ":"),
        allow_nan=False,
    ).encode()
    fingerprint = hashlib.sha256(canonical).hexdigest()
    body = bytearray(
        label(registration, 9)
        + label(profile["name"], 41)
        + label(profile["basis"], 81)
        + label(fingerprint, 65)
    )
    empty_weight = num(profile["empty_weight_lb"], "empty weight", 1e-9, 1e6)
    empty_moment = num(profile["empty_moment_lb_in"], "empty moment")
    body += struct.pack("<dd", empty_weight, empty_moment)
    limits = profile.get("weight_limits", {})
    na = limits.get("not_applicable", {})
    require(
        set(na) <= set(PHASES)
        and all(isinstance(s, str) and s.strip() for s in na.values()),
        "invalid not-applicable phase limits",
    )
    mask = 0
    for i, phase in enumerate(PHASES):
        value = limits.get(phase)
        require(
            not (phase in na and value is not None),
            "phase has both numeric and N/A limit",
        )
        body += struct.pack("<d", -1 if value is None else num(value, phase, 0, 1e6))
        if phase in na:
            mask |= 1 << i
    stations, tanks = profile["stations"], profile["fuel_tanks"]
    envelope = sorted(profile.get("envelope", []), key=lambda e: e["weight_lb"])
    groups, rules = (
        profile.get("station_group_limits", []),
        profile.get("fuel_loading_rules", []),
    )
    for items, lo, hi, name in (
        (stations, 1, 12, "stations"),
        (tanks, 1, 4, "tanks"),
        (envelope, 0, 32, "envelope"),
        (groups, 0, 8, "groups"),
        (rules, 0, 8, "rules"),
    ):
        require(
            isinstance(items, list) and lo <= len(items) <= hi,
            "too many or missing " + name,
        )
    require(len(envelope) != 1, "envelope requires two or more rows")
    minimum_crew = profile.get("minimum_crew") or 0
    require(
        type(minimum_crew) is int and 0 <= minimum_crew <= 8, "invalid minimum crew"
    )
    body += bytes(
        (
            mask,
            minimum_crew,
            len(stations),
            len(tanks),
            len(envelope),
            len(groups),
            len(rules),
        )
    )
    station_ids, tank_ids = [], []
    editable_arms = missing_arms = 0
    for index, s in enumerate(stations):
        require(s["station_id"] not in station_ids, "duplicate station identifier")
        station_ids.append(s["station_id"])
        kind = ("occupant", "baggage", "equipment").index(s["kind"])
        crew, required = bool(s.get("crew")), bool(s.get("required"))
        require(not (crew or required) or kind == 0, "crew must be an occupant")
        require(not required or crew, "required seat must be a crew seat")
        maximum = s.get("maximum_weight_lb")
        arm = s.get("arm_in")
        if s.get("editable_arm"):
            editable_arms |= 1 << index
        if arm is None:
            require(s.get("editable_arm"), "missing arm needs an explicit setup field")
            missing_arms |= 1 << index
        body += label(s["name"], 25) + struct.pack(
            "<ddBBB",
            0 if arm is None else num(arm, "station arm", -1e5, 1e5),
            -1 if maximum is None else num(maximum, "station maximum", 0, 1e6),
            kind,
            crew,
            required,
        )
    for t in tanks:
        require(t["tank_id"] not in tank_ids, "duplicate tank identifier")
        tank_ids.append(t["tank_id"])
        capacity = num(t["usable_capacity_gal"], "usable tank capacity", 1e-9, 1e5)
        density = num(t["density_lb_per_gal"], "fuel density", 1e-9, 100)
        curve = sorted(t.get("moment_curve", []), key=lambda row: row["usable_gallons"])
        require(len(curve) != 1 and len(curve) <= 16, "fuel curve requires 2..16 rows")
        require(not curve or t.get("arm_in") is None, "choose fuel arm or moment curve")
        arm = 0 if curve else num(t.get("arm_in"), "fuel arm", -1e5, 1e5)
        body += label(t["name"], 25) + struct.pack(
            "<dddB", capacity, density, arm, len(curve)
        )
        previous = -1
        for row in curve:
            gallons = num(row["usable_gallons"], "curve gallons", 0, capacity)
            require(gallons > previous, "duplicate fuel curve quantity")
            previous = gallons
            body += struct.pack("<dd", gallons, num(row["moment_lb_in"], "fuel moment"))
        if curve:
            require(
                curve[0]["usable_gallons"] == 0
                and curve[-1]["usable_gallons"] == capacity
                and curve[0]["moment_lb_in"] == 0,
                "fuel curve must cover zero through full usable capacity",
            )
    previous = 0
    for e in envelope:
        w = num(e["weight_lb"], "envelope weight", 1e-9, 1e6)
        fwd, aft = (
            num(e["forward_in"], "forward CG", -1e5, 1e5),
            num(e["aft_in"], "aft CG", -1e5, 1e5),
        )
        require(w > previous and fwd <= aft, "invalid or duplicate envelope rows")
        body += struct.pack("<ddd", w, fwd, aft)
        previous = w

    def members(ids, known):
        require(
            isinstance(ids, list)
            and ids
            and len(set(ids)) == len(ids)
            and all(i in known for i in ids),
            "constraint must reference unique known members",
        )
        return sum(1 << known.index(i) for i in ids)

    for g in groups:
        body += label(g["name"], 25) + struct.pack(
            "<Hd",
            members(g["station_ids"], station_ids),
            num(g["maximum_weight_lb"], "group limit", 0, 1e6),
        )
    for r in rules:
        body += label(r["name"], 25) + struct.pack(
            "<Bd",
            members(r["tank_ids"], tank_ids),
            num(r["maximum_imbalance_gal"], "imbalance limit", 0, 1e5),
        )
    version = 1
    if (
        any(
            key in profile
            for key in ("oil", "takeoff_only", "acrobatic_maximum_lb", "default_load")
        )
        or editable_arms
    ):
        version = 2
        require(
            type(profile.get("takeoff_only", False)) is bool, "invalid assessment scope"
        )
        oil = profile.get("oil")
        require(
            oil is None or (isinstance(oil, dict) and oil),
            "oil settings must be a complete object",
        )
        scope = int(profile.get("takeoff_only", False)) | (
            2 if profile.get("positive_editable_arms") else 0
        )
        body += struct.pack(
            "<BHHB", scope, editable_arms, missing_arms, int(oil is not None)
        )
        if oil:
            quantities = [
                num(oil[key], "oil " + key, low, high)
                for key, low, high in (
                    ("reference_qt", 0, 100),
                    ("base_lb", -1000, 1000),
                    ("density_lb_per_qt", 1e-9, 100),
                    ("arm_in", -1e5, 1e5),
                    ("minimum_qt", 0, 100),
                    ("maximum_qt", 0, 100),
                    ("default_qt", 0, 100),
                )
            ]
            reference, _base, density, arm, minimum, maximum, default = quantities
            require(
                reference >= 0
                and density > 0
                and 0 <= minimum <= default <= maximum <= 100,
                "invalid oil accounting quantities",
            )
        else:
            quantities = [0] * 7
        body += struct.pack("<7d", *quantities)
        acro = num(profile.get("acrobatic_maximum_lb", 0), "acrobatic maximum", 0, 1e6)
        require(
            not acro or limits.get("takeoff_lb", -1) >= acro,
            "invalid acrobatic maximum",
        )
        body += struct.pack("<d", acro)
        defaults = profile.get("default_load", {})
        weights = defaults.get("station_lb", [0] * len(stations))
        fuel = defaults.get("fuel_gal", [0] * len(tanks))
        require(
            len(weights) == len(stations) and len(fuel) == len(tanks),
            "default load count mismatch",
        )
        body += struct.pack(
            "<12d",
            *[num(w, "saved load", 0, 1e6) for w in weights],
            *([0] * (12 - len(weights))),
        )
        body += struct.pack(
            "<4d",
            *[
                num(g, "saved fuel", 0, t["usable_capacity_gal"])
                for g, t in zip(fuel, tanks)
            ],
            *([0] * (4 - len(fuel))),
        )
    seat_arms = 0
    endpoints = []
    for i in range(12):
        pair = stations[i].get("seat_arm_presets") if i < len(stations) else None
        if pair is not None:
            require(
                stations[i].get("editable_arm"), "seat presets require editable arm"
            )
            forward = num(pair["forward_in"], "forward arm", 1e-9, 1e5)
            aft = num(pair["aft_in"], "aft arm", 1e-9, 1e5)
            require(forward < aft, "invalid seat arm endpoints")
            seat_arms |= 1 << i
            endpoints.extend((forward, aft))
        else:
            endpoints.extend((0, 0))
    if seat_arms:
        version = 3
        body += struct.pack("<H24d", seat_arms, *endpoints)
    require(len(body) + 12 <= MAX_BYTES, "profile exceeds 8 KB device bound")
    return b"WBP1" + struct.pack(
        "<HHI", len(body) + 12, version, zlib.crc32(body)
    ) + body, fingerprint


def catalog_profile(records, registration):
    by_id = {r["id"]: r for r in records}
    require(len(by_id) == len(records), "duplicate catalog record IDs")
    tails = [
        r
        for r in records
        if r["kind"] == "tail" and r["data"]["registration"] == registration
    ]
    require(
        len(tails) == 1,
        "exactly one selected tail must exist in the snapshot: " + registration,
    )
    tail = tails[0]

    def get(key, kind):
        row = by_id.get(key)
        require(
            row is not None and row.get("kind") == kind,
            "missing bound " + kind + " record",
        )
        require(
            type(row.get("revision")) is int and row["revision"] > 0,
            "missing record revision",
        )
        require(
            row["data"].get("state") in ("entered", "reviewed"),
            kind + " values are not entered/reviewed",
        )
        return row

    tail = get(tail["id"], "tail")
    t = tail["data"]
    config = get(t["configuration_id"], "configuration")
    empty = get(t.get("current_empty_record_id"), "empty_record")
    c, e = config["data"], empty["data"]
    require(
        t["configuration_revision"] == config["revision"] == e["configuration_revision"]
        and e["configuration_id"] == config["id"]
        and e["tail_id"] == tail["id"],
        "stale tail/configuration/empty binding",
    )
    require(
        c.get("datum_id") and c["datum_id"] == e.get("datum_id"),
        "compatible datum is required",
    )
    require(
        c.get("empty_weight_convention")
        == e.get("empty_weight_convention")
        == "basic-empty-includes-unusable",
        "supported matching empty convention is required; no automatic oil/unusable-fuel correction",
    )
    require(
        c.get("fuel_quantity_basis") == "usable",
        "explicit usable fuel quantity basis required",
    )
    weight = num(e.get("empty_weight_lb"), "actual empty weight", 1e-9, 1e6)
    position = e.get("empty_position") or {}
    require(
        position.get("kind") in ("arm", "moment"),
        "actual empty arm or moment is required",
    )
    moment = (
        num(position.get("moment_lb_in"), "empty moment")
        if position["kind"] == "moment"
        else weight * num(position.get("arm_in"), "empty arm", -1e5, 1e5)
    )
    seats = c.get("seats", [])
    require(
        seats and c.get("seat_count") == len(seats),
        "complete seat topology is required",
    )
    require(len({s["seat_id"] for s in seats}) == len(seats), "duplicate seat ID")
    required = c.get("required_crew_seat_ids", [])
    require(
        len(set(required)) == len(required)
        and set(required) <= {s["seat_id"] for s in seats},
        "invalid required crew seats",
    )
    stations, groups, mapping = [], [], {}
    for s in c.get("stations", []):
        require(s["station_id"] not in mapping, "duplicate station ID")
        located = [seat for seat in seats if seat["station_id"] == s["station_id"]]
        require(
            (s["kind"] == "occupant") == bool(located),
            "occupant stations require explicit seats",
        )
        expanded = []
        for seat in located or [None]:
            key = seat["seat_id"] if seat else s["station_id"]
            expanded.append(key)
            stations.append(
                dict(
                    s,
                    station_id=key,
                    name=s["name"] if len(located) <= 1 else s["name"] + " / " + key,
                    crew=bool(seat and seat["role"] in ("pilot", "crew")),
                    required=bool(seat and seat["seat_id"] in required),
                )
            )
        mapping[s["station_id"]] = expanded
        if len(expanded) > 1 and s.get("maximum_weight_lb") is not None:
            groups.append(
                {
                    "name": s["name"],
                    "station_ids": expanded,
                    "maximum_weight_lb": s["maximum_weight_lb"],
                }
            )
    require(
        all(seat["station_id"] in mapping for seat in seats), "unknown seat station"
    )
    for g in c.get("station_group_limits", []):
        require(
            all(key in mapping for key in g["station_ids"]), "unknown group station"
        )
        groups.append(
            dict(g, station_ids=[i for key in g["station_ids"] for i in mapping[key]])
        )
    rules = []
    for r in c.get("fuel_loading_rules", []):
        require(
            r["kind"] in ("equal-quantity", "maximum-imbalance"),
            "unsupported fuel rule",
        )
        rules.append(
            dict(
                r,
                maximum_imbalance_gal=0
                if r["kind"] == "equal-quantity"
                else r["maximum_imbalance_gal"],
            )
        )
    source = [tail, config, empty]
    profile = {
        "schema": "aviate/wb@1",
        "registration": registration,
        "name": t.get("name") or c["name"],
        "basis": "Empty "
        + (e.get("measured_on") or "undated")
        + "; "
        + c["datum_id"]
        + "; includes unusable",
        "empty_weight_lb": weight,
        "empty_moment_lb_in": moment,
        "weight_limits": c.get("weight_limits", {}),
        "minimum_crew": c.get("minimum_crew"),
        "stations": stations,
        "fuel_tanks": c.get("fuel_tanks", []),
        "envelope": c.get("envelope", []),
        "station_group_limits": groups,
        "fuel_loading_rules": rules,
    }
    return profile, source


def database_records(path):
    """An SQLite read transaction captures coherent existing rows; creates no Store."""
    uri = path.resolve().as_uri() + "?mode=ro"
    with sqlite3.connect(uri, uri=True) as db:
        db.execute("PRAGMA query_only=ON")
        db.execute("BEGIN")
        rows = db.execute(
            "SELECT id,kind,revision,payload FROM wb_catalog_records WHERE kind IN ('tail','configuration','empty_record') LIMIT 4097"
        ).fetchall()
        require(len(rows) <= 4096, "catalog exceeds bounded export size")
        return [
            {"id": r[0], "kind": r[1], "revision": r[2], "data": json.loads(r[3])}
            for r in rows
        ]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument(
        "--catalog", type=Path, help="JSON array or {items: records} snapshot"
    )
    src.add_argument(
        "--database",
        type=Path,
        help="existing Aircraft Library SQLite database, opened read-only",
    )
    src.add_argument(
        "--profile", type=Path, help="explicit aviate/wb@1 portable profile"
    )
    src.add_argument(
        "--xlsx", type=Path, help="supplied N198JJ or N74628 W&B workbook (read-only)"
    )
    ap.add_argument(
        "--tail",
        action="append",
        help="exact saved registration; repeat for both aircraft",
    )
    ap.add_argument("--out-dir", required=True, type=Path)
    args = ap.parse_args()
    try:
        pending = []
        if args.xlsx:
            from wb_xlsx import from_xlsx

            require(
                args.tail and len(args.tail) == 1, "select this workbook's exact --tail"
            )
            pending.append(from_xlsx(args.xlsx, args.tail[0]))
        elif args.profile:
            require(args.profile.stat().st_size <= 1024 * 1024, "profile exceeds 1 MiB")
            p = json.loads(args.profile.read_text())
            pending.append((p, p))
        else:
            require(
                args.tail
                and len(args.tail) <= 4
                and len(set(args.tail)) == len(args.tail),
                "select 1..4 distinct tails with --tail",
            )
            if args.database:
                rows = database_records(args.database)
            else:
                require(
                    args.catalog.stat().st_size <= 2 * 1024 * 1024,
                    "catalog snapshot exceeds 2 MiB",
                )
                rows = json.loads(args.catalog.read_text())
                if isinstance(rows, dict):
                    require(
                        rows.get("next_offset") is None,
                        "export all pages before importing",
                    )
                    rows = rows["items"]
            require(
                isinstance(rows, list) and len(rows) <= 4096, "invalid catalog snapshot"
            )
            pending = [catalog_profile(rows, tail) for tail in args.tail]
        # Validate every requested profile before writing any output.
        outputs = [(p, source, *encode(p, source)) for p, source in pending]
        args.out_dir.mkdir(parents=True, exist_ok=True, mode=0o700)
        for p, source, data, fingerprint in outputs:
            target = args.out_dir / (p["registration"] + ".WBP")
            target.write_bytes(data)
            target.chmod(0o600)
            manifest = target.with_suffix(".snapshot.json")
            manifest.write_text(
                json.dumps(
                    {"fingerprint": fingerprint, "profile": p, "source": source},
                    indent=2,
                    allow_nan=False,
                )
                + "\n"
            )
            manifest.chmod(0o600)
            print(f"wrote {target} ({len(data)} bytes); snapshot {fingerprint[:12]}")
    except (ValueError, TypeError, KeyError, OSError, sqlite3.Error) as error:
        ap.exit(2, "W&B import refused: " + str(error) + "\n")


if __name__ == "__main__":
    main()
