"""Validate independent role artwork IDs and select external runtime files."""

import csv
from io import StringIO
import re


CATALOG = "assets/art-catalog.csv"
KINDS = {"portrait": ("H", "頭像ID", "Portraits"), "fighter": ("F", "戰鬥圖ID", "Fighters")}
LOCAL_ART_START = 700
LOCAL_ROLE_START = 900
DRAGON_ROLE_COUNT = 589


def parse_catalog(data, *, historical=False):
    rows, sources, keys = {}, set(), set()
    reader = csv.DictReader(StringIO(data.decode("utf-8-sig")))
    # Older Git snapshots are still addressable through art reference --game-ref.
    aligned = "dragon_fighter" in (reader.fieldnames or [])
    if not aligned and not historical:
        raise ValueError(f"Missing dragon_fighter column in {CATALOG}.")
    for row in reader:
        if not re.fullmatch(r"[0-9]{3}", row["id"]) or int(row["id"]) in rows:
            raise ValueError(f"Invalid or repeated ID {row['id']} in {CATALOG}.")
        number = int(row["id"])
        for kind in KINDS:
            source = row[f"{kind}_source"]
            if bool(source) != bool(row[kind]) or source in sources:
                raise ValueError(f"Missing label or repeated source {source} for {kind} {row['id']}.")
            if source:
                sources.add(source)
        dragon = row["dragon"].split()
        for key in dragon:
            if not row["portrait"] or key.casefold() in keys or not re.fullmatch(r"D[0-9]{3}(/[\w-]+)?", key):
                raise ValueError(f"Ambiguous Dragon portrait binding {key}.")
            keys.add(key.casefold())
        if aligned:
            shared = number < LOCAL_ART_START
            physical = [key for key in dragon if "/" not in key]
            if (row["portrait"] and shared and f"D{number:03}" not in physical) or (physical and not shared):
                raise ValueError(f"Keep the matching Dragon portrait number for H{number:03}.")
            if row["dragon_fighter"] not in (("bank", "stance") if row["fighter"] and shared else ("",)):
                raise ValueError(f"Check Dragon fighter registration for F{number:03}.")
        rows[number] = row
    return rows


def legacy_files(catalog, roles):
    """Only ship registered legacy assets that still have a role owner."""
    rows = parse_catalog(catalog.read_bytes())
    for role in roles:
        if DRAGON_ROLE_COUNT <= role["角色ID"] < LOCAL_ROLE_START:
            raise ValueError(f"Reserve R{role['角色ID']:03} for Dragon. New roles start at R{LOCAL_ROLE_START}.")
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
