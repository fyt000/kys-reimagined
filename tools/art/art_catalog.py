"""Resolve game IDs to art locations and list their owners."""

from __future__ import annotations

import json
import re

from tools.content.role_art import CATALOG, KINDS, parse_catalog
from tools.content.skill_art import skill_groups

from .art_sources import icon_path
from .art_svn import ICON_FOLDERS, git

ART_KEY = re.compile(r"([rhfdimw])([0-9]{1,3})(/[\w-]+)?")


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


def bindings(library, kind, number, revision, catalog, *, also=()):
    """Return SVN path -> game ID in canonical pack order, omitting retired aliases."""
    if also:
        if kind not in ICON_FOLDERS:
            raise ValueError("--also applies to item and skill icons only.")
        ids = (number, *also)
        if len(ids) != len(set(ids)):
            raise ValueError(f"List each {kind} ID once.")
        return {f"{ICON_FOLDERS[kind]}/{i:03}": i for i in ids}
    if kind in ICON_FOLDERS or catalog is None:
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


def search(rows, roles, query, key):
    """D keys describe portraits. Pair them with fighters only through actual roles."""
    selected = set()
    if key:
        prefix, number, variant = key.groups()
        number = int(number)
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
    return result


def inventory_icons(config_dir):
    """Resolve inventory art with the same replacement and inheritance rules as ChessContentLoader."""
    from tools.content.chess_yaml_data import load_items, load_yaml_file

    items = {i: (item["名稱"], item["圖示ID"], item["練出武功ID"])
             for i, item in load_items(config_dir).items()}
    overrides = config_dir / "chess_equipment.yaml"
    if not overrides.is_file():
        return items
    for equipment in load_yaml_file(overrides)["裝備列表"]:
        i = equipment["裝備ID"]
        name, icon, teaches = items.get(i, ("", None, -1))
        # A named replacement becomes equipment even if the original item taught a skill.
        if "名稱" in equipment:
            name, teaches = equipment["名稱"], -1
        items[i] = (name, equipment.get("圖示ID", icon), teaches)
    return items


def icon_search(game, query, key):
    """I addresses an inventory entry, M a move, and W a shared skill illustration."""
    from tools.content.chess_yaml_data import load_magics

    prefix, number = (key[1], int(key[2])) if key else ("", None)
    matches = []
    if not key or prefix == "i":
        for i, (name, icon, teaches) in sorted(inventory_icons(game / "config").items()):
            # Some legacy manuals include a hard line break in their display name.
            name = "".join(name.splitlines()).strip()
            selected = i == number if key else query in name.casefold()
            if selected:
                matches.append(dict(id=f"I{i:03}", name=name, source=f"Items/{icon:03}", icon=icon,
                                    path=icon_path("item", icon), teaches=teaches))
        if key:
            if not matches and (game / icon_path("item", number)).is_file():
                matches.append(dict(id=f"I{number:03}", name="Library only", source=f"Items/{number:03}",
                                    path=icon_path("item", number), teaches=-1))
            return matches
    magics = load_magics(game / "config")
    for i, owners in sorted(skill_groups(magics).items()):
        name = magics[owners[0]]["名稱"]
        if key:
            if not (prefix == "w" and number == i or prefix == "m" and number in owners):
                continue
        elif query not in name.casefold():
            continue
        matches.append(dict(id=f"W{i:03}", name=name, source=f"Skills/{i:03}",
                            path=icon_path("skill", i), magics=owners))
    return matches


def find(game, query, as_json):
    from tools.content.chess_yaml_data import load_roles

    query = query.strip().casefold()
    key = ART_KEY.fullmatch(query)
    if key and key[3] and key[1] != "d":
        raise ValueError("Only D keys have variants.")
    matches = []
    if not key or key[1] in "rhfd":
        rows = read_catalog(game)
        if rows is None:
            raise ValueError(f"Missing {CATALOG}.")
        matches.extend(search(rows, load_roles(game / "config"), query, key))
    if query and (not key or key[1] in "imw"):
        matches.extend(icon_search(game, query, key))
    if not matches:
        raise ValueError(f"No artwork for {query!r}. Use a name or an R, H, F, D, I, M or W key.")
    if as_json:
        print(json.dumps(matches, ensure_ascii=False, indent=2))
        return
    for entry in matches:
        print(entry["id"], entry["name"], "|", entry["source"], *entry.get("dragon", ()))
        if "path" in entry:
            print(" ", entry["path"])
            if "magics" in entry:
                print("  Moves", *(f"M{i:03}" for i in entry["magics"]))
            elif entry["teaches"] >= 0:
                print(f"  Teaches M{entry['teaches']:03}")
            continue
        if not entry["owners"]:
            print("  Library only")
        for owner in entry["owners"]:
            print(f"  R{owner['role']:03} {owner['name']}  H{owner['portrait']:03} F{owner['fighter']:03}")
