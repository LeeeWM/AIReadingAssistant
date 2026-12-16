#!/usr/bin/env python3
"""Import the two 欧路词典 (Eudic) MDict books this app shows as its second row.

Reads
    %APPDATA%\\Francochinois\\eudic\\Dicts\\<hash>\\优词英语词源词典.mdx   (词源)
    %APPDATA%\\Francochinois\\eudic\\Dicts\\<hash>\\英汉大词典（第2版）.mdx  (综合)
and writes a small SQLite index to
    %APPDATA%\\ReadingAssistant\\eudic-dicts.db

The MDX files stay where the user installed them; only the cleaned rich text body of an
entry, the IPA of the headword and the book name are copied into the index, so the index can
be deleted and rebuilt at any time. Nothing from the books is ever written into this
repository.

Index schema 2 stores the book's own layout (see "Rich text" below) instead of plain text:
the popup draws the blocks the books already distinguish (词头 / 词性 / 义项 / 例句 / 词根词缀)
with GDI. An index written by an older version is refused by the reader, which asks for a
rebuild.

Usage
    python tools/import_eudic_dicts.py               # import both books (default paths)
    python tools/import_eudic_dicts.py --verify      # import + print the sample lookups
    python tools/import_eudic_dicts.py --out D:\\tmp\\eudic-dicts.db
    python tools/import_eudic_dicts.py --mdx etymology=D:\\path\\x.mdx

Only the Python standard library is used (zlib + sqlite3).
"""

from __future__ import annotations

import argparse
import os
import re
import sqlite3
import struct
import sys
import time
import zlib
from html import unescape
from html.parser import HTMLParser
from typing import Iterable, Iterator, NamedTuple

# --------------------------------------------------------------------------------------
# Book identity: the two books are picked by file name, not by folder hash, because the
# hash folder name changes every time a user reinstalls a book.
# --------------------------------------------------------------------------------------
ETYMOLOGY = "etymology"            # 优词英语词源词典 — 词源 / 词根词缀
COMPREHENSIVE = "comprehensive"    # 英汉大词典（第2版）— 综合释义
SOURCES = (ETYMOLOGY, COMPREHENSIVE)

# File name fragments that identify each book (case-insensitive substring match).
BOOK_MATCHERS = {
    ETYMOLOGY: ("优词英语词源词典",),
    COMPREHENSIVE: ("英汉大词典",),
}

# --------------------------------------------------------------------------------------
# Pure text helpers (unit-tested from tests/test_eudic_import.py)
# --------------------------------------------------------------------------------------
def normalize_headword(text: str) -> str:
    """Lookup key: lowercase ASCII, everything but letters, digits and non-ASCII dropped.

    MDict books are built with ``StripKey="Yes"``, which is why the lookup form ignores
    punctuation and blanks completely (``take for granted`` -> ``takeforgranted``). The C++
    reader (``normalizeKey`` in src/dictionary/eudic.cpp) implements exactly this rule, byte
    for byte, so the two sides can never drift apart.
    """
    if not text:
        return ""
    out = []
    for ch in text:
        if "A" <= ch <= "Z":
            out.append(chr(ord(ch) + 32))
        elif ord(ch) > 0x7F:
            out.append(ch)                      # non-ASCII kept as written
        elif ch.isalnum():
            out.append(ch)
    return "".join(out)


def lookup_candidates(word: str) -> list[str]:
    """Keys the reader tries, most specific first (mirrors lookupCandidates() in eudic.cpp).

    Only used by --verify to report what the app would actually show; the indexed keys are
    plain normalize_headword() values.
    """
    out: list[str] = []

    def push(key: str) -> None:
        if key and key not in out:
            out.append(key)

    lower = word.lower()
    push(normalize_headword(word))

    def stem(drop: int, restore: str = "") -> None:
        base = lower[: len(lower) - drop] if drop else lower
        if not base:
            return
        push(normalize_headword(base))
        push(normalize_headword(base + restore))

    if len(lower) > 3 and lower.endswith("ies"):
        push(normalize_headword(lower[:-3] + "y"))
    if len(lower) > 3 and lower.endswith("ied"):
        push(normalize_headword(lower[:-3] + "y"))
    if len(lower) > 2 and lower.endswith("es"):
        stem(2)
    if len(lower) > 1 and lower.endswith("s"):
        stem(1)
    if len(lower) > 3 and lower.endswith("ing"):
        stem(3, "e")
    if len(lower) > 2 and lower.endswith("ed"):
        stem(2, "e")
    if len(lower) > 1 and lower.endswith("d"):
        stem(1)
    if len(lower) > 2 and lower.endswith("ly"):
        stem(2)
    return out


_TAG = re.compile(r"<[^>]*>")
_DROP_BLOCK = re.compile(
    r"<(script|style|link|head|noscript)\b.*?</\1\s*>|<(script|style|link)\b[^>]*/?>",
    re.IGNORECASE | re.DOTALL,
)
_BLOCK_TAGS = re.compile(
    r"</?(?:div|p|br|hr|li|ul|ol|tr|table|tbody|thead|body|html|h[1-6]|dd|dt|dl)\b[^>]*>",
    re.IGNORECASE,
)

_NAV_NOISE = re.compile(
    r"(?:回到顶部|返回顶部|點擊|点击|^top$|topAnchor|_topc|_topq|^【?top】?$)", re.IGNORECASE
)
_WS = re.compile(r"[ \t\u00a0\u3000]+")
_MULTI_BLANK = re.compile(r"\n{3,}")
_HG_HEAD = re.compile(r"<div[^>]*\bclass\s*=\s*[\"']?hg\b[^>]*>.*?</div>", re.IGNORECASE | re.DOTALL)
_SYLLABIFIED = re.compile(r"<span[^>]*\bclass\s*=\s*[\"']?syllabified\b[^>]*>.*?</span>",
                          re.IGNORECASE | re.DOTALL)
