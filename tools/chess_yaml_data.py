"""Shared loader for canonical static game data in config/chess_*.yaml."""
from __future__ import annotations

from pathlib import Path
from typing import Any

import yaml


def repo_root() -> Path:
    return Path(__file__).resolve().parent.parent


def load_yaml_file(path: Path) -> Any:
    return yaml.safe_load(path.read_text(encoding="utf-8"))


def load_roles(config_dir: Path | None = None) -> dict[int, dict[str, Any]]:
    cfg = config_dir or (repo_root() / "config")
    doc = load_yaml_file(cfg / "chess_roles.yaml")
    return {int(entry["角色ID"]): entry for entry in doc["角色列表"]}


def load_magics(config_dir: Path | None = None) -> dict[int, dict[str, Any]]:
    cfg = config_dir or (repo_root() / "config")
    doc = load_yaml_file(cfg / "chess_magics.yaml")
    return {int(entry["武功ID"]): entry for entry in doc["武功列表"]}


def load_items(config_dir: Path | None = None) -> dict[int, dict[str, Any]]:
    cfg = config_dir or (repo_root() / "config")
    doc = load_yaml_file(cfg / "chess_items.yaml")
    return {int(entry["物品ID"]): entry for entry in doc["物品列表"]}


def load_submaps(config_dir: Path | None = None) -> list[dict[str, Any]]:
    cfg = config_dir or (repo_root() / "config")
    doc = load_yaml_file(cfg / "chess_submaps.yaml")
    return list(doc["場景列表"])
