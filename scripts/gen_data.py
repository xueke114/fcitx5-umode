#!/usr/bin/env python3
# /// script
# requires-python = "==3.12.*"
# dependencies = []
# ///
"""fcitx5-umode 数据生成脚本。

从固定版本的公开数据源生成运行期数据文件：

- data/chaizi.tsv  拆字索引：部件全拼拼接串 -> 按排名排序的候选汉字
- data/strokes.tsv 笔画索引：h/s/p/n/z 笔画串 -> 按排名排序的候选汉字
- data/ranks.tsv   全局候选排名：汉字 -> rank（越小越优先）
- data/meta.json   本次生成使用的源版本/校验和与统计信息

数据源（均固定 commit/版本并校验 sha256）：
- cjkvi-ids 的 ids.txt（源自 CHISE IDS，GPLv2）提供汉字拆解结构
- Unicode Unihan.zip（Unicode License）提供部件读音
- takushun-wu/han-ideographs-stroke-order 的 order.tsv（CC0-1.0）提供笔顺序列

重要规则（详见 docs/plan/2026-12-25-umode-plan.md §5）：
1. 每个目标字生成两类键：
   - 直接部件：把根 IDS 的二叉/三叉结构展开为“可读音部件序列”（如 想 -> xiang'xin）
   - 完全拆分：把部件继续按其 IDS 展开到底（如 想 -> mu'mu'xin），
     遇到含占位符/笔画分解的无效子树时保留原部件（如 龘 -> long'long'long）
2. 部件读音的 ü 一律转成 v（输入法习惯，如 女 -> nv），去音调、小写；
   优先采用现代辞书读音（kHanyuPinlu/kMandarin/kXHC1983/kTGHZ2013），
   常见部首/偏旁补充人工别名表（如 氵->shui、扌->shou）。
3. 候选排名：GB2312 一级字 > GB2312 二级字 > 基本区其余 > 扩展 A > 扩展 B 及以后。
   该排名只用于候选排序，不追求严格词频。

用法：
    uv run --locked scripts/gen_data.py
    uv run --locked scripts/gen_data.py --cache-dir /path/to/cached/sources

下载走标准 HTTPS，如需代理请通过环境变量 HTTPS_PROXY 提供（脚本内不写死代理）。
"""

from __future__ import annotations

import argparse
import hashlib
import io
import itertools
import json
import pathlib
import re
import sys
import unicodedata
import urllib.request
import zipfile
from collections import defaultdict

PROJECT_ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_CACHE_DIR = PROJECT_ROOT / ".cache" / "data-sources"
DEFAULT_OUT_DIR = PROJECT_ROOT / "data"

# 固定数据源：名字 -> (URL, sha256)。更新数据时必须同时更新 URL 与校验和。
SOURCES: dict[str, tuple[str, str]] = {
    "ids.txt": (
        "https://raw.githubusercontent.com/cjkvi/cjkvi-ids/"
        "86b4d16159f0079437870408f0ca186e529015db/ids.txt",
        "bfc70a8c09f9f5616ebf0543bd6681e67314e9f7ae2307e5ae8c6f15bdc5c6a6",
    ),
    "order.tsv": (
        "https://raw.githubusercontent.com/takushun-wu/"
        "han-ideographs-stroke-order/"
        "9fda75e04642ea9aec17afa0434c91b2fd6a90df/order.tsv",
        "6fd0eb71a25d9e5387702a523df2e14312fd8f853d8a321ed7dc0f1db2c9e169",
    ),
    "Unihan.zip": (
        "https://www.unicode.org/Public/18.0.0/ucd/Unihan.zip",
        "4c93ea9c1f636451729a840978f1667a53886af37ba854fdcce109721c63d43e",
    ),
}

# IDC（Ideographic Description Character）的操作数个数；未列出的 U+2FF0-U+2FFF 视为非法。
IDC_ARITY: dict[str, int] = {
    "\u2ff0": 2,  # ⿰ 左右
    "\u2ff1": 2,  # ⿱ 上下
    "\u2ff2": 3,  # ⿲ 左中右
    "\u2ff3": 3,  # ⿳ 上中下
    "\u2ff4": 2,  # ⿴ 全包围
    "\u2ff5": 2,  # ⿵ 上三包围
    "\u2ff6": 2,  # ⿶ 下三包围
    "\u2ff7": 2,  # ⿷ 左三包围
    "\u2ff8": 2,  # ⿸ 左上包围
    "\u2ff9": 2,  # ⿹ 右上包围
    "\u2ffa": 2,  # ⿺ 左下包围
    "\u2ffb": 2,  # ⿻ 重叠
}