_JUMP_LINK = re.compile(r"<a[^>]*\bhref\s*=\s*[\"']#[^\"']*[\"'][^>]*>.*?</a>", re.IGNORECASE | re.DOTALL)


def html_to_text(html: str) -> str:
    """Turn a MDX record body into plain text the popup can draw.

    Keeps the structure the books rely on (line per sense / example, a leading ① ② or
    1. 2. stays where it was), drops css/script/link tags, images and the reading-aid
    navigation anchors, decodes entities, collapses runs of blanks and blank lines.
    """
    if not html:
        return ""
    text = html.replace("\r\n", "\n").replace("\r", "\n")
    text = _DROP_BLOCK.sub(" ", text)
    # Reading-aid furniture that only exists for the browser/Eudic view: the "<div
    # class=hg>" headword block (the popup prints the word and its IPA itself), the
    # duplicated hyphenated headword, and the in-page jump links (n.| a.| 回到顶部).
    text = _HG_HEAD.sub(" ", text)
    text = _SYLLABIFIED.sub(" ", text)
    text = _JUMP_LINK.sub(" ", text)
    text = re.sub(r"<img\b[^>]*>", " ", text, flags=re.IGNORECASE)
    text = _BLOCK_TAGS.sub("\n", text)
    text = _TAG.sub("", text)
    text = unescape(text)
    lines = []
    for raw in text.split("\n"):
        line = _WS.sub(" ", raw).strip()
        if not line:
            continue
        if _NAV_NOISE.fullmatch(line):
            continue
        lines.append(line)
    return _MULTI_BLANK.sub("\n\n", "\n".join(lines)).strip()


_PR_OPEN = re.compile(r"<span[^>]*\bclass\s*=\s*[\"']?pr\b[^>]*>", re.IGNORECASE)
_SPAN_TAG = re.compile(r"<(/?)span\b[^>]*>", re.IGNORECASE)


def _span_inner(html: str, start: int) -> tuple[str, int]:
    """Text of the ``<span>`` whose opening tag ends at ``start``, honouring nesting.

    ``英汉大词典`` writes the IPA as ``<span class="pr">ˌkɒntrɪˈbjuːʃ<span
    class="i">ə</span>n</span>``: the nested span is part of the transcription, so a
    non-greedy regex would lose the trailing ``n``.
    """
    depth = 1
    pos = start
    while depth > 0:
        match = _SPAN_TAG.search(html, pos)
        if not match:
            return html[start:], len(html)
        depth += -1 if match.group(1) else 1
        pos = match.end()
        if depth == 0:
            return html[start:match.start()], pos
    return html[start:], pos


def extract_ipa(html: str) -> str:
    """IPA of the headword: every ``span.pr`` of the record, in book order, deduplicated.

    Slashes are added when the book omits them; at most two readings (英音 / 美音) are kept
    because that is all the popup title row has room for.
    """
    if not html:
        return ""
    found: list[str] = []
    for match in _PR_OPEN.finditer(html):
        inner, _end = _span_inner(html, match.end())
        value = unescape(_TAG.sub("", inner)).strip()
        if not value:
            continue
        if not (value.startswith("/") or value.startswith("[")):
            value = f"/{value}/"
        if value not in found:
            found.append(value)
        if len(found) == 2:
            break
    return " ".join(found)


def limit_text(text: str, max_chars: int) -> str:
    """Hard cap for one body (a few 英汉大词典 entries run past 20k characters)."""
    if len(text) <= max_chars:
        return text
    cut = text[:max_chars]
    nl = cut.rfind("\n")
    if nl > max_chars // 2:
        cut = cut[:nl]
    return cut.rstrip() + "\n…"


# --------------------------------------------------------------------------------------
# Rich text (index schema 2): keep the layout the book already carries
#
# The popup draws the 词典 area itself (no HTML view), so a body is a flat list of **block
# lines** in a small canonical markup that src/dictionary/richtext.cpp parses:
#
#     <div class="KIND" lv="N"><span class="num">1</span>text <b>bold</b> <i>italic</i></div>
#
#   KIND  head    word + transcription of a homograph
#         pos     part of speech (n. / v. / adj.)
#         sense   one definition; `<span class="num">` carries the book's own numbering
#         eg      example: `<span class="ex">` English (italic, gray) + its translation
#         etym    etymology / 词根词缀 explanation
#         note    supplementary note (用法, 频率, 亦读作…)
#         phrase  phrase / subentry headword, its definitions follow indented
#         deriv   derivative word (+ its part of speech)
#         text    anything that did not match a block (never dropped)
#   lv    indent level of a nested definition (phrase / derivative content)
#   inline: <b>, <i>, <span class="ipa|pos|lab|dim">
#
# Every character of the record's text ends up in some block: unknown tags are dropped but
# their text is kept, and a record whose structure is not recognised falls back to the plain
# text html_to_text() produces. That is also what keeps the C++ side safe - it renders plain
# text and stale markup with the same code path.
# --------------------------------------------------------------------------------------
SCHEMA_VERSION = "2"

_VOID_TAGS = frozenset({"br", "img", "hr", "link", "meta", "input", "source", "wbr", "area",
                        "base", "col", "param", "track"})
