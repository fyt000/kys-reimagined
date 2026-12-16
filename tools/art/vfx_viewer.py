from __future__ import annotations

import argparse
import json
import re
import tkinter as tk
from dataclasses import dataclass
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

from PIL import Image, ImageDraw, ImageFont, ImageTk

from .sprite_archive import ArchiveAccessor, load_image_variants, load_offsets

APP_TITLE = "KYS Battle VFX Viewer"
STATE_PATH = Path(__file__).resolve().parents[2] / "build/vfx-viewer.json"
PREVIEW_WIDTH = 220
PREVIEW_HEIGHT = 180
TILE_WIDTH = 248
TILE_HEIGHT = 240
ANIMATION_INTERVAL_MS = 60
GROUP_PATTERN = re.compile(r"^(\d+)$")
COMMON_GROUP_NAME = "common"
RESAMPLING = getattr(Image, "Resampling", Image)


@dataclass
class RenderFrame:
    index: int
    dx: int
    dy: int
    image: Image.Image


@dataclass
class VfxAnimation:
    package_id: int
    source_path: Path
    slot_count: int
    preview_frames: list[Image.Image]
    populated_slots: int
    error: str | None = None
    clip_name: str | None = None

    @property
    def label(self) -> str:
        base = self.source_path.stem
        if self.clip_name:
            base = f"{base} / {self.clip_name}"
        if self.error:
            return f"{base} | error"
        return f"{base} | {self.slot_count} slots | {self.populated_slots} populated"