# 常见部首/偏旁的人工读音别名。Unihan 对部分部首给出的读音偏生僻或缺失，
# 这里补充用户通常输入的读音（如 氵 打 shui、辶 打 zou、疒 打 chuang），与 Unihan 读音取并集。
RADICAL_ALIASES: dict[str, tuple[str, ...]] = {
    "亻": ("ren",),
    "冫": ("bing",),
    "氵": ("shui",),
    "扌": ("shou",),
    "忄": ("xin",),
    "讠": ("yan",),
    "纟": ("si",),
    "钅": ("jin",),
    "饣": ("shi",),
    "礻": ("shi",),
    "衤": ("yi",),
    "艹": ("cao",),
    "⺮": ("zhu",),
    "辶": ("zou",),
    "阝": ("fu", "yi"),
    "廴": ("yin",),
    "彳": ("chi",),
    "彡": ("shan",),
    "犭": ("quan",),
    "牜": ("niu",),
    "灬": ("huo",),
    "宀": ("bao", "mian"),
    "疒": ("chuang",),
    "广": ("guang",),
    "冖": ("mi",),
    "匚": ("fang",),
    "匸": ("xi",),
    "厶": ("si",),
    "廾": ("gong",),
    "弋": ("yi",),
    "彐": ("ji",),
    "屮": ("che",),
    "幺": ("yao",),
    "攵": ("fan", "pu"),
    "夂": ("zhi",),
    "癶": ("bo",),
    "罒": ("wang", "si"),
    "耂": ("lao",),
    "虍": ("hu",),
    "覀": ("ya",),
    "爫": ("zhua", "zhao"),
    "亠": ("tou",),
    "冂": ("jiong",),
    "凵": ("kan",),
    "勹": ("bao",),
    "匕": ("bi",),
    "丿": ("pie",),
    "乀": ("na",),
    "乁": ("yi",),
    "亅": ("jue",),
    "乚": ("yi",),
    "乛": ("zhe",),
    "〇": ("ling",),
}

# Unihan 各读音字段的读取优先级（只取现代常用读音，避免古音组合爆炸）。
READING_FIELDS = ("kHanyuPinlu", "kMandarin", "kXHC1983", "kTGHZ2013", "kHanyuPinyin")
MAX_READINGS_PER_COMPONENT = 3
MAX_KEYS_PER_CHAR = 32
MAX_KEY_LENGTH = 64
MAX_COMPONENTS = 16
MAX_FLATTEN_DEPTH = 12

DIGIT_TO_STROKE = {"1": "h", "2": "s", "3": "p", "4": "n", "5": "z"}

_UMLAUT_TO_V = str.maketrans(
    {
        "ü": "v",
        "ǖ": "v",
        "ǘ": "v",
        "ǚ": "v",
        "ǜ": "v",
        "Ü": "v",
        "Ǖ": "v",
        "Ǘ": "v",
        "Ǚ": "v",
        "Ǜ": "v",
    }
)


def log(message: str) -> None:
    """打印进度信息到 stderr，避免污染 stdout。"""
    print(message, file=sys.stderr, flush=True)


def sha256_file(path: pathlib.Path) -> str:
    """计算文件 sha256 十六进制串。"""
    digest = hashlib.sha256()
    with path.open("rb") as fp:
        for chunk in iter(lambda: fp.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def ensure_source(name: str, cache_dir: pathlib.Path) -> pathlib.Path:
    """确保某个固定数据源已缓存且 sha256 正确，返回本地路径。"""
    url, expected = SOURCES[name]
    path = cache_dir / name
    if path.exists():
        actual = sha256_file(path)
        if actual == expected:
            return path
        log(f"[warn] 缓存文件校验失败，将重新下载: {path}")
        path.unlink()

    cache_dir.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".part")
    log(f"[download] {name} <- {url}")
    request = urllib.request.Request(url, headers={"User-Agent": "fcitx5-umode-data/1"})
    with urllib.request.urlopen(request, timeout=120) as response, tmp.open("wb") as fp:
        while True:
            chunk = response.read(1 << 20)
            if not chunk:
                break
            fp.write(chunk)
    actual = sha256_file(tmp)
    if actual != expected:
        tmp.unlink(missing_ok=True)
        raise RuntimeError(f"{name} sha256 不匹配: 期望 {expected}, 实际 {actual}")
    tmp.rename(path)
    return path