_DROP_TAGS = frozenset({"script", "style", "head", "noscript", "link", "img", "hr", "meta",
                        "title", "option"})
# Blocks the C++ side knows, in the order a reader expects them.
RICH_KINDS = ("head", "pos", "sense", "eg", "etym", "note", "phrase", "deriv", "text")
# Leading labels of an explanation that are set in bold ("词根词缀： con- + -tribut- + -ion").
_LABEL_HEAD = re.compile(
    r"^\s*(词根词缀|词源|词义|说明|出处|来源|用法|记忆|辨析|短语|例句|同义|反义|补充|注意)\s*[：:]")
_SPACES = re.compile(r"[ \t\r\n\u00a0\u3000]+")


def _norm_space(text: str) -> str:
    """Collapse every run of blanks (including &nbsp; and the full-width space) into one."""
    return _SPACES.sub(" ", text)


class _Node:
    __slots__ = ("tag", "attrs", "children")

    def __init__(self, tag: str, attrs: dict | None = None):
        self.tag = tag
        self.attrs = attrs or {}
        self.children: list = []


class _TreeBuilder(HTMLParser):
    """HTML → a forgiving tree. Unknown end tags and unclosed tags never abort the parse."""

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.root = _Node("#root")
        self._stack = [self.root]

    def handle_starttag(self, tag, attrs):
        node = _Node(tag, {name: (value or "") for name, value in attrs})
        self._stack[-1].children.append(node)
        if tag not in _VOID_TAGS:
            self._stack.append(node)

    def handle_startendtag(self, tag, attrs):
        self._stack[-1].children.append(_Node(tag, {n: (v or "") for n, v in attrs}))

    def handle_endtag(self, tag):
        for i in range(len(self._stack) - 1, 0, -1):
            if self._stack[i].tag == tag:
                del self._stack[i:]
                return
        # a stray end tag (the books have a few) is simply ignored

    def handle_data(self, data):
        if data:
            self._stack[-1].children.append(data)


def _classes(node: _Node) -> set:
    return set((node.attrs.get("class") or "").split())


def _text_of(node, skip: tuple = ("syllabified",)) -> str:
    """Visible text of a subtree: drop noise tags and the duplicated syllable spelling."""
    skip_set = set(skip)
    parts: list[str] = []

    def rec(current):
        for child in current.children:
            if isinstance(child, str):
                parts.append(child)
            elif child.tag in _DROP_TAGS:
                continue
            elif _classes(child) & skip_set:
                continue
            else:
                rec(child)

    rec(node)
    return _norm_space("".join(parts)).strip()


def _texts_of(node, cls: str) -> list[str]:
    """Every descendant with the given class (document order), skipping nested duplicates."""
    out: list[str] = []

    def rec(current):
        for child in current.children:
            if isinstance(child, str):
                continue
            if cls in _classes(child):
                out.append(_text_of(child))
            else:
                rec(child)

    rec(node)
    return out


def _with_slashes(ipa: str) -> str:
    ipa = ipa.strip()
    if not ipa or ipa.startswith("/") or ipa.startswith("["):
        return ipa
    return f"/{ipa}/"


class _Block:
    """One logical paragraph of a dictionary entry: kind + indent level + styled runs."""
    __slots__ = ("kind", "level", "number", "runs")

    def __init__(self, kind: str, level: int = 0, number: str = ""):
        self.kind = kind
        self.level = level
        self.number = number
        self.runs: list[tuple[str, frozenset]] = []

    def add(self, text: str, styles: frozenset = frozenset()):
        if not text:
            return
        # Usage labels (口 / 俚 / 英 / 美 / 律) sit back to back in the books
        # ("<span class=gg>ducks</span><span class=ge>英</span>"): keep them apart.
        if self.runs and "lab" in styles and "lab" in self.runs[-1][1]:
            text = " " + text.lstrip()
        if self.runs and self.runs[-1][1] == styles:
            self.runs[-1] = (self.runs[-1][0] + text, styles)
        else:
            self.runs.append((text, styles))

    def text(self) -> str:
        return "".join(text for text, _ in self.runs)


class _Emitter:
    """Collects blocks; text outside any block becomes a plain ``text`` block."""

    def __init__(self):
        self.blocks: list[_Block] = []
        self.cur: _Block | None = None

    def start(self, kind: str, level: int = 0, number: str = "") -> _Block:
        self.cur = _Block(kind, level, number)
        self.blocks.append(self.cur)
        return self.cur

    def break_block(self):
        self.cur = None

    def add(self, text: str, styles: frozenset = frozenset()):
        text = _norm_space(text)
        if not text:
            return
        if not text.strip():
            if self.cur is not None and self.cur.runs:
                self.cur.add(text, styles)
            return
        if self.cur is None:
            self.start("text")
        self.cur.add(text, styles)


class _State:
    def __init__(self, headword: str):
        self.headword = headword or ""
        self.number = ""
        self.hw_seen = False

    def pop_number(self) -> str:
        number, self.number = self.number.strip(" ."), ""
        return number


# Classes of the two books that carry meaning in the popup's rendering.
_INLINE_BOLD = {"l", "hw"}
_INLINE_ITALIC = {"i", "collo"}
_INLINE_IPA = {"pr", "Yinbiao"}
_INLINE_LABEL = {"sj", "reg", "ge"}
# Grammar notes ("不定冠词", "用作单") read as gray asides, not as usage labels.
_INLINE_DIM = {"gg"}
# Children of a definition that stand on their own block instead of running inline.
_NESTED_BLOCKS = {"eg", "se2", "se1", "phrase", "derivative", "subentryblock"}