def parse_args(argv=None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(prog="kys-tools view-vfx", description="Preview battle VFX packages and their named clips.")
    parser.add_argument("directory", nargs="?", help="Game root, resource root, or battle_vfx directory to load.")
    return parser.parse_args(argv)


def load_state() -> dict[str, str]:
    if not STATE_PATH.exists():
        return {}
    try:
        return json.loads(STATE_PATH.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return {}


def save_state(directory: Path) -> None:
    payload = {"directory": str(directory)}
    try:
        STATE_PATH.parent.mkdir(parents=True, exist_ok=True)
        STATE_PATH.write_text(json.dumps(payload, ensure_ascii=True, indent=2), encoding="utf-8")
    except OSError:
        pass


def resolve_vfx_root(selected: Path) -> Path:
    selected = selected.expanduser().resolve()
    direct_candidates = [
        selected,
        selected / "battle_vfx",
        selected / "resource" / "battle_vfx",
        selected / "game" / "resource" / "battle_vfx",
    ]
    for candidate in direct_candidates:
        if candidate.is_dir() and contains_vfx_groups(candidate):
            return candidate

    for child in selected.iterdir() if selected.is_dir() else []:
        nested = child / "resource" / "battle_vfx"
        if nested.is_dir() and contains_vfx_groups(nested):
            return nested

    raise FileNotFoundError(f"No battle_vfx directory found under {selected}")


def _match_group_id(name: str) -> int | None:
    if name.lower() == COMMON_GROUP_NAME:
        return -1
    match = GROUP_PATTERN.match(name)
    return int(match.group(1)) if match is not None else None


def contains_vfx_groups(directory: Path) -> bool:
    for child in directory.iterdir():
        if child.is_dir() and _match_group_id(child.name) is not None:
            return True
        if child.is_file() and child.suffix.lower() == ".zip" and _match_group_id(child.stem) is not None:
            return True
    return False


def discover_groups(vfx_root: Path) -> list[tuple[int, Path]]:
    groups: list[tuple[int, Path]] = []
    for child in vfx_root.iterdir():
        group_id = None
        if child.is_dir():
            group_id = _match_group_id(child.name)
        elif child.is_file() and child.suffix.lower() == ".zip":
            group_id = _match_group_id(child.stem)
        if group_id is None:
            continue
        groups.append((group_id, child))
    groups.sort(key=lambda item: item[0])
    return groups


def build_preview_frames(render_frames: list[RenderFrame]) -> list[Image.Image]:
    if not render_frames:
        return [make_placeholder_image("No image frames")]

    min_x = min(-frame.dx for frame in render_frames)
    min_y = min(-frame.dy for frame in render_frames)
    max_x = max(-frame.dx + frame.image.width for frame in render_frames)
    max_y = max(-frame.dy + frame.image.height for frame in render_frames)

    width = max(1, max_x - min_x)
    height = max(1, max_y - min_y)
    scale = min(PREVIEW_WIDTH / width, PREVIEW_HEIGHT / height, 1.0)

    previews: list[Image.Image] = []
    for frame in render_frames:
        canvas = Image.new("RGBA", (width, height), (0, 0, 0, 0))
        canvas.alpha_composite(frame.image, (-frame.dx - min_x, -frame.dy - min_y))
        if scale != 1.0:
            new_size = (
                max(1, round(width * scale)),
                max(1, round(height * scale)),
            )
            canvas = canvas.resize(new_size, RESAMPLING.NEAREST)
        previews.append(canvas)
    return previews


def make_placeholder_image(text: str) -> Image.Image:
    image = Image.new("RGBA", (PREVIEW_WIDTH, PREVIEW_HEIGHT), (28, 32, 38, 255))
    draw = ImageDraw.Draw(image)
    font = ImageFont.load_default()
    text_box = draw.multiline_textbbox((0, 0), text, font=font, spacing=4)
    text_width = text_box[2] - text_box[0]
    text_height = text_box[3] - text_box[1]
    x = (PREVIEW_WIDTH - text_width) // 2
    y = (PREVIEW_HEIGHT - text_height) // 2
    draw.rounded_rectangle((10, 10, PREVIEW_WIDTH - 10, PREVIEW_HEIGHT - 10), radius=14, outline=(87, 97, 110, 255), width=2)
    draw.multiline_text((x, y), text, font=font, fill=(220, 226, 232, 255), align="center", spacing=4)
    return image


def _load_slice_animation(
    accessor: ArchiveAccessor,
    offsets: list[tuple[int, int]],
    package_id: int,
    source_path: Path,
    start: int,
    count: int,
    clip_name: str | None = None,
) -> VfxAnimation:
    render_frames: list[RenderFrame] = []
    populated_slots = 0
    end = min(len(offsets), start + count)
    for index in range(max(0, start), end):
        dx, dy = offsets[index]
        variants = load_image_variants(accessor, index)
        if not variants:
            continue
        populated_slots += 1
        for image in variants:
            render_frames.append(RenderFrame(index=index, dx=dx, dy=dy, image=image))
    return VfxAnimation(
        package_id=package_id,
        source_path=source_path,
        slot_count=max(0, end - max(0, start)),
        preview_frames=build_preview_frames(render_frames),
        populated_slots=populated_slots,
        clip_name=clip_name,
    )


def load_animations(package_id: int, source_path: Path) -> list[VfxAnimation]:
    accessor = ArchiveAccessor(source_path)
    try:
        offsets = load_offsets(accessor)
        for index in map(int, (accessor.read_bytes("sprites@2x") or b"").split()):
            x, y = offsets[index]
            offsets[index] = (x * 2, y * 2)
        vfx_meta_bytes = accessor.read_bytes("vfx.json")
        if vfx_meta_bytes is not None:
            meta = json.loads(vfx_meta_bytes.decode("utf-8"))
            section = meta.get("clips") or meta.get("phases")
            if isinstance(section, dict) and section:
                animations: list[VfxAnimation] = []
                for clip_name, info in section.items():
                    if not isinstance(info, dict):
                        continue
                    start = int(info.get("start", 0))
                    count = int(info.get("count", 0))
                    if count <= 0:
                        continue
                    animations.append(
                        _load_slice_animation(accessor, offsets, package_id, source_path, start, count, clip_name)
                    )
                if animations:
                    return animations
        return [_load_slice_animation(accessor, offsets, package_id, source_path, 0, len(offsets))]
    finally:
        accessor.close()


def load_animation(package_id: int, source_path: Path) -> VfxAnimation:
    return load_animations(package_id, source_path)[0]


class VfxTile:
    def __init__(self, parent: ttk.Frame, animation: VfxAnimation) -> None:
        self.animation = animation
        self.frame = ttk.Frame(parent, padding=10, style="Tile.TFrame")
        self.preview = tk.Canvas(
            self.frame,
            width=PREVIEW_WIDTH,
            height=PREVIEW_HEIGHT,
            background="#11161c",
            highlightthickness=0,
            bd=0,
        )
        self.preview.grid(row=0, column=0, sticky="nsew")
        self.title = ttk.Label(self.frame, text=self.animation.label, style="TileTitle.TLabel", anchor="center", justify="center")
        self.title.grid(row=1, column=0, sticky="ew", pady=(8, 0))
        self.source = ttk.Label(
            self.frame,
            text=self.animation.source_path.name,
            style="TileMeta.TLabel",
            anchor="center",
            justify="center",
        )
        self.source.grid(row=2, column=0, sticky="ew", pady=(2, 0))

        self.photos = [ImageTk.PhotoImage(frame) for frame in animation.preview_frames]
        self.photo_index = 0
        initial = self.photos[0]
        self.image_id = self.preview.create_image(PREVIEW_WIDTH // 2, PREVIEW_HEIGHT // 2, image=initial)

    def grid(self, row: int, column: int) -> None:
        self.frame.grid(row=row, column=column, padx=10, pady=10, sticky="n")

    def advance(self) -> None:
        if len(self.photos) <= 1:
            return
        self.photo_index = (self.photo_index + 1) % len(self.photos)
        self.preview.itemconfigure(self.image_id, image=self.photos[self.photo_index])

    def destroy(self) -> None:
        self.frame.destroy()


class VfxViewerApp:
    def __init__(self, root: tk.Tk, initial_directory: Path | None) -> None:
        self.root = root
        self.root.title(APP_TITLE)
        self.root.geometry("1320x860")
        self.root.minsize(900, 640)

        self.selected_directory: Path | None = None
        self.vfx_root: Path | None = None
        self.tiles: list[VfxTile] = []
        self.column_count = 1

        self.path_var = tk.StringVar(value="No directory selected")
        self.status_var = tk.StringVar(value="Choose a directory to load battle VFX.")

        self._configure_style()
        self._build_layout()
        self._bind_scroll()

        if initial_directory is not None:
            self.load_directory(initial_directory, show_errors=True)

        self.root.after(ANIMATION_INTERVAL_MS, self._tick_animation)

    def _configure_style(self) -> None:
        self.root.configure(background="#0d1117")
        style = ttk.Style(self.root)
        style.theme_use("clam")
        style.configure("App.TFrame", background="#0d1117")
        style.configure("Toolbar.TFrame", background="#111827")
        style.configure("Tile.TFrame", background="#16202b", relief="flat")
        style.configure("Path.TLabel", background="#111827", foreground="#e5edf5", font=("Segoe UI", 10, "bold"))
        style.configure("Status.TLabel", background="#111827", foreground="#a7b4c3", font=("Segoe UI", 9))
        style.configure("TileTitle.TLabel", background="#16202b", foreground="#f3f6fb", font=("Segoe UI", 10, "bold"))
        style.configure("TileMeta.TLabel", background="#16202b", foreground="#9fb0c0", font=("Consolas", 9))
        style.configure("Action.TButton", font=("Segoe UI", 10, "bold"))

    def _build_layout(self) -> None:
        outer = ttk.Frame(self.root, style="App.TFrame", padding=12)
        outer.pack(fill="both", expand=True)

        toolbar = ttk.Frame(outer, style="Toolbar.TFrame", padding=(14, 12))
        toolbar.pack(fill="x")
        toolbar.columnconfigure(1, weight=1)

        choose_button = ttk.Button(toolbar, text="Choose Directory", style="Action.TButton", command=self.choose_directory)
        choose_button.grid(row=0, column=0, padx=(0, 10), sticky="w")

        path_label = ttk.Label(toolbar, textvariable=self.path_var, style="Path.TLabel")
        path_label.grid(row=0, column=1, sticky="ew")

        reload_button = ttk.Button(toolbar, text="Reload", command=self.reload_current)
        reload_button.grid(row=0, column=2, padx=(10, 0), sticky="e")

        status_label = ttk.Label(toolbar, textvariable=self.status_var, style="Status.TLabel")
        status_label.grid(row=1, column=0, columnspan=3, sticky="w", pady=(6, 0))

        body = ttk.Frame(outer, style="App.TFrame")
        body.pack(fill="both", expand=True, pady=(12, 0))
        body.columnconfigure(0, weight=1)
        body.rowconfigure(0, weight=1)

        self.canvas = tk.Canvas(body, background="#0d1117", highlightthickness=0, bd=0)
        self.canvas.grid(row=0, column=0, sticky="nsew")
        scrollbar = ttk.Scrollbar(body, orient="vertical", command=self.canvas.yview)
        scrollbar.grid(row=0, column=1, sticky="ns")
        self.canvas.configure(yscrollcommand=scrollbar.set)

        self.content = ttk.Frame(self.canvas, style="App.TFrame")
        self.window_id = self.canvas.create_window((0, 0), window=self.content, anchor="nw")
        self.content.bind("<Configure>", self._on_content_configure)
        self.canvas.bind("<Configure>", self._on_canvas_configure)

    def _bind_scroll(self) -> None:
        self.root.bind_all("<MouseWheel>", self._on_mouse_wheel, add=True)

    def _on_mouse_wheel(self, event: tk.Event) -> None:
        if event.delta == 0:
            return
        self.canvas.yview_scroll(int(-event.delta / 120), "units")

    def _on_content_configure(self, _event: tk.Event) -> None:
        self.canvas.configure(scrollregion=self.canvas.bbox("all"))

    def _on_canvas_configure(self, event: tk.Event) -> None:
        self.canvas.itemconfigure(self.window_id, width=event.width)
        new_columns = max(1, event.width // TILE_WIDTH)
        if new_columns != self.column_count:
            self.column_count = new_columns
            self._layout_tiles()

    def _layout_tiles(self) -> None:
        for index, tile in enumerate(self.tiles):
            row = index // self.column_count
            column = index % self.column_count
            tile.grid(row=row, column=column)

    def _clear_tiles(self) -> None:
        for tile in self.tiles:
            tile.destroy()
        self.tiles.clear()

    def choose_directory(self) -> None:
        initial = self.selected_directory or Path.cwd()
        selected = filedialog.askdirectory(title="Choose a game/resource/battle_vfx directory", initialdir=str(initial))
        if not selected:
            return
        self.load_directory(Path(selected), show_errors=True)

    def reload_current(self) -> None:
        if self.selected_directory is None:
            self.choose_directory()
            return
        self.load_directory(self.selected_directory, show_errors=True)

    def load_directory(self, selected_directory: Path, show_errors: bool) -> None:
        try:
            vfx_root = resolve_vfx_root(selected_directory)
            groups = discover_groups(vfx_root)
            if not groups:
                raise FileNotFoundError(f"No battle VFX found in {vfx_root}")
        except Exception as exc:
            self.status_var.set(f"Load failed: {exc}")
            if show_errors:
                messagebox.showerror(APP_TITLE, str(exc))
            return

        self.selected_directory = selected_directory.expanduser().resolve()
        self.vfx_root = vfx_root
        save_state(self.selected_directory)
        self.path_var.set(str(self.selected_directory))
        self.status_var.set(f"Loading {len(groups)} battle VFX packages from {vfx_root}...")
        self.root.update_idletasks()

        self._clear_tiles()
        failed = 0
        loaded_tiles = 0
        for package_id, group_path in groups:
            try:
                animations = load_animations(package_id, group_path)
            except Exception as exc:
                failed += 1
                animations = [
                    VfxAnimation(
                        package_id=package_id,
                        source_path=group_path,
                        slot_count=0,
                        populated_slots=0,
                        preview_frames=[make_placeholder_image(str(exc))],
                        error=str(exc),
                    )
                ]
            for animation in animations:
                self.tiles.append(VfxTile(self.content, animation))
                loaded_tiles += 1

        self._layout_tiles()
        self.canvas.yview_moveto(0.0)
        success_count = len(groups) - failed
        if failed:
            self.status_var.set(f"Loaded {success_count} groups ({loaded_tiles} clips) from {vfx_root}. {failed} failed to decode.")
        else:
            self.status_var.set(f"Loaded {success_count} groups ({loaded_tiles} clips) from {vfx_root}.")

    def _tick_animation(self) -> None:
        for tile in self.tiles:
            tile.advance()
        self.root.after(ANIMATION_INTERVAL_MS, self._tick_animation)


def determine_initial_directory(argument: str | None) -> Path | None:
    if argument:
        return Path(argument)

    state = load_state()
    directory = state.get("directory")
    if not directory:
        return Path(__file__).resolve().parents[2] / "assets/resource/battle_vfx"
    path = Path(directory)
    if not path.exists():
        return None
    return path


def main(argv=None) -> int:
    args = parse_args(argv)
    root = tk.Tk()
    app = VfxViewerApp(root, determine_initial_directory(args.directory))
    if app.selected_directory is None:
        app.choose_directory()
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