def normalize_pinyin(raw: str) -> str:
    """把带音调/ü 的拼音归一化为无音调小写 ASCII，ü 转 v。"""
    text = raw.strip().translate(_UMLAUT_TO_V)
    decomposed = unicodedata.normalize("NFD", text)
    text = "".join(ch for ch in decomposed if unicodedata.category(ch) != "Mn")
    text = text.lower()
    return "".join(ch for ch in text if "a" <= ch <= "z")


def parse_readings_from_unihan(unihan_zip: pathlib.Path) -> dict[str, tuple[str, ...]]:
    """从 Unihan_Readings.txt 提取每个汉字的现代读音列表（已归一化、去重）。"""
    raw_fields: dict[str, dict[str, str]] = defaultdict(dict)
    with zipfile.ZipFile(unihan_zip) as zf:
        with zf.open("Unihan_Readings.txt") as raw:
            for line in io.TextIOWrapper(raw, encoding="utf-8"):
                if not line or line.startswith("#"):
                    continue
                parts = line.rstrip("\n").split("\t")
                if len(parts) < 3:
                    continue
                cp, field, value = parts[0], parts[1], parts[2]
                if field in READING_FIELDS:
                    raw_fields[cp].setdefault(field, value)

    result: dict[str, tuple[str, ...]] = {}
    for cp, fields in raw_fields.items():
        if not cp.startswith("U+"):
            continue
        try:
            char = chr(int(cp[2:], 16))
        except ValueError:
            continue
        readings: list[str] = []

        def add(candidate: str) -> None:
            """添加一个归一化后的读音，保持首次出现顺序并去重。"""
            normalized = normalize_pinyin(candidate)
            if normalized and normalized not in readings:
                readings.append(normalized)

        # kHanyuPinlu 带词频，如 "zhǎng(1879) cháng(1179)"，按词频从高到低排列。
        if "kHanyuPinlu" in fields:
            for match in re.finditer(r"([^\s(]+)\(\d+\)", fields["kHanyuPinlu"]):
                add(match.group(1))
        # kMandarin 通常只有一个读音，个别有空格分隔的多个读音。
        if "kMandarin" in fields:
            for token in fields["kMandarin"].split():
                add(token)
        # kXHC1983 / kTGHZ2013 形如 "0121.040:cháng 1456.020:zhǎng"，最多补 2 个。
        for field in ("kXHC1983", "kTGHZ2013"):
            if field not in fields:
                continue
            count = 0
            for token in fields[field].split():
                if ":" not in token:
                    continue
                for syllable in token.split(":", 1)[1].split(","):
                    add(syllable)
                    count += 1
                    if count >= 2:
                        break
                if count >= 2:
                    break
        # 没有任何现代辞书读音时，才用 kHanyuPinyin 的第一个读音兜底。
        if not readings and "kHanyuPinyin" in fields:
            hanyu_tokens = fields["kHanyuPinyin"].split()
            if hanyu_tokens and ":" in hanyu_tokens[0]:
                for syllable in hanyu_tokens[0].split(":", 1)[1].split(",")[:2]:
                    add(syllable)

        if readings:
            result[char] = tuple(readings[:MAX_READINGS_PER_COMPONENT])
    return result


def strip_ids_annotations(expr: str) -> str:
    """去掉 cjkvi-ids 表达式中的区域标注（如 [G]、[GTJK]），仅保留 IDS 结构。"""
    return re.sub(r"\[[^\]]*\]", "", expr)


def parse_ids_tree(expr: str) -> tuple | str | None:
    """解析一条 IDS 表达式为嵌套元组（结构节点）或单字（叶子）。

    结构节点形如 (IDC字符, 子节点1, ...)；非法表达式（缺操作数、未知 IDC、
    多余字符）返回 None。
    """
    pos = 0
    length = len(expr)

    def parse_node() -> tuple | str:
        """递归下降解析一个节点。"""
        nonlocal pos
        if pos >= length:
            raise ValueError("unexpected end of IDS")
        ch = expr[pos]
        pos += 1
        arity = IDC_ARITY.get(ch)
        if arity is not None:
            children = tuple(parse_node() for _ in range(arity))
            return (ch,) + children
        if "\u2ff0" <= ch <= "\u2fff":
            raise ValueError(f"unsupported IDC: U+{ord(ch):04X}")
        return ch

    try:
        node = parse_node()
    except (ValueError, RecursionError):
        return None
    if pos != length:
        return None
    return node