def _inline_styles(tag: str, cls: set, styles: frozenset) -> frozenset:
    out = set(styles)
    if tag in {"b", "strong"} or cls & _INLINE_BOLD:
        out.add("b")
    if tag in {"i", "em"} or cls & _INLINE_ITALIC:
        out.add("i")
    if cls & _INLINE_IPA:
        out.add("ipa")
    if "pos" in cls:
        out.add("pos")
    if cls & _INLINE_LABEL:
        out.add("lab")
    if cls & _INLINE_DIM:
        out.add("dim")
    if "ex" in cls:                       # English example: italic and gray
        out |= {"i", "dim"}
    return frozenset(out)


def _walk_children(node, em: _Emitter, level: int, styles: frozenset, state: _State):
    for child in node.children:
        if isinstance(child, str):
            em.add(child, styles)
        else:
            _element(child, em, level, styles, state)


def _head_parts(node) -> list[tuple[str, str]]:
    """(hw | pr | name | text, value) of a ``div.hg`` headword block, in book order."""
    parts: list[tuple[str, str]] = []

    def rec(current):
        for child in current.children:
            if isinstance(child, str):
                value = _norm_space(child).strip()
                if value:
                    parts.append(("text", value))
                continue
            if child.tag in _DROP_TAGS:
                continue
            cls = _classes(child)
            if "syllabified" in cls:
                continue
            if "hw" in cls:
                parts.append(("hw", _text_of(child)))
            elif "pr" in cls:
                parts.append(("pr", _text_of(child)))
            elif "name" in cls:
                value = _text_of(child, skip=("syllabified", "pr"))
                if value:
                    parts.append(("name", value))
                for ipa in _texts_of(child, "pr"):
                    parts.append(("pr", ipa))
            else:
                rec(child)

    rec(node)
    return [(kind, value) for kind, value in parts if value]


def _emit_head(node, em: _Emitter, level: int, styles: frozenset):
    parts = _head_parts(node)
    if not parts:
        text = _text_of(node)
        if not text:
            return
        em.start("head", level)
        em.add(text, styles | {"b"})
        return
    em.start("head", level)
    for index, (kind, value) in enumerate(parts):
        if index:
            em.add(" ")            # the gap between the parts carries no style
        if kind == "hw":
            em.add(value, styles | {"b"})
        elif kind == "pr":
            em.add(_with_slashes(value), styles | {"ipa"})
        else:
            em.add(value, styles)


def _emit_pos(node, em: _Emitter, level: int, styles: frozenset):
    text = _text_of(node)
    if not text:
        return
    em.start("pos", level)
    em.add(text, styles | {"pos"})


def _emit_inline_block(node, em: _Emitter, level: int, styles: frozenset, state: _State,
                       kind: str, number: str = "", nested_level: int | None = None,
                       label: bool = False):
    """A block whose own text is inline, with nested blocks (examples, sub-senses) inside it.

    Text that follows a nested block stays in that block: 英汉大词典 closes the ``div.eg``
    before the translation of a few dozen entries (``…</span></div>该案延至4月14日审理。``),
    so the trailing text is the translation of the example it follows.
    """
    parent = em.start(kind, level, number)
    child_level = level + 1 if nested_level is None else nested_level
    for child in node.children:
        if isinstance(child, str):
            em.add(child, styles)
            continue
        nested = bool(_classes(child) & _NESTED_BLOCKS)
        if not nested and em.cur is not parent:
            em.cur = parent                # an inline element resumes the parent's text
        _element(child, em, child_level if nested else level, styles, state)
    if label:
        _bold_leading_label(parent)
    return parent


def _emit_derivative(node, em: _Emitter, level: int, styles: frozenset, state: _State):
    em.start("deriv", level)
    for child in node.children:
        if isinstance(child, str):
            em.add(child, styles)
        elif _classes(child) & {"posg"}:
            text = _text_of(child)
            if text:
                em.add(" ")
                em.add(text, styles | {"pos"})
        else:
            _element(child, em, level, styles, state)


def _bold_leading_label(block: _Block | None):
    """``词根词缀： con- + -tribut- + -ion`` → the label is set in bold, the rest stays."""
    if block is None or not block.runs:
        return
    text, styles = block.runs[0]
    match = _LABEL_HEAD.match(text)
    if not match:
        return
    rest = text[match.end():]
    runs = [(text[:match.end()].lstrip(), styles | {"b"})]
    if rest:
        runs.append((rest, styles))
    block.runs = runs + list(block.runs[1:])


def _strip_headword(text: str, headword: str) -> str:
    """优词 opens every sense with ``posthumous：死后``; the word is already on screen.

    A parenthetical gloss the book puts between the word and the colon is kept
    (``abacus（算盘）：用于算数的沙板`` → ``（算盘）用于算数的沙板``).
    """
    if not headword:
        return text
    pattern = re.compile(
        rf"^\s*{re.escape(headword)}\s*(?P<note>[（(][^）)]*[）)])?\s*[：:]?\s*", re.IGNORECASE)
    match = pattern.match(text)
    if not match or not text[match.end():].strip():
        return text
    return (match.group("note") or "") + text[match.end():]


