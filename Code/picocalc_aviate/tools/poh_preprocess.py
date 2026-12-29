#!/usr/bin/env python3
"""Turn a POH or AFM extract into an Aviate Compact Pack.

The PicoCalc cannot run a language model or keep a PDF. This tool is the
ground side of that limit: an LLM (or a JSON file you already trust) emits
small tables, and this script packs them into the ACP1 format the device reads.

Nothing in the pack is approved data. The device keeps a verify-against-AFM
banner on every screen. --pilot-checked only records that a person compared
the extract with the document.
"""

from __future__ import annotations

import argparse
import base64
import json
import os
import struct
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEMO_JSON = ROOT / "aircraft" / "avex_demo.json"

NOT_FOR_FLIGHT = 0x0001
PILOT_CHECKED = 0x0002

LIMITS = [
    ("vne_kt", 1, 1, 20, 400),
    ("vno_kt", 2, 1, 20, 400),
    ("va_kt", 3, 1, 20, 400),
    ("vs_kt", 4, 1, 20, 200),
    ("vso_kt", 5, 1, 20, 200),
    ("vx_kt", 6, 1, 20, 200),
    ("vy_kt", 7, 1, 20, 200),
    ("vfe_kt", 8, 1, 20, 300),
    ("max_ramp_lb", 9, 1, 100, 32767),
    ("max_takeoff_lb", 10, 1, 100, 32767),
    ("max_landing_lb", 11, 1, 100, 32767),
    ("empty_lb", 12, 1, 100, 32767),
    ("usable_fuel_gal", 13, 10, 0.1, 3000),
    ("empty_arm_in", 14, 10, 5, 500),
    ("fuel_arm_in", 15, 10, 5, 500),
    ("service_ceiling_ft", 16, 1, 0, 32767),
    ("cg_forward_in", 17, 10, 5, 500),
    ("cg_aft_in", 18, 10, 5, 500),
    ("fuel_lb_per_gal", 19, 100, 5.0, 8.0),
    ("max_aerobatic_lb", 20, 1, 100, 32767),
    ("pilot_arm_in", 21, 10, 0, 500),
    ("passenger_arm_in", 22, 10, 0, 500),
    ("baggage_arm_in", 23, 10, 0, 500),
    ("max_baggage_lb", 24, 1, 0, 32767),
]
LIMIT_BY_NAME = {name: (ident, div, lo, hi) for name, ident, div, lo, hi in LIMITS}

TABLES = {
    "takeoff_ground_roll_ft": (1, 1),
    "takeoff_distance_50ft": (2, 1),
    "landing_ground_roll_ft": (3, 1),
    "landing_distance_50ft": (4, 1),
    "climb_fpm": (5, 2),
    "cruise_ktas": (6, 3),
    "cruise_gph": (7, 4),
    "cg_forward_in": (8, 6),
}
VALUE_DIVISOR = {1: 1, 2: 1, 3: 1, 4: 10, 5: 10, 6: 10}
VALUE_RANGE = {
    1: (0, 32767),
    2: (0, 20000),
    3: (0, 700),
    4: (0, 500),
    5: (0, 3000),
    6: (0, 300),
}
AXES = {
    "pressure_alt_ft": 1,
    "oat_c": 2,
    "weight_lb": 3,
    "power_pct": 4,
    "none": 0,
}
AXIS_RANGE = {
    1: (-2000, 32000),
    2: (-60, 60),
    3: (100, 32767),
    4: (10, 100),
    0: (0, 0),
}

