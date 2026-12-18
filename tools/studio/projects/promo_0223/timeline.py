import itertools
from dataclasses import dataclass
from pathlib import Path

FPS = 60
B = 36
N = 200 * B
TITLE = "金群自走棋"
TAG = "《金庸群侠传》MOD"
CREDIT = "基于开源项目 kys-cpp 制作"
NAME = "金群自走棋-0.2.23"
TRACKS = Path(__file__).with_name("tracks")


# All positions are in 1280x720 game coordinates. Visual beats also cue the score.
@dataclass
class Shot:
    start: float
    name: str
    src: int
    lens: tuple = ()
    end: float = 0

    def __post_init__(self):
        self.start = round(self.start * B)
        if not self.lens:
            self.lens = ((1, 640, 360), (1, 640, 360))

    @property
    def count(self):
        return self.end - self.start

    def time(self, n):
        return self.src + n - self.start

    @property
    def ui(self):
        return self.name.startswith("u_")

    @property
    def battle(self):
        return self.name.startswith(("v_", "c_"))


def S(beat, name, start, *keys):
    return Shot(beat, name, start, keys)


def c(z, x=640, y=360):
    return (z, x, y)


shots = [
    S(0, "c_petal", 143, c(1.015, 643, 357), c(1.206, 640, 332)),
    S(4, "a_bamboo", 14, c(1.10, 636, 360), c(1.21, 608, 351), c(1.39, 510, 328)),
    S(16, "u_buy", 8, c(1), c(1.016, 636, 363)),
    S(24, "c_brook", 21, c(1.004, 640, 360), c(1.1, 612, 341)),
    S(29, "v_bridge2", 201, c(1.016), c(1.047, 643, 352)),
    S(32, "u_third", 17, c(1.003), c(1.015, 636, 363)),
    S(36, "u_merge", 16, c(1.015, 636, 363), c(1.02, 634, 364)),
    S(40, "u_jiang", 12, c(1), c(1.016, 635, 358)),
    S(46, "c_bud", 38, c(1.225, 591, 331), c(1.065, 638, 346)),
    S(50.5, "u_pairs", 26, c(1), c(1.015, 635, 358)),
    S(57, "u_wujuean", 71, c(1.015, 635, 358), c(1.021, 632, 357)),
    S(61, "u_select", 6, c(1.003), c(1.016, 642, 361)),
    S(66, "u_gift2", 10, c(1.004), c(1.014, 642, 361)),
    S(74, "u_book", 14, c(1.003), c(1.013, 643, 361)),
    S(81.5, "u_look", 27),
    *[S(88 + 2 * i, "a_" + str(num), 22) for i, num in enumerate((2, 35, 84, 138, 193, 278, 379, 432))],
    S(104, "portraits", 0),
    S(111, "c_dusk", 51, c(1.035, 646, 351), c(1.327, 630, 329)),
    S(115, "c_moss", 158, c(1.342, 658, 305), c(1.14, 639, 337)),
    S(119, "c_ice", 31, c(1.006), c(1.117, 664, 336)),
    S(122, "v_wind", 45, c(1.003), c(1.057, 632, 348)),
    S(124.5, "c_pine", 155, c(1.281, 678, 312), c(1.098, 652, 348)),
    S(128, "c_final", 7, c(1.006), c(1.119, 623, 322)),
    S(134, "c_dragon", 162, c(1.043, 632, 351), c(1.223, 635, 336)),
    S(140, "u_lead", 193),
    S(145, "u_array", 149, c(1.003), c(1.017, 642, 355)),
    S(151, "c_autumn", 6, c(1.023, 637, 354), c(1.195, 625, 326)),
    S(155.5, "v_late", 168, c(1.015), c(1.063, 644, 354)),
    S(158, "c_hall", 104, c(1.25, 633, 315), c(1.489, 655, 292)),
    S(161, "u_lastsum", 22, c(1.015, 645, 358), c(1.0)),
    S(165, "u_vst", 3, c(1.021, 634, 361), c(1.001)),
    S(172, "c_arena", 24, c(1.01), c(1.176, 644, 342)),
    S(180.5, "c_duel", 37, c(1.119, 650, 345), c(1.232, 637, 344)),
    S(187, "c_sweep", 870, c(1.46, 807, 307), c(1.723, 855, 307)),
    S(190, "title", 0),
]
for shot, q in itertools.pairwise(shots):
    shot.end = q.start
shots[-1].end = N


def locate(n):
    return next(s for s in shots if s.start <= n < s.end)


# Spoken-length reading times with intentional gaps in action.
lines = [
    (4.18, 9.62, "擂鼓山上，苏星河还在等人下棋。"),
    (16.29, 23.85, "一人一金，先请柯镇恶和韩宝驹上阵。"),
    (24.19, 29.53, "开战后，侠客会自己出招。"),
    (32.08, 35.87, "南希仁也来了。"),
    (36.02, 39.94, "三张南希仁，合成二星。"),
    (40.26, 46.23, "江南七怪升星，羁绊也跟着涨。"),
    (50.64, 56.92, "六逍遥，配上六位内劲高手。"),
    (57.12, 60.95, "也可以试试五绝。"),
    (61.28, 65.91, "这只金针囊，给谁好？"),
    (68.35, 73.94, "交给虚竹，也能凑「妙手仁心」。"),
    (74.45, 81.15, "选一本内功，全队都能受益。"),
    (81.92, 87.87, "困难模式，一路要过三十二关。"),
    (90.13, 99.56, "沿途换了八处景致，棋桌还是那一张。"),
    (104.71, 110.78, "熟悉的面孔，重新画了一遍。"),
    (111.34, 117.94, "也给不少招式添了新的动作和光影。"),
    (141.46, 144.98, "九位张三丰？"),
    (145.32, 150.8, "先换个站位试试。"),
    (165.28, 171.86, "和朋友交换存档，离线也能切磋。"),
]
labels = [
    (128.04, 133.94, "困难 · 第三十二关", "主线决战"),
    (134.04, 139.93, "远征挑战", "倚天屠龙"),
    (151.03, 160.78, "远征挑战", "九阳宗师"),
    (172.03, 180.42, "离线切磋  一", "合纵奇门江南七怪   对   神兵六逍遥六内劲"),
    (180.54, 189.6, "离线切磋  二", "神兵九阳少林宗师   对   神兵五绝双指环"),
]
invitation = "有空，来下一盘。"


def subtitle(path):
    from tools.studio.subtitles import write_subtitles

    subs = (
        lines
        + [(a, b, k + "  ·  " + v) for a, b, k, v in labels]
        + [
            (9.88, 15.93, TITLE + "\n" + TAG),
            (190.45, 199.55, TITLE + "  0.2.23\n" + TAG + " · " + CREDIT + "\n" + invitation),
        ]
    )
    write_subtitles(path, [(round(a * B), round(b * B), text) for a, b, text in subs], FPS)