def _element(node: _Node, em: _Emitter, level: int, styles: frozenset, state: _State):
    tag, cls = node.tag, _classes(node)
    if tag in _DROP_TAGS or node.attrs.get("id") == "topAnchor":
        return
    if "syllabified" in cls:
        return                          # the same headword again, with syllable dots
    if tag == "br":
        em.break_block()
        return
    if tag == "a":
        href = (node.attrs.get("href") or "").strip()
        if href.startswith("#") or _NAV_NOISE.fullmatch(_text_of(node)):
            return                      # in-page jump link (n.| a.| 回到顶部)
        _walk_children(node, em, level, styles, state)
        return
    if tag == "font":
        # 优词 opens every record with the headword in a big <font>.
        text = _text_of(node)
        if text and not state.hw_seen:
            state.hw_seen = True
            em.start("head", level)
            em.add(text, styles | {"b"})
        elif text:
            em.add(text, styles)
        return
    if "hg" in cls:
        state.hw_seen = True
        _emit_head(node, em, level, styles)
        return
    if "posg" in cls:
        _emit_pos(node, em, level, styles)
        return
    if "shorthead" in cls:              # 优词: "<span class=number>1</span>…：释义"
        em.start("sense", level, state.pop_number())
        em.add(_strip_headword(_text_of(node), state.headword), styles)
        return
    if "explanation" in cls:            # 优词: the etymology paragraph
        _emit_inline_block(node, em, level, styles, state, "etym", label=True, nested_level=level)
        return
    if cls & {"number", "num"}:
        text = _text_of(node)
        # The books put the number inside the block half of the time
        # (<span class="table"><span class="num">1.</span>…</span>): it still belongs to the
        # block that has just been opened, not to the next one.
        if em.cur is not None and not em.cur.runs and not em.cur.number and \
                em.cur.kind in {"sense", "text"}:
            em.cur.number = text.strip(" .")
        else:
            state.number = text
        return
    if "derivative" in cls:
        _emit_derivative(node, em, level, styles, state)
        return
    if "phrase" in cls:
        _emit_inline_block(node, em, level, styles, state, "phrase")
        return
    if "se2" in cls:
        _emit_inline_block(node, em, level, styles, state, "sense", state.pop_number())
        return
    if "eg" in cls:
        em.start("eg", level)
        _walk_children(node, em, level, styles, state)
        return
    if "etym" in cls:
        _emit_inline_block(node, em, level, styles, state, "etym", label=True, nested_level=level)
        return
    if "note" in cls:
        _emit_inline_block(node, em, level, styles, state, "note", label=True, nested_level=level)
        return
    if "table" in cls:                  # span.table: a numbered line of a few odd records
        _emit_inline_block(node, em, level, styles, state, "sense", state.pop_number(),
                           nested_level=level)
        return
    if tag in {"tr", "table", "tbody", "thead", "ul", "ol", "dl", "p", "blockquote"}:
        em.break_block()                # tables and lists degrade to plain lines
    _walk_children(node, em, level, _inline_styles(tag, cls, styles), state)


def _trim_runs(runs: list[tuple[str, frozenset]]) -> list[tuple[str, frozenset]]:
    out = [[text, styles] for text, styles in runs if text]
    while out and not out[0][0].strip():
        out.pop(0)
    while out and not out[-1][0].strip():
        out.pop()
    if not out:
        return []
    out[0][0] = out[0][0].lstrip()
    out[-1][0] = out[-1][0].rstrip()
    return [(text, styles) for text, styles in out if text]


def _escape(text: str) -> str:
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def _run_markup(text: str, styles: frozenset) -> str:
    opener, closer = "", ""
    if "b" in styles:
        opener += "<b>"
        closer = "</b>" + closer
    if "i" in styles:
        opener += "<i>"
        closer = "</i>" + closer
    for cls in ("pos", "ipa", "lab", "dim"):
        if cls in styles:
            opener += f'<span class="{cls}">'
            closer = "</span>" + closer
    return f"{opener}{_escape(text)}{closer}"


def blocks_to_markup(blocks: Iterable[_Block]) -> str:
    """Serialise blocks into the canonical markup the C++ reader parses."""
    lines = []
    for block in blocks:
        runs = _trim_runs(block.runs)
        if not runs:
            continue
        attrs = f' class="{block.kind}"'
        if block.level:
            attrs += f' lv="{min(block.level, 3)}"'
        number = f'<span class="num">{_escape(block.number)}</span>' if block.number else ""
        body = "".join(_run_markup(text, styles) for text, styles in runs)
        lines.append(f"<div{attrs}>{number}{body}</div>")
    return "\n".join(lines)


def parse_blocks(html: str, headword: str = "") -> list[_Block]:
    """Split one MDX record into the blocks the popup draws. Never raises, never drops text."""
    if not html:
        return []
    builder = _TreeBuilder()
    try:
        builder.feed(html.replace("\r\n", "\n").replace("\r", "\n"))
        builder.close()
    except Exception:
        return []
    em = _Emitter()
    _walk_children(builder.root, em, 0, frozenset(), _State(headword))
    return [block for block in em.blocks if block.text().strip()]


def _truncate_block(block: _Block, room: int):
    kept: list[tuple[str, frozenset]] = []
    for text, styles in block.runs:
        if room <= 0:
            break
        kept.append((text[:room], styles))
        room -= len(text)
    block.runs = _trim_runs(kept)


def limit_blocks(blocks: list[_Block], max_chars: int) -> list[_Block]:
    """Hard cap on the visible characters of one entry (a few 英汉大词典 entries run past 20k).

    The cut lands on a block boundary so no markup is left open, and the reader is told that
    the entry continues.
    """
    if max_chars <= 0:
        return blocks
    out: list[_Block] = []
    used = 0
    for block in blocks:
        size = len(block.text().strip())
        if used + size <= max_chars:
            out.append(block)
            used += size
            continue
        room = max_chars - used
        if room > 0:
            _truncate_block(block, room)
            if block.text().strip():
                out.append(block)
        note = _Block("note")
        note.add("…（本词条过长，已截断）")
        out.append(note)
        return out
    return out


