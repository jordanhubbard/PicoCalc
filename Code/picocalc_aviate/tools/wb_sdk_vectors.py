#!/usr/bin/env python3
"""Capture synthetic numerical results from an explicit Aviation SDK checkout."""

import argparse
import copy
import importlib.util
import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SDK = "components/legacy-project-wrapper/implementation/packages/shared-sdk/python/aviation/weight_balance_path.py"


def kernel_input(p, values):
    ns = len(p["stations"])
    fuel = [values[ns + i * 3 : ns + i * 3 + 3] for i in range(len(p["fuel_tanks"]))]
    tanks = []
    for t in p["fuel_tanks"]:
        row = {
            "id": t["tank_id"],
            "capacity": t["usable_capacity_gal"],
            "density": t["density_lb_per_gal"],
        }
        if t.get("moment_curve"):
            row["curve"] = [
                {"gallons": c["usable_gallons"], "moment": c["moment_lb_in"]}
                for c in t["moment_curve"]
            ]
        else:
            row["arm"] = t["arm_in"]
        tanks.append(row)
    limits = {}
    for field, phase in zip(
        ("ramp_lb", "takeoff_lb", "landing_lb", "zero_fuel_lb"),
        ("ramp", "takeoff", "landing", "zeroFuel"),
    ):
        limit = p["weight_limits"].get(field)
        limits[phase] = (
            {"maximum": limit}
            if limit is not None
            else {"notApplicable": p["weight_limits"]["not_applicable"][field]}
        )
    return {
        "empty": {"weight": p["empty_weight_lb"], "moment": p["empty_moment_lb_in"]},
        "stations": [
            {
                "id": s["station_id"],
                "weight": values[i],
                "arm": s["arm_in"],
                "limit": {"maximum": s["maximum_weight_lb"]},
            }
            for i, s in enumerate(p["stations"])
        ],
        "tanks": tanks,
        "states": [
            {
                "progress": j * 0.5,
                "fuel": {
                    t["tank_id"]: fuel[i][0]
                    - (fuel[i][1] if j > 0 else 0)
                    - (fuel[i][2] if j > 1 else 0)
                    for i, t in enumerate(p["fuel_tanks"])
                },
            }
            for j in range(3)
        ],
        "envelope": [
            {"weight": e["weight_lb"], "forward": e["forward_in"], "aft": e["aft_in"]}
            for e in p["envelope"]
        ],
        "stationGroups": [
            {
                "id": "group" + str(i),
                "stationIds": g["station_ids"],
                "maximum": g["maximum_weight_lb"],
            }
            for i, g in enumerate(p.get("station_group_limits", []))
        ],
        "fuelRules": [
            {
                "id": "rule" + str(i),
                "tankIds": g["tank_ids"],
                "maximumImbalance": g["maximum_imbalance_gal"],
            }
            for i, g in enumerate(p.get("fuel_loading_rules", []))
        ],
        "phaseLimits": limits,
        "takeoffProgress": 0.5,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--aviation-root", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=ROOT / "test/wb_sdk_vectors.json")
    args = ap.parse_args()
    spec = importlib.util.spec_from_file_location(
        "aviation_loading_kernel", args.aviation_root / SDK
    )
    sdk = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(sdk)
    base = json.loads((ROOT / "aircraft/wb_demo.json").read_text())
    cases = []

    def capture(name, p, values):
        output = sdk.evaluate_loading(kernel_input(p, values))
        cases.append(
            {
                "name": name,
                "profile": p,
                "inputs": values,
                "path_ok": output["envelope"]["withinEnvelope"],
                "within_limits": output["withinLimits"],
                "phase": [
                    {k: r[k] for k in ("weight", "moment", "cg")}
                    for r in output["phaseConditions"]
                ],
            }
        )

    normal = [180, 150, 0, 20, 20, 0.5, 5, 20, 0.5, 5]
    capture("normal-two-tank-mission", base, normal)
    capture("static-carried-load", base, [180, 150, 0, 20, 20, 0, 0, 20, 0, 0])
    capture(
        "gross-and-station-overload", base, [300, 300, 300, 121, 20, 0.5, 5, 20, 0.5, 5]
    )
    capture("tank-imbalance", base, [180, 150, 0, 20, 20, 0.5, 5, 10, 0.5, 5])
    negative = copy.deepcopy(base)
    negative["empty_moment_lb_in"] *= -1
    for s in negative["stations"]:
        s["arm_in"] *= -1
    for t in negative["fuel_tanks"]:
        t["arm_in"] *= -1
    for e in negative["envelope"]:
        e["forward_in"], e["aft_in"] = -e["aft_in"], -e["forward_in"]
    capture("signed-datum-and-moment", negative, normal)
    interior = copy.deepcopy(base)
    interior.update(
        empty_weight_lb=90,
        empty_moment_lb_in=80,
        stations=[
            {
                "station_id": "pilot",
                "name": "Pilot",
                "kind": "occupant",
                "arm_in": 1,
                "maximum_weight_lb": 1000,
                "crew": True,
                "required": True,
            }
        ],
        fuel_tanks=[
            {
                "tank_id": "main",
                "name": "Main",
                "usable_capacity_gal": 100,
                "density_lb_per_gal": 1,
                "arm_in": 3,
            }
        ],
        fuel_loading_rules=[],
        envelope=[
            {"weight_lb": 100, "forward_in": 0, "aft_in": 1},
            {"weight_lb": 200, "forward_in": 0, "aft_in": 2},
        ],
    )
    capture("endpoints-fit-interior-cg-fails", interior, [10, 100, 0, 100])
    curve = copy.deepcopy(interior)
    curve["fuel_tanks"][0].pop("arm_in")
    curve["fuel_tanks"][0]["moment_curve"] = [
        {"usable_gallons": 0, "moment_lb_in": 0},
        {"usable_gallons": 50, "moment_lb_in": 200},
        {"usable_gallons": 100, "moment_lb_in": 300},
    ]
    capture("variable-arm-fuel-curve", curve, [10, 100, 0, 100])
    revision = subprocess.check_output(
        ["git", "-C", str(args.aviation_root), "rev-parse", "HEAD"], text=True
    ).strip()
    args.out.write_text(
        json.dumps(
            {
                "source_repository": "https://github.com/jordanhubbard/Aviation",
                "source_revision": revision,
                "source_path": SDK,
                "cases": cases,
            },
            indent=2,
        )
        + "\n"
    )
    print(f"Captured {len(cases)} synthetic Aviation SDK vectors at {revision[:12]}")


if __name__ == "__main__":
    main()