SYSTEM = """You extract aircraft performance and operating limitations from a POH or AFM
for a handheld flight computer with a few kilobytes of table storage.

Return one JSON object and no other text. Do not invent, interpolate, or
complete missing numbers. If a cell or limit is not readable, use null.
A null cell is a failure, not a guess.

Tables may have at most 8 rows and 6 columns. Prefer pressure altitude in
feet against outside air temperature in C. Speeds are knots, weights are
pounds, fuel is gallons, arms and CG are inches, fuel flow is gallons per
hour, climb is feet per minute, and distances are feet.

Schema:
{
  "ident": "N12345",
  "type_reference": false,
  "speeds_cas": false,
  "cruise_isa": false,
  "name": "short type name, 16 characters max",
  "note": "document title, revision, and page numbers",
  "limits": {
    "vne_kt": 0, "vno_kt": 0, "va_kt": 0, "vs_kt": 0, "vso_kt": 0,
    "vx_kt": 0, "vy_kt": 0, "vfe_kt": 0,
    "max_ramp_lb": 0, "max_takeoff_lb": 0, "max_landing_lb": 0,
    "empty_lb": 0, "usable_fuel_gal": 0, "empty_arm_in": 0,
    "fuel_arm_in": 0, "service_ceiling_ft": 0,
    "cg_forward_in": 0, "cg_aft_in": 0, "fuel_lb_per_gal": 6.0
  },
  "tables": [
    {
      "id": "takeoff_ground_roll_ft",
      "rows": {"kind": "pressure_alt_ft", "values": [0, 2000]},
      "cols": {"kind": "oat_c", "values": [0, 20, 40]},
      "values": [[0, 0, 0], [0, 0, 0]]
    }
  ]
}

Table ids: takeoff_ground_roll_ft, takeoff_distance_50ft,
landing_ground_roll_ft, landing_distance_50ft, climb_fpm, cruise_ktas,
cruise_gph.
Axis kinds: pressure_alt_ft, oat_c, weight_lb, power_pct, none.
For a generic type-only extract use type_reference true and the type code as ident.
For a registration-specific extract leave type_reference false. Set speeds_cas
true only if every included speed limit is calibrated, rather than indicated.
Set cruise_isa true when cruise is standard-temperature-only. Preserve the
chart weight, equipment, RPM and source pages in the note. Do not mix fixed
weights across tables in a type reference; its max_takeoff_lb is the fixed
reference chart weight. Omit empty weight, arms and CG from generic packs.
Use kind none with values [0] for a one-axis table such as climb versus
altitude only. Axis numbers are whole numbers. Omit any limit you cannot
read. Do not include checklists, procedures, or narrative.
"""


class PackError(Exception):
    pass


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def quantize(value, divisor: int, label: str) -> int:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise PackError(f"{label} is not a number")
    scaled = float(value) * divisor
    raw = int(round(scaled))
    if abs(scaled - raw) > 1e-6:
        places = 0 if divisor == 1 else 1 if divisor == 10 else 2
        raise PackError(f"{label} has more than {places} decimal places")
    if raw < -32768 or raw > 32767:
        raise PackError(f"{label} does not fit in a 16-bit table cell")
    return raw


def check_range(value: float, lo: float, hi: float, label: str) -> None:
    if value < lo or value > hi:
        raise PackError(f"{label} is outside {lo}..{hi}")


def encode_axis(spec: dict, label: str, width: int) -> tuple[int, list[int]]:
    if not isinstance(spec, dict):
        raise PackError(f"{label} axis is missing")
    kind_name = spec.get("kind")
    if kind_name not in AXES:
        raise PackError(f"{label} axis kind is not recognized")
    kind = AXES[kind_name]
    values = spec.get("values")
    if not isinstance(values, list) or not values:
        raise PackError(f"{label} axis has no values")
    if len(values) > width:
        raise PackError(f"{label} axis has more than {width} entries")
    if kind == 0 and values != [0]:
        raise PackError("a none axis must be the single value 0")
    raw = []
    lo, hi = AXIS_RANGE[kind]
    for i, value in enumerate(values):
        cell = quantize(value, 1, f"{label} axis[{i}]")
        if kind != 0:
            check_range(cell, lo, hi, f"{label} axis[{i}]")
        if raw and cell <= raw[-1] and kind != 0:
            raise PackError(f"{label} axis is not strictly increasing")
        raw.append(cell)
    return kind, raw