# --------------------------------------------------------------------------------------
# MDict (MDX 2.0) reader
# --------------------------------------------------------------------------------------
class MDictError(RuntimeError):
    pass


class MdxHeader(NamedTuple):
    header_size: int
    attributes: dict[str, str]
    num_key_blocks: int
    num_entries: int
    key_block_info_decomp: int
    key_block_info_comp: int
    key_block_total: int

    @property
    def engine_version(self) -> str:
        return self.attributes.get("GeneratedByEngineVersion", "")

    @property
    def encoding(self) -> str:
        return self.attributes.get("Encoding", "UTF-8") or "UTF-8"

    @property
    def title(self) -> str:
        return self.attributes.get("Title", "")


def _attr(text: str, name: str) -> str:
    match = re.search(rf'{name}\s*=\s*"([^"]*)"', text)
    return unescape(match.group(1)) if match else ""


def parse_header(blob: bytes) -> MdxHeader:
    """Parse the UTF-16LE ``<Dictionary .../>`` header plus the five counts after it."""
    if len(blob) < 48:
        raise MDictError("file too short to be an MDX book")
    header_size = struct.unpack(">I", blob[:4])[0]
    if header_size < 16 or header_size > len(blob):
        raise MDictError(f"implausible header size {header_size}")
    raw = blob[4:header_size + 4]
    text = raw.decode("utf-16-le", errors="replace").split("\x00")[0]
    if "<Dictionary" not in text:
        raise MDictError("missing <Dictionary header (not an MDX 2.0 book)")
    attributes = {}
    for name in ("GeneratedByEngineVersion", "RequiredEngineVersion", "Format", "KeyCaseSensitive",
                 "StripKey", "Encrypted", "Encoding", "Title", "Compact", "Compat", "DataSourceFormat"):
        attributes[name] = _attr(text, name)
    nums = struct.unpack(">QQQQQ", blob[header_size + 8:header_size + 48])
    return MdxHeader(header_size, attributes, nums[0], nums[1], nums[2], nums[3], nums[4])


def _inflate(stream: bytes) -> bytes:
    return zlib.decompress(stream)


class MdxReader:
    """Random access reader for MDX 2.0 books (zlib blocks).

    Layout, as measured on the books Eudic ships (see docs/dictionary-format.md):

        uint32    header size
        utf-16le  <Dictionary .../> header, padded to 4 bytes
        uint32    adler32 of the header
        uint64 x5 num_key_blocks, num_entries, key_block_info_decomp_size,
                  key_block_info_comp_size, key_blocks_total_size
        bytes     key_block_info   (compressed block, not read here)
        bytes     key blocks       (num_key_blocks compressed blocks: 4-byte type +
                                    4-byte adler32 + stream; entries are
                                    uint64 record offset + key text + NUL)
        uint64 x4 num_record_blocks, num_entries, record_block_info_size,
                  record_blocks_total_size
        bytes     record_block_info (plain: per block uint64 comp, uint64 decomp)
        bytes     record blocks     (same 8-byte header per block)

    The key_block_info section is skipped on purpose: every key block is self describing and
    holds the record offsets, which is all a lookup index needs.
    """

    def __init__(self, path: str):
        self.path = path
        self._file = open(path, "rb")
        self._size = os.path.getsize(path)
        try:
            head = self._file.read(4096)
            self.header = parse_header(head)
            if not self.header.engine_version.startswith("2."):
                raise MDictError(
                    f"unsupported MDX engine version {self.header.engine_version!r} (need 2.x)")
            self._encoding = "utf-8" if "utf" in self.header.encoding.lower() else self.header.encoding
            self._keys, self._key_offsets, self._record_start, self._record_info = self._read_index()
        except Exception:
            self._file.close()          # a half-open book must not hold the file (Windows)
            raise

    # -- low level ---------------------------------------------------------------
    def _read_block(self, pos: int) -> tuple[bytes, int]:
        self._file.seek(pos)
        head = self._file.read(8)
        if len(head) < 8:
            raise MDictError("truncated block header")
        kind, adler = struct.unpack("<II", head)
        if kind != 2:
            raise MDictError(f"unsupported block compression type {kind} at {pos}")
        inflater = zlib.decompressobj()
        out = bytearray()
        read = 0
        while True:
            chunk = self._file.read(262144)
            if not chunk:
                raise MDictError("unexpected end of file inside a block")
            read += len(chunk)
            out += inflater.decompress(chunk)
            if inflater.eof:
                consumed = read - len(inflater.unused_data)
                return bytes(out), 8 + consumed

    # -- sections ---------------------------------------------------------------
    def _read_index(self) -> tuple[list[str], list[int], int, list[tuple[int, int]]]:
        h = self.header
        pos = h.header_size + 8 + 40 + h.key_block_info_comp + 4
        keys: list[str] = []
        offsets: list[int] = []
        for _ in range(h.num_key_blocks):
            data, used = self._read_block(pos)
            pos += used
            pos_local = 0
            while pos_local + 8 <= len(data):
                offset = struct.unpack(">Q", data[pos_local:pos_local + 8])[0]
                end = data.find(b"\x00", pos_local + 8)
                if end < 0:
                    break
                keys.append(data[pos_local + 8:end].decode(self._encoding, "replace"))
                offsets.append(offset)
                pos_local = end + 1
        if len(keys) != h.num_entries:
            raise MDictError(
                f"key count mismatch: read {len(keys)} of {h.num_entries}")
        self._file.seek(pos)
        num_blocks, num_entries, info_size, total = struct.unpack(">QQQQ", self._file.read(32))
        if num_entries != h.num_entries:
            raise MDictError("record entry count does not match the key count")
        info = self._file.read(info_size)
        pairs = [struct.unpack(">QQ", info[i:i + 16]) for i in range(0, info_size - 15, 16)]
        if len(pairs) != num_blocks:
            raise MDictError(f"record block info lists {len(pairs)} of {num_blocks} blocks")
        record_start = pos + 32 + info_size
        if record_start + total != self._size:
            raise MDictError(
                f"record section ends at {record_start + total}, file is {self._size} bytes")
        self._record_bytes = sum(decomp for _comp, decomp in pairs)
        return keys, offsets, record_start, pairs

    # -- public API -------------------------------------------------------------
    def _iter_record_blocks(self) -> Iterator[tuple[int, bytes]]:
        """Decompress the record blocks one at a time (``英汉大词典`` decompresses to
        ~170 MB, so they are never all held at once)."""
        pos = self._record_start
        base = 0
        for comp, decomp in self._record_info:
            data, used = self._read_block(pos)
            if len(data) != decomp:
                raise MDictError("record block size mismatch")
            if used != comp:
                raise MDictError("record block length mismatch")
            yield base, data
            base += len(data)
            pos += comp

    def entries(self) -> Iterator[tuple[str, str]]:
        """Yield ``(headword, record body)`` for every entry, in book order."""
        keys, offsets = self._keys, self._key_offsets
        n = len(keys)
        blocks = self._iter_record_blocks()
        window: list[tuple[int, bytes]] = []
        exhausted = False

        def add_block() -> bool:
            nonlocal exhausted
            if exhausted:
                return False
            try:
                window.append(next(blocks))
                return True
            except StopIteration:
                exhausted = True
                return False

        add_block()
        for i, key in enumerate(keys):
            start = offsets[i]
            end = offsets[i + 1] if i + 1 < n else self._record_bytes
            while not exhausted and window[-1][0] + len(window[-1][1]) < end:
                add_block()
            parts = []
            for base, data in window:
                lo, hi = max(start, base), min(end, base + len(data))
                if lo < hi:
                    parts.append(data[lo - base:hi - base])
            record = b"".join(parts).decode(self._encoding, "replace")
            # A record is "<body html>\0": the headword itself lives in the key block, so the
            # body is everything before the terminator.
            body = record.split("\x00", 1)[0]
            yield key, body
            while len(window) > 1 and window[0][0] + len(window[0][1]) <= start:
                window.pop(0)

    def close(self) -> None:
        self._file.close()

    def __enter__(self) -> "MdxReader":
        return self

    def __exit__(self, *exc) -> None:
        self.close()