def is_unified_ideograph(char: str) -> bool:
    """判断单字符是否是 CJK 统一表意文字（基本区/扩展区，不含兼容区与部首）。"""
    if len(char) != 1:
        return False
    cp = ord(char)
    return (
        0x3400 <= cp <= 0x4DBF  # 扩展 A
        or 0x4E00 <= cp <= 0x9FFF  # 基本区
        or 0x20000 <= cp <= 0x3FFFF  # 扩展 B 及以后
    )


class IdsDatabase:
    """IDS 数据库：保存可解析的拆解树，并为每个字生成可读音部件序列。"""

    def __init__(self, ids_path: pathlib.Path, readings: dict[str, tuple[str, ...]]):
        self.readings = readings
        self.nodes: dict[str, tuple | str] = {}
        self._reading_cache: dict[str, tuple[str, ...]] = {}
        self._flatten_char_cache: dict[str, tuple[str, ...] | None] = {}

        with ids_path.open(encoding="utf-8") as fp:
            for line in fp:
                if not line or line.startswith("#"):
                    continue
                parts = line.rstrip("\n").split("\t")
                if len(parts) < 3:
                    continue
                char, expr = parts[1], parts[2]
                if len(char) != 1 or char in self.nodes:
                    continue
                tree = parse_ids_tree(strip_ids_annotations(expr))
                if tree is not None:
                    self.nodes[char] = tree

    def readings_for(self, char: str) -> tuple[str, ...]:
        """返回某个部件字的可用读音：人工别名优先，再补 Unihan 读音，去重限量。"""
        cached = self._reading_cache.get(char)
        if cached is not None:
            return cached
        merged: list[str] = []
        for syllable in (*RADICAL_ALIASES.get(char, ()), *self.readings.get(char, ())):
            if syllable and syllable not in merged:
                merged.append(syllable)
            if len(merged) >= MAX_READINGS_PER_COMPONENT:
                break
        result = tuple(merged)
        self._reading_cache[char] = result
        return result

    def _direct_sequence(self, node: tuple | str) -> tuple[str, ...]:
        """把结构节点摊平为一层叶子字符序列（不展开叶子字的内部拆解）。"""
        if isinstance(node, str):
            return (node,)
        out: list[str] = []
        for child in node[1:]:
            out.extend(self._direct_sequence(child))
        return tuple(out)

    def _flatten_node(
        self, node: tuple | str, stack: frozenset[str], depth: int
    ) -> tuple[str, ...] | None:
        """递归展开结构节点，返回展开后的叶子序列；遇到不可读音叶子返回 None。"""
        if isinstance(node, str):
            return self._flatten_char(node, stack, depth)
        out: list[str] = []
        for child in node[1:]:
            sub = self._flatten_node(child, stack, depth)
            if sub is None:
                return None
            out.extend(sub)
        return tuple(out)

    def _flatten_char(
        self, char: str, stack: frozenset[str], depth: int
    ) -> tuple[str, ...] | None:
        """展开单个部件字：有有效 IDS 拆解且能完全展开则展开，否则保留自身（需可读音）。"""
        if stack == frozenset() and char in self._flatten_char_cache:
            return self._flatten_char_cache[char]

        result: tuple[str, ...] | None = None
        tree = self.nodes.get(char)
        if (
            depth < MAX_FLATTEN_DEPTH
            and char not in stack
            and tree is not None
            and not isinstance(tree, str)
            and tree[0] != char
        ):
            result = self._flatten_node(tree, stack | {char}, depth + 1)
        if result is None:
            result = (char,) if self.readings_for(char) else None

        if stack == frozenset():
            self._flatten_char_cache[char] = result
        return result

    def generate_keys(self, char: str) -> list[str]:
        """为一个目标汉字生成全部拆字键（直接部件 + 完全拆分），已去重限量。"""
        tree = self.nodes.get(char)
        if tree is None or isinstance(tree, str) or tree[0] == char:
            return []

        sequences: list[tuple[str, ...]] = []
        direct = self._direct_sequence(tree)
        if all(self.readings_for(part) for part in direct):
            sequences.append(direct)

        full = self._flatten_node(tree, frozenset({char}), 0)
        if full and all(self.readings_for(part) for part in full):
            sequences.append(full)

        keys: list[str] = []
        seen: set[str] = set()
        for sequence in sequences:
            if not sequence or len(sequence) > MAX_COMPONENTS:
                continue
            reading_lists = [self.readings_for(part) for part in sequence]
            if not all(reading_lists):
                continue
            for combo in itertools.product(*reading_lists):
                key = "".join(combo)
                if not key or len(key) > MAX_KEY_LENGTH or key in seen:
                    continue
                seen.add(key)
                keys.append(key)
                if len(keys) >= MAX_KEYS_PER_CHAR:
                    return keys
        return keys


