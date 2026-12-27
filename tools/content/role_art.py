"""Validate independent role artwork IDs and select external runtime files."""

import csv
from io import StringIO
import re


CATALOG = "assets/art-catalog.csv"
KINDS = {"portrait": ("H", "頭像ID", "Portraits"), "fighter": ("F", "戰鬥圖ID", "Fighters")}


def parse_catalog(data):
    rows, sources, keys = {}, set(), set()
    for row in csv.DictReader(StringIO(data.decode("utf-8-sig"))):
        if not re.fullmatch(r"[0-9]{3}", row["id"]) or int(row["id"]) in rows:
            raise ValueError(f"Invalid or repeated ID {row['id']} in {CATALOG}.")
        for kind in KINDS:
            source = row[f"{kind}_source"]
            if bool(source) != bool(row[kind]) or source in sources:
                raise ValueError(f"Missing label or repeated source {source} for {kind} {row['id']}.")
            if source:
                sources.add(source)
        for key in row["dragon"].split():
            if not row["portrait"] or key in keys:
                raise ValueError(f"Ambiguous Dragon portrait binding {key}.")
            keys.add(key)
        rows[int(row["id"])] = row
    return rows


def legacy_files(catalog, roles):
    """Only ship registered legacy assets that still have a role owner."""
    rows = parse_catalog(catalog.read_bytes())
    files = {}
    for kind, (prefix, field, folder) in KINDS.items():
        if kind == "portrait":
            pattern, template = r"legacy/head/([0-9]+)", "resource/head/{}.webp"
        else:
            pattern, template = r"legacy/fight/([0-9]+)", "resource/fight/fight{:03}.zip"
        for i in sorted({role[field] for role in roles}):
            source = rows.get(i, {}).get(f"{kind}_source", "")
            target = template.format(i)
            if match := re.fullmatch(pattern, source):
                files[template.format(int(match[1]))] = target
            elif not re.fullmatch(folder + r"/[0-9]{3}", source) or not (catalog.parent / target).is_file():
                raise ValueError(f"No runtime {kind} for {prefix}{i:03} in {CATALOG} and assets/{target}.")
    return files