# --------------------------------------------------------------------------------------
# Book discovery + import
# --------------------------------------------------------------------------------------
def default_eudic_dict_dir() -> str:
    appdata = os.environ.get("APPDATA") or os.path.expanduser("~")
    return os.path.join(appdata, "Francochinois", "eudic", "Dicts")


def default_out_path() -> str:
    appdata = os.environ.get("APPDATA") or os.path.expanduser("~")
    return os.path.join(appdata, "ReadingAssistant", "eudic-dicts.db")


def find_books(dict_dir: str | None = None) -> dict[str, str]:
    """Locate the two books by file name under the Eudic ``Dicts`` folder."""
    root = dict_dir or default_eudic_dict_dir()
    found: dict[str, str] = {}
    if not os.path.isdir(root):
        return found
    for dirpath, _dirnames, filenames in os.walk(root):
        for name in sorted(filenames):
            if not name.lower().endswith(".mdx"):
                continue
            for source, needles in BOOK_MATCHERS.items():
                if source in found:
                    continue
                if any(needle in name for needle in needles):
                    found[source] = os.path.join(dirpath, name)
        if len(found) == len(SOURCES):
            break
    return found


def book_body(html: str, headword: str, max_chars: int) -> str:
    """The rich text body of one record (schema 2), capped at ``max_chars`` visible chars.

    A record with no recognisable structure falls back to the plain text html_to_text()
    produces, one ``text`` block per line: no entry is ever dropped, and a plain body keeps
    its line breaks.
    """
    blocks = parse_blocks(html, headword)
    if not blocks or all(block.kind == "text" for block in blocks):
        blocks = []
        for line in html_to_text(html).split("\n"):
            block = _Block("text")
            block.add(line)
            blocks.append(block)
    return blocks_to_markup(limit_blocks(blocks, max_chars))


