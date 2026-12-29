"""Resolve game IDs to immutable art locations and list their role owners."""

from __future__ import annotations

import json
import re

from tools.content.role_art import CATALOG, KINDS, parse_catalog

from .art_svn import git


def read_catalog(game, commit=None):
    """Revisions before the split used the SVN folder number as the game ID."""
    if commit is not None:
        if not git(game, "ls-tree", "--name-only", commit, "--", CATALOG):
            return None
        data = git(game, "show", f"{commit}:{CATALOG}", binary=True)
    elif (game / CATALOG).is_file():
        data = (game / CATALOG).read_bytes()
    else:
        return None
    return parse_catalog(data, historical=commit is not None)


def bindings(library, kind, number, revision, catalog):
    """Return SVN path -> game ID in canonical pack order, omitting retired aliases."""
    if kind == "item" or catalog is None:
        return {p: int(p.split("/")[1]) for p in library.group(kind, number, revision)}
    prefix, _, folder = KINDS[kind]
    field = f"{kind}_source"
    source = catalog.get(number, {}).get(field, "")
    if not re.fullmatch(folder + r"/[0-9]{3}", source):
        raise ValueError(f"{prefix}{number:03} has no editable {kind} in this revision "
                         f"({source or 'unassigned'}). See {CATALOG}.")
    originals = {row[field]: i for i, row in catalog.items() if row[field]}
    group = library.group(kind, int(source.split("/")[1]), revision)
    return {p: originals[p] for p in group if p in originals}


def game_scope(bindings):
    return [f"{source.split('/')[0]}/{number:03}" for source, number in bindings.items()]


def search(rows, roles, query):
    """D keys describe portraits. Pair them with fighters only through actual roles."""
    query = query.strip().casefold()
    key = re.fullmatch(r"([rhfd])([0-9]{1,3})(/[\w-]+)?", query)
    selected = set()
    if key:
        prefix, number, variant = key.groups()
        number = int(number)
        if variant and prefix != "d":
            raise ValueError("Only D keys have variants.")
        if prefix == "d":
            dragon = f"d{number:03}" + (variant or "")
            for i, row in rows.items():
                if any(k == dragon or (not variant and k.startswith(dragon + "/"))
                       for k in row["dragon"].casefold().split()):
                    selected.add(("portrait", i))
        elif prefix == "r":
            if number in roles:
                selected.update((kind, roles[number][field]) for kind, (_, field, _) in KINDS.items())
        elif prefix == "h" and not rows.get(number, {}).get("portrait"):
            # A deduplicated Dragon face retains its physical head key.
            selected.update(("portrait", i) for i, row in rows.items()
                            if f"D{number:03}" in row["dragon"].split())
        else:
            selected.add(("fighter" if prefix == "f" else "portrait", number))
    elif query:
        for kind, (_, field, _) in KINDS.items():
            selected.update((kind, i) for i, row in rows.items() if query in row[kind].casefold())
            selected.update((kind, role[field]) for role in roles.values() if query in role["名稱"].casefold())

    result = []
    for kind, i in sorted(selected, key=lambda match: (match[1], match[0] == "fighter")):
        row = rows.get(i)
        if not row or not row[kind]:
            continue
        prefix, field, _ = KINDS[kind]
        owners = [dict(role=r, name=role["名稱"], portrait=role["頭像ID"], fighter=role["戰鬥圖ID"])
                  for r, role in roles.items() if role[field] == i]
        dragon = row["dragon"].split() if kind == "portrait" else []
        if kind == "fighter" and row.get("dragon_fighter"):
            dragon.append(f"F{i:03}/{row['dragon_fighter']}")
        result.append(dict(id=f"{prefix}{i:03}", name=row[kind], source=row[f"{kind}_source"],
                           dragon=dragon, owners=owners))
    if not result:
        raise ValueError(f"No artwork for {query!r}. Use a name, R, H, F or D key.")
    return result


def find(game, query, as_json):
    from tools.content.chess_yaml_data import load_roles

    rows = read_catalog(game)
    if rows is None:
        raise ValueError(f"Missing {CATALOG}.")
    matches = search(rows, load_roles(game / "config"), query)
    if as_json:
        print(json.dumps(matches, ensure_ascii=False, indent=2))
        return
    for entry in matches:
        print(entry["id"], entry["name"], "|", entry["source"], *entry["dragon"])
        if not entry["owners"]:
            print("  Library only")
        for owner in entry["owners"]:
            print(f"  R{owner['role']:03} {owner['name']}  H{owner['portrait']:03} F{owner['fighter']:03}")