def encode(doc: dict, pilot_checked: bool = False) -> bytes:
    if not isinstance(doc, dict):
        raise PackError("pack source is not an object")
    ident = str(doc.get("ident", "")).strip().upper()
    name = str(doc.get("name", "")).strip()
    note = str(doc.get("note") or doc.get("source") or "").strip()
    if not ident or len(ident) > 8 or any(c not in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" for c in ident):
        raise PackError("ident must be 1 to 8 letters or digits")
    if not name or len(name) > 16:
        raise PackError("name must be 1 to 16 characters")
    if len(note) > 80:
        raise PackError("note must be 80 characters or less")
    if not note.isascii():
        raise PackError("note must be ASCII")

    limits_in = doc.get("limits") or {}
    if not isinstance(limits_in, dict):
        raise PackError("limits must be an object")
    unknown = sorted(set(limits_in) - set(LIMIT_BY_NAME))
    if unknown:
        raise PackError("unknown limit: " + ", ".join(unknown))
    limit_blob = b""
    kept = 0
    for key, value in limits_in.items():
        if value is None:
            continue
        ident_n, divisor, lo, hi = LIMIT_BY_NAME[key]
        check_range(float(value), lo, hi, key)
        raw = quantize(value, divisor, key)
        limit_blob += struct.pack("<BBh", ident_n, divisor, raw)
        kept += 1
    if kept == 0:
        raise PackError("the extract has no limits")

    tables_in = doc.get("tables") or []
    if not isinstance(tables_in, list):
        raise PackError("tables must be a list")
    if len(tables_in) > 8:
        raise PackError("a pack can hold 8 tables")
    table_blob = b""
    seen = set()
    for table in tables_in:
        if not isinstance(table, dict):
            raise PackError("a table is not an object")
        tid = table.get("id")
        if tid not in TABLES:
            raise PackError(f"unknown table id: {tid}")
        if tid in seen:
            raise PackError(f"duplicate table: {tid}")
        seen.add(tid)
        table_id, value_kind = TABLES[tid]
        row_kind, rows = encode_axis(table.get("rows"), f"{tid} row", 8)
        col_kind, cols = encode_axis(table.get("cols"), f"{tid} column", 6)
        if col_kind == 0 and len(cols) != 1:
            raise PackError(f"{tid} needs exactly one none column")
        values = table.get("values")
        if not isinstance(values, list) or len(values) != len(rows):
            raise PackError(f"{tid} row count does not match its values")
        divisor = VALUE_DIVISOR[value_kind]
        lo, hi = VALUE_RANGE[value_kind]
        flat = []
        for r, row in enumerate(values):
            if not isinstance(row, list) or len(row) != len(cols):
                raise PackError(f"{tid} is not rectangular")
            for c, cell in enumerate(row):
                if cell is None:
                    raise PackError(f"{tid} cell [{r}][{c}] is unreadable")
                check_range(float(cell), lo, hi, f"{tid}[{r}][{c}]")
                flat.append(quantize(cell, divisor, f"{tid}[{r}][{c}]"))
        table_blob += struct.pack("<BBBBBB", table_id, row_kind, col_kind, value_kind, len(rows), len(cols))
        table_blob += struct.pack("<" + "h" * len(rows), *rows)
        table_blob += struct.pack("<" + "h" * len(cols), *cols)
        table_blob += struct.pack("<" + "h" * len(flat), *flat)

    note_b = note.encode("ascii")
    body = limit_blob + table_blob + struct.pack("<B", len(note_b)) + note_b
    if len(body) > 65535:
        raise PackError("pack body is too large")
    flags = NOT_FOR_FLIGHT
    if doc.get("type_reference"):
        flags |= 0x0004
    if doc.get("speeds_cas"):
        flags |= 0x0008
    if doc.get("cruise_isa"):
        flags |= 0x0010
    if doc.get("strict_performance"):
        flags |= 0x0020
    if doc.get("climb_isa"):
        flags |= 0x0040
    if doc.get("full_oil_base"):
        flags |= 0x0080
    if pilot_checked or doc.get("pilot_checked") is True:
        flags |= PILOT_CHECKED
    header = struct.pack(
        "<4sHH8s16sBBH",
        b"ACP1",
        1,
        flags,
        ident.encode("ascii"),
        name.encode("ascii"),
        kept,
        len(seen),
        len(body),
    )
    packed = header + body
    return packed + struct.pack("<H", crc16(packed))


def emit_c(path: Path, data: bytes) -> None:
    rows = []
    for i in range(0, len(data), 12):
        rows.append("    " + ", ".join(f"0x{b:02x}" for b in data[i : i + 12]) + ",")
    text = "\n".join(
        [
            "#include \"demo_pack.h\"",
            "",
            "const uint8_t aviate_demo_pack[] = {",
            *rows,
            "};",
            f"const uint32_t aviate_demo_pack_len = {len(data)};",
            "",
        ]
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def extract_json(text: str) -> dict:
    start = text.find("{")
    end = text.rfind("}")
    if start < 0 or end < start:
        raise PackError("the model did not return a JSON object")
    try:
        doc = json.loads(text[start : end + 1])
    except json.JSONDecodeError as exc:
        raise PackError(f"the model returned broken JSON: {exc}") from exc
    if not isinstance(doc, dict):
        raise PackError("the model did not return an object")
    return doc


def call_llm(prompt_text: str, images: list[tuple[str, str]]) -> str:
    key = os.environ.get("AVIATE_LLM_API_KEY") or os.environ.get("OPENAI_API_KEY")
    if not key:
        raise PackError("set AVIATE_LLM_API_KEY or OPENAI_API_KEY")
    base = os.environ.get("AVIATE_LLM_BASE_URL", "https://api.openai.com/v1").rstrip("/")
    model = os.environ.get("AVIATE_LLM_MODEL", "gpt-4o")
    if images:
        content: object = [{"type": "text", "text": prompt_text}]
        for mime, b64 in images:
            content.append({"type": "image_url", "image_url": {"url": f"data:{mime};base64,{b64}"}})
    else:
        content = prompt_text
    body = {
        "model": model,
        "temperature": 0,
        "messages": [
            {"role": "system", "content": SYSTEM},
            {"role": "user", "content": content},
        ],
    }
    req = urllib.request.Request(
        base + "/chat/completions",
        data=json.dumps(body).encode(),
        headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(req, timeout=180) as resp:
            payload = json.loads(resp.read().decode())
    except Exception as exc:  # noqa: BLE001 - show the server's refusal as-is
        raise PackError(f"LLM request failed: {exc}") from exc
    try:
        return payload["choices"][0]["message"]["content"]
    except (KeyError, IndexError, TypeError) as exc:
        raise PackError("LLM response had no message") from exc


def pdf_text(path: Path, pages: list[int] | None) -> str:
    try:
        from pypdf import PdfReader
    except ImportError as exc:
        raise PackError("install pypdf to read a PDF, or pass page images") from exc
    reader = PdfReader(str(path))
    chosen = pages or list(range(1, len(reader.pages) + 1))
    chunks = []
    for number in chosen:
        if number < 1 or number > len(reader.pages):
            raise PackError(f"page {number} is outside the PDF")
        text = reader.pages[number - 1].extract_text() or ""
        if len(text.strip()) < 40:
            raise PackError(
                f"page {number} has almost no text. Export it as a PNG and pass --images."
            )
        chunks.append(f"\n--- page {number} ---\n{text}")
    return "".join(chunks)


def load_image(path: Path) -> tuple[str, str]:
    mime = {
        ".png": "image/png",
        ".jpg": "image/jpeg",
        ".jpeg": "image/jpeg",
        ".webp": "image/webp",
        ".gif": "image/gif",
    }.get(path.suffix.lower())
    if not mime:
        raise PackError(f"{path.name} is not a png, jpeg, webp, or gif")
    return mime, base64.b64encode(path.read_bytes()).decode("ascii")


def write_outputs(data: bytes, out: Path | None, emit: Path | None) -> None:
    if out:
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(data)
        print(f"wrote {out} ({len(data)} bytes)")
    if emit:
        emit_c(emit, data)
        print(f"wrote {emit}")


def self_test() -> None:
    doc = json.loads(DEMO_JSON.read_text())
    data = encode(doc)
    if data[:4] != b"ACP1":
        raise PackError("demo magic is wrong")
    if crc16(data[:-2]) != int.from_bytes(data[-2:], "little"):
        raise PackError("demo checksum does not match")
    if len(data) != 36 + int.from_bytes(data[34:36], "little") + 2:
        raise PackError("demo length field does not match")

    bad = json.loads(json.dumps(doc))
    bad["tables"][0]["rows"]["values"] = [8000, 6000, 4000, 2000, 0]
    try:
        encode(bad)
    except PackError:
        pass
    else:
        raise PackError("a decreasing axis was accepted")

    missing = json.loads(json.dumps(doc))
    missing["tables"][0]["values"][0][0] = None
    try:
        encode(missing)
    except PackError:
        pass
    else:
        raise PackError("a null cell was accepted")

    huge = json.loads(json.dumps(doc))
    huge["limits"]["vne_kt"] = 9000
    try:
        encode(huge)
    except PackError:
        pass
    else:
        raise PackError("an impossible Vne was accepted")
    print("python self-test ok")


def parse_pages(text: str | None) -> list[int] | None:
    if not text:
        return None
    pages = []
    for part in text.split(","):
        part = part.strip()
        if "-" in part:
            lo, hi = part.split("-", 1)
            pages.extend(range(int(lo), int(hi) + 1))
        else:
            pages.append(int(part))
    return pages


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Build an Aviate compact performance pack")
    parser.add_argument("--from-json", type=Path)
    parser.add_argument("--demo", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--pdf", type=Path)
    parser.add_argument("--pages", help="1,2,5-7")
    parser.add_argument("--images", type=Path, nargs="*")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--emit-c", type=Path)
    parser.add_argument("--pilot-checked", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--print-prompt", action="store_true")
    args = parser.parse_args(argv)

    if args.self_test:
        self_test()
        return 0
    if args.print_prompt:
        print(SYSTEM)
        return 0

    sources = sum(bool(x) for x in (args.from_json, args.demo, args.pdf, args.images))
    if sources != 1:
        parser.error("choose one of --from-json, --demo, --pdf, or --images")

    if args.demo or args.from_json:
        path = DEMO_JSON if args.demo else args.from_json
        doc = json.loads(Path(path).read_text())
    else:
        images = [load_image(path) for path in (args.images or [])]
        text = ""
        if args.pdf:
            text = pdf_text(args.pdf, parse_pages(args.pages))
        prompt = "Extract the performance tables and operating limitations.\n" + text
        if args.check:
            raise PackError("--check does not call the model; pass --from-json")
        doc = extract_json(call_llm(prompt, images))

    data = encode(doc, pilot_checked=args.pilot_checked)
    if args.check and not args.out and not args.emit_c:
        print(f"ok {len(data)} bytes  {doc.get('ident', '')}")
        return 0
    if not args.out and not args.emit_c and not args.check:
        parser.error("pass --out or --emit-c")
    write_outputs(data, args.out, args.emit_c)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except PackError as exc:
        print(f"error: {exc}", file=sys.stderr)
        sys.exit(2)
    except BrokenPipeError:
        sys.exit(0)