SCHEMA = """
DROP TABLE IF EXISTS entries;
DROP TABLE IF EXISTS meta;
PRAGMA journal_mode = OFF;
PRAGMA synchronous = OFF;
CREATE TABLE entries (
    source   TEXT NOT NULL,          -- 'etymology' | 'comprehensive'
    title    TEXT NOT NULL,          -- book name as the user knows it
    headword TEXT NOT NULL,          -- as printed in the book
    norm     TEXT NOT NULL,          -- normalize_headword(headword)
    ipa      TEXT NOT NULL DEFAULT '',
    body     TEXT NOT NULL
);
CREATE INDEX entries_lookup ON entries(norm, source);
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""

MAX_BODY_CHARS = {ETYMOLOGY: 1200, COMPREHENSIVE: 2600}


def import_book(reader: MdxReader, source: str, title: str, max_chars: int) -> list[tuple]:
    rows = []
    for headword, html in reader.entries():
        body = book_body(html, headword, max_chars)
        if not body:
            continue
        rows.append((source, title, headword, normalize_headword(headword),
                     extract_ipa(html), body))
    return rows


def build_index(out_path: str, books: dict[str, str], quiet: bool = False) -> dict[str, int]:
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    if os.path.exists(out_path):
        os.remove(out_path)
    con = sqlite3.connect(out_path)
    con.executescript(SCHEMA)
    counts: dict[str, int] = {}
    for source in SOURCES:
        path = books.get(source)
        if not path:
            if not quiet:
                print(f"  {source}: not found, skipped")
            continue
        started = time.time()
        with MdxReader(path) as reader:
            # The book's own <Dictionary Title="..."> is a placeholder in some builds
            # ("Title (No HTML code allowed)"), so the fixed Chinese name is what the popup shows.
            title = title_of(source, path)
            header_title = reader.header.title
            rows = import_book(reader, source, title, MAX_BODY_CHARS[source])
        con.executemany(
            "INSERT OR REPLACE INTO entries (source, title, headword, norm, ipa, body) "
            "VALUES (?, ?, ?, ?, ?, ?)", rows)
        counts[source] = len(rows)
        con.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)",
                    (f"source.{source}", os.path.basename(path)))
        con.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)", (f"title.{source}", title))
        con.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)",
                    (f"header_title.{source}", header_title))
        con.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)",
                    (f"entries.{source}", str(len(rows))))
        if not quiet:
            print(f"  {source}: {len(rows)} entries from {os.path.basename(path)} "
                  f"({os.path.getsize(path) / 1e6:.1f} MB) in {time.time() - started:.1f}s")
    con.execute("INSERT OR REPLACE INTO meta VALUES ('schema', ?)", (SCHEMA_VERSION,))
    con.execute("INSERT OR REPLACE INTO meta VALUES ('imported', ?)",
                (time.strftime("%Y-%m-%d %H:%M:%S"),))
    con.commit()
    con.execute("VACUUM")
    con.commit()
    con.close()
    return counts


def title_of(source: str, path: str) -> str:
    return {"etymology": "优词英语词源词典", "comprehensive": "英汉大词典（第2版）"}.get(
        source, os.path.basename(path))


SAMPLE_WORDS = ("contribution", "granted", "trying", "duck", "Grundrisse")


def verify(out_path: str, words: Iterable[str] = SAMPLE_WORDS) -> int:
    # A Windows console is not always UTF-8: never crash on a Chinese book title.
    if hasattr(sys.stdout, "reconfigure"):
        try:
            sys.stdout.reconfigure(errors="replace")
        except (ValueError, OSError):
            pass
    con = sqlite3.connect(out_path)
    print(f"index: {out_path} ({os.path.getsize(out_path) / 1e6:.1f} MB)")
    schema = con.execute("SELECT value FROM meta WHERE key = 'schema'").fetchone()
    print(f"schema: {schema[0] if schema else '?'}")
    for source, title, count in con.execute(
            "SELECT source, title, COUNT(*) FROM entries GROUP BY source, title ORDER BY source"):
        print(f"  {source:14s} {title}  {count} entries")
    for word in words:
        candidates = lookup_candidates(word)
        found: dict[str, tuple] = {}
        for candidate in candidates:
            for source, title, headword, ipa, body in con.execute(
                    "SELECT source, title, headword, ipa, body FROM entries "
                    "WHERE norm = ? ORDER BY (headword = ?) DESC, length(body) DESC",
                    (candidate, word)):
                found.setdefault(source, (source, title, headword, ipa, body))
            if len(found) == len(SOURCES):
                break
        print(f"\n=== {word} (keys tried: {', '.join(candidates)}) -> {len(found)} book(s)")
        for source in sorted(found):
            _source, title, headword, ipa, body = found[source]
            lines = body.splitlines()
            print(f"  [{source}] {title} · {headword}  ipa={ipa or '-'}")
            print(f"    {len(body)} chars of markup, {len(lines)} block(s)")
            for line in lines[:8]:
                print(f"      {line[:150]}")
    con.close()
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build the 欧路词典 index for ReadingAssistant")
    parser.add_argument("--dict-dir", default=None, help="Eudic Dicts folder (default: %%APPDATA%%\\Francochinois\\eudic\\Dicts)")
    parser.add_argument("--out", default=None, help="output SQLite file (default: %%APPDATA%%\\ReadingAssistant\\eudic-dicts.db)")
    parser.add_argument("--mdx", action="append", default=[], metavar="SOURCE=PATH",
                        help="explicit book path, e.g. --mdx etymology=D:\\x\\优词英语词源词典.mdx")
    parser.add_argument("--verify", nargs="*", metavar="WORD", default=None,
                        help="after the import print sample lookups (default words when empty)")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args(argv)

    books = find_books(args.dict_dir)
    for item in args.mdx:
        if "=" not in item:
            parser.error(f"--mdx expects SOURCE=PATH, got {item!r}")
        source, path = item.split("=", 1)
        if source not in SOURCES:
            parser.error(f"unknown source {source!r}; known: {', '.join(SOURCES)}")
        books[source] = path
    if not books:
        print("no MDX book found. Point --dict-dir at the Eudic Dicts folder or pass --mdx.",
              file=sys.stderr)
        return 2
    out_path = args.out or default_out_path()
    if not args.quiet:
        print(f"importing into {out_path}")
    counts = build_index(out_path, books, quiet=args.quiet)
    if not args.quiet:
        print(f"done: {counts}")
    if args.verify is not None:
        words = args.verify or list(SAMPLE_WORDS)
        return verify(out_path, words)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
