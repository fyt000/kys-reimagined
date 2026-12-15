"""Shared loader for canonical static game data in config/chess_*.yaml."""
from __future__ import annotations

import os
from pathlib import Path
import tempfile
from typing import Any

import yaml


def repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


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


def write_atomic(output_path: Path, data: bytes) -> None:
    output_path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{output_path.stem}.", suffix=".tmp", dir=output_path.parent)
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
        os.replace(tmp_path, output_path)
    except BaseException:
        tmp_path.unlink(missing_ok=True)
        raise