def build_chaizi(
    ids: IdsDatabase,
) -> tuple[dict[str, set[str]], dict[str, int]]:
    """遍历 IDS 中所有统一表意文字目标字，构建 拆字键 -> 汉字集合。"""
    chaizi: dict[str, set[str]] = defaultdict(set)
    stats = {
        "ids_targets": 0,
        "chaizi_chars": 0,
        "chaizi_keys": 0,
        "chars_without_keys": 0,
    }
    for char, tree in ids.nodes.items():
        if not is_unified_ideograph(char):
            continue
        if isinstance(tree, str) or tree[0] == char:
            continue
        stats["ids_targets"] += 1
        keys = ids.generate_keys(char)
        if not keys:
            stats["chars_without_keys"] += 1
            continue
        for key in keys:
            chaizi[key].add(char)
    stats["chaizi_chars"] = len({ch for chars in chaizi.values() for ch in chars})
    stats["chaizi_keys"] = len(chaizi)
    return chaizi, stats


def build_strokes(
    order_path: pathlib.Path,
) -> tuple[dict[str, set[str]], dict[str, int]]:
    """解析 order.tsv，构建 笔画串(h/s/p/n/z) -> 汉字集合。"""
    strokes: dict[str, set[str]] = defaultdict(set)
    stats = {"stroke_lines": 0, "stroke_chars": 0, "stroke_keys": 0, "skipped": 0}
    with order_path.open(encoding="utf-8") as fp:
        for line in fp:
            line = line.rstrip("\n")
            if not line:
                continue
            stats["stroke_lines"] += 1
            parts = line.split("\t")
            if len(parts) < 5:
                stats["skipped"] += 1
                continue
            char, cp_text, count_text, seq_text = parts[1], parts[2], parts[3], parts[4]
            if (
                len(char) != 1
                or not cp_text.startswith("U+")
                or not is_unified_ideograph(char)
            ):
                stats["skipped"] += 1
                continue
            try:
                cp = int(cp_text[2:], 16)
                count = int(count_text)
            except ValueError:
                stats["skipped"] += 1
                continue
            if cp != ord(char) or count <= 0 or len(seq_text) != count:
                stats["skipped"] += 1
                continue
            if any(digit not in DIGIT_TO_STROKE for digit in seq_text):
                stats["skipped"] += 1
                continue
            key = "".join(DIGIT_TO_STROKE[digit] for digit in seq_text)
            strokes[key].add(char)
    stats["stroke_chars"] = len({ch for chars in strokes.values() for ch in chars})
    stats["stroke_keys"] = len(strokes)
    return strokes, stats


def rank_tuple(char: str) -> tuple[int, int]:
    """计算候选排序键：GB2312 一级 > 二级 > 基本区其余 > 扩展 A > 扩展 B+。

    同级内 GB2312 汉字按区位码顺序（一级按拼音序，二级按部首序），
    其余按 Unicode 码位升序。数值越小越优先。
    """
    cp = ord(char)
    try:
        encoded = char.encode("gb2312")
    except UnicodeEncodeError:
        encoded = b""
    if len(encoded) == 2:
        if 0xB0 <= encoded[0] <= 0xD7:
            return (0, (encoded[0] << 8) | encoded[1])
        if 0xD8 <= encoded[0] <= 0xF7:
            return (1, (encoded[0] << 8) | encoded[1])
    if 0x4E00 <= cp <= 0x9FFF:
        return (2, cp)
    if 0x3400 <= cp <= 0x4DBF:
        return (3, cp)
    return (4, cp)


def build_ranks(
    chaizi: dict[str, set[str]], strokes: dict[str, set[str]]
) -> tuple[dict[str, int], list[str]]:
    """为所有出现在拆字/笔画候选中的汉字分配全局排名 rank（0 起，越小越优先）。"""
    all_chars: set[str] = set()
    for chars in chaizi.values():
        all_chars.update(chars)
    for chars in strokes.values():
        all_chars.update(chars)
    ordered = sorted(all_chars, key=rank_tuple)
    ranks = {char: index for index, char in enumerate(ordered)}
    return ranks, ordered


def write_index(
    path: pathlib.Path,
    header: list[str],
    index: dict[str, set[str]],
    ranks: dict[str, int],
) -> None:
    """把 key -> 汉字集合 按 key 字节序排序写出 TSV，候选按 rank 升序拼接。"""
    with path.open("w", encoding="utf-8", newline="\n") as fp:
        for comment in header:
            fp.write(f"# {comment}\n")
        for key in sorted(index):
            chars = sorted(index[key], key=lambda char: ranks[char])
            fp.write(f"{key}\t{''.join(chars)}\n")


def main() -> int:
    parser = argparse.ArgumentParser(description="生成 fcitx5-umode 数据文件")
    parser.add_argument(
        "--cache-dir",
        type=pathlib.Path,
        default=DEFAULT_CACHE_DIR,
        help=f"数据源缓存目录（默认 {DEFAULT_CACHE_DIR}）",
    )
    parser.add_argument(
        "--out-dir",
        type=pathlib.Path,
        default=DEFAULT_OUT_DIR,
        help=f"输出目录（默认 {DEFAULT_OUT_DIR}）",
    )
    args = parser.parse_args()

    ids_path = ensure_source("ids.txt", args.cache_dir)
    order_path = ensure_source("order.tsv", args.cache_dir)
    unihan_path = ensure_source("Unihan.zip", args.cache_dir)

    log("[1/5] 解析 Unihan 读音 ...")
    readings = parse_readings_from_unihan(unihan_path)
    log(f"      得到 {len(readings)} 个字的读音")

    log("[2/5] 解析 IDS 拆解并生成拆字键 ...")
    ids = IdsDatabase(ids_path, readings)
    log(f"      IDS 可解析条目: {len(ids.nodes)}")
    chaizi, chaizi_stats = build_chaizi(ids)
    log(f"      拆字: {chaizi_stats}")

    log("[3/5] 解析笔顺数据 ...")
    strokes, stroke_stats = build_strokes(order_path)
    log(f"      笔画: {stroke_stats}")

    log("[4/5] 生成候选排名 ...")
    ranks, ordered_chars = build_ranks(chaizi, strokes)
    log(f"      排名覆盖汉字: {len(ranks)}")

    log("[5/5] 写出数据文件 ...")
    out_dir: pathlib.Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)

    chaizi_header = [
        "fcitx5-umode 拆字索引（自动生成，勿手改；生成脚本 scripts/gen_data.py）",
        "格式: 部件全拼拼接键<TAB>按排名排序的候选汉字（UTF-8 连续拼接）",
        f"来源: cjkvi-ids ids.txt sha256={SOURCES['ids.txt'][1]} + Unihan 18.0.0 读音",
    ]
    strokes_header = [
        "fcitx5-umode 笔画索引（自动生成，勿手改；生成脚本 scripts/gen_data.py）",
        "格式: h横 s竖 p撇 n捺 z折 笔画串<TAB>按排名排序的候选汉字（UTF-8 连续拼接）",
        f"来源: takushun-wu/han-ideographs-stroke-order order.tsv sha256={SOURCES['order.tsv'][1]}",
    ]
    ranks_header = [
        "fcitx5-umode 候选全局排名（自动生成，勿手改；生成脚本 scripts/gen_data.py）",
        "格式: 汉字<TAB>rank（越小越优先）；排序规则: GB2312一级 < 二级 < 基本区其余 < 扩展A < 扩展B+",
    ]
    write_index(out_dir / "chaizi.tsv", chaizi_header, chaizi, ranks)
    write_index(out_dir / "strokes.tsv", strokes_header, strokes, ranks)

    with (out_dir / "ranks.tsv").open("w", encoding="utf-8", newline="\n") as fp:
        for comment in ranks_header:
            fp.write(f"# {comment}\n")
        for char in ordered_chars:
            fp.write(f"{char}\t{ranks[char]}\n")

    meta = {
        "schema": 1,
        "sources": {
            name: {"url": url, "sha256": sha} for name, (url, sha) in SOURCES.items()
        },
        "counts": {
            **chaizi_stats,
            **stroke_stats,
            "ranked_chars": len(ranks),
        },
        "rules": {
            "max_keys_per_char": MAX_KEYS_PER_CHAR,
            "max_readings_per_component": MAX_READINGS_PER_COMPONENT,
            "max_components": MAX_COMPONENTS,
            "max_key_length": MAX_KEY_LENGTH,
        },
    }
    (out_dir / "meta.json").write_text(
        json.dumps(meta, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    log("完成。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
