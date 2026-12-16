#!/usr/bin/env python3
"""Builds tests/fixtures/eudic-sample.db: a tiny, entirely made-up 欧路词典 index.

The C++ tests must never depend on the books a user happens to have installed (they are
licensed commercial dictionaries and differ per machine), so this fixture carries a handful
of invented entries with the very same schema tools/import_eudic_dicts.py writes. Every line
of it is test wording, not dictionary content.

The bodies use the rich text markup of schema 2 (see the "Rich text" section of
tools/import_eudic_dicts.py): one block per line, inline runs marked with <b> / <i> /
<span class="ipa|pos|lab|dim">. A second file, eudic-legacy-schema.db, carries the very same
entries in the old schema 1 format (plain text bodies) so the reader's "rebuild the index"
degradation can be tested.

    python tools/make_eudic_fixture.py            # writes both fixtures
"""

from __future__ import annotations

import os
import re
import sqlite3
import sys

SCHEMA = """
DROP TABLE IF EXISTS entries;
DROP TABLE IF EXISTS phonetics;
DROP TABLE IF EXISTS meta;
CREATE TABLE entries (
    source   TEXT NOT NULL,
    title    TEXT NOT NULL,
    headword TEXT NOT NULL,
    norm     TEXT NOT NULL,
    ipa      TEXT NOT NULL DEFAULT '',
    body     TEXT NOT NULL
);
CREATE INDEX entries_lookup ON entries(norm, source);
CREATE TABLE phonetics (
    norm     TEXT PRIMARY KEY,
    headword TEXT NOT NULL,
    uk       TEXT NOT NULL DEFAULT '',
    us       TEXT NOT NULL DEFAULT '',
    title    TEXT NOT NULL DEFAULT ''
);
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""

# The index schema the C++ reader accepts (src/dictionary/eudic.cpp).
SCHEMA_VERSION = "2"

ETYMOLOGY = "优词英语词源词典"
COMPREHENSIVE = "英汉大词典（第2版）"


def head(word: str, ipa: str = "") -> str:
    ipa_part = f' <span class="ipa">{ipa}</span>' if ipa else ""
    return f'<div class="head"><b>{word}</b>{ipa_part}</div>'


def pos(value: str) -> str:
    return f'<div class="pos"><span class="pos">{value}</span></div>'


def sense(text: str, number: str = "", level: int = 0) -> str:
    lv = f' lv="{level}"' if level else ""
    num = f'<span class="num">{number}</span>' if number else ""
    return f'<div class="sense"{lv}>{num}{text}</div>'


def eg(english: str, translation: str, level: int = 1) -> str:
    return (f'<div class="eg" lv="{level}">'
            f'<i><span class="dim">{english}</span></i>{translation}</div>')


def etym(text: str) -> str:
    return f'<div class="etym">{text}</div>'


def phrase(text: str) -> str:
    return f'<div class="phrase"><b>{text}</b></div>'


def deriv(text: str, value: str) -> str:
    return f'<div class="deriv"><b>{text}</b> <span class="pos">{value}</span></div>'


def body(*lines: str) -> str:
    return "\n".join(lines)


# (source, title, headword, ipa, body) — invented text, only for tests.
ROWS = [
    ("etymology", ETYMOLOGY, "trying", "",
     body(head("trying"),
          sense("测试释义一（自造）", "1"),
          etym("<b>词根词缀：</b>tri-（测试前缀） + -ing（测试后缀）"))),
    ("etymology", ETYMOLOGY, "duck", "",
     body(head("duck"),
          sense("测试释义一：鸭子（自造）", "1"),
          etym("<b>词根词缀：</b>duc-（测试词根）"),
          sense("测试释义二：躲闪（自造）", "2"),
          etym("测试词源说明（自造）"))),
    ("etymology", ETYMOLOGY, "contribution", "",
     body(head("contribution"),
          sense("测试释义一：捐款（自造）", "1"),
          etym("<b>词根词缀：</b>con-（测试前缀） + -tribut-（测试词根）"))),
    ("etymology", ETYMOLOGY, "grant", "",
     body(head("grant"),
          sense("测试释义一（自造）", "1"),
          etym("<b>词源：</b>测试用词源说明（自造）"))),
    ("comprehensive", COMPREHENSIVE, "trying", "/ˈtraɪɪŋ/",
     body(head("trying", "/ˈtraɪɪŋ/"),
          pos("a."),
          sense("测试释义一：令人心烦的（自造）"),
          eg("She found the wait trying.", "她觉得等待很烦人（自造）"),
          deriv("tryingness", "n."))),
    ("comprehensive", COMPREHENSIVE, "duck", "/dʌk/",
     body(head("duck", "/dʌk/"),
          pos("n."),
          sense("测试释义一：鸭子（自造）"),
          eg("a roast duck", "一只烤鸭（自造）"),
          pos("vi."),
          sense("测试释义二：低头躲闪（自造）"),
          phrase("duck out"),
          sense("测试短语释义：溜走（自造）", "", 1))),
    ("comprehensive", COMPREHENSIVE, "Duck", "/ˈdʌk/",
     body(head("Duck", "/ˈdʌk/"),
          pos("n."),
          sense("测试释义：专有名词条目（自造）"))),
    ("comprehensive", COMPREHENSIVE, "contribution", "/ˌkɒntrɪˈbjuːʃən/",
     body(head("contribution", "/ˌkɒntrɪˈbjuːʃən/"),
          pos("n."),
          sense("测试释义一：捐款（自造）"),
          eg("a contribution of time", "投入的时间（自造）"),
          sense("（测试）第二部分：<span class=\"lab\">口</span>稿件（自造）"),
          etym("[&lt; 测试词源（自造）]"))),
    ("comprehensive", COMPREHENSIVE, "grant", "/ɡrɑːnt/",
     body(head("grant", "/ɡrɑːnt/"),
          pos("vt."),
          sense("测试释义一：授予（自造）"),
          eg("grant a request", "答应请求（自造）"),
          phrase("take for granted"),
          sense("测试短语释义：视为理所当然（自造）", "", 1),
          eg("I take it for granted.", "我认为这是理所当然的（自造）", 2))),
    ("comprehensive", COMPREHENSIVE, "take for granted", "/teɪk fə ˈɡrɑːntɪd/",
     body(head("take for granted", "/teɪk fə ˈɡrɑːntɪd/"),
          sense("测试短语条目：视为理所当然（自造）"))),
]


# (norm, headword, uk, us, title) — 英/美 音标 pairs, same invented-fixture style.
PHONETICS = [
    ("trying", "trying", "/ˈtraɪɪŋ/", "/ˈtraɪɪŋ/", "牛津高阶英汉双解词典"),
    ("duck", "duck", "/dʌk/", "/dʌk/", "牛津高阶英汉双解词典"),
    ("grant", "grant", "/ɡrɑːnt/", "/ɡrænt/", "牛津高阶英汉双解词典"),
    ("contribution", "contribution", "/ˌkɒntrɪˈbjuːʃən/", "/ˌkɑːntrɪˈbjuːʃən/",
     "牛津高阶英汉双解词典"),
    # "takeforgranted" is deliberately absent: lets a test see the fallback path.
]


def normalize_headword(text: str) -> str:
    """Same rule as tools/import_eudic_dicts.normalize_headword (kept in sync by the test)."""
    keep = []
    for ch in text:
        if "A" <= ch <= "Z":
            keep.append(chr(ord(ch) + 32))
        elif ch.isalnum() or ord(ch) > 0x7F:
            keep.append(ch)
    return "".join(keep)


def plain_of(body: str) -> str:
    """The same entry as schema 1 stored it: tags dropped, one line per block."""
    text = re.sub(r"<[^>]*>", "", body)
    text = text.replace("&lt;", "<").replace("&gt;", ">").replace("&amp;", "&")
    return "\n".join(line.strip() for line in text.split("\n") if line.strip())


def build(path: str, schema: str = SCHEMA_VERSION) -> None:
    """Write the fixture index. `schema="1"` builds the old plain-text index the reader
    refuses (tests/fixtures/eudic-legacy-schema.db): same entries, bodies without layout."""
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    if os.path.exists(path):
        os.remove(path)
    con = sqlite3.connect(path)
    con.executescript(SCHEMA)
    rows = []
    for source, title, headword, ipa, body in ROWS:
        rows.append((source, title, headword, normalize_headword(headword), ipa,
                     body if schema == SCHEMA_VERSION else plain_of(body)))
    con.executemany(
        "INSERT INTO entries (source, title, headword, norm, ipa, body) VALUES (?, ?, ?, ?, ?, ?)",
        rows)
    con.executemany(
        "INSERT INTO phonetics (norm, headword, uk, us, title) VALUES (?, ?, ?, ?, ?)",
        PHONETICS)
    con.execute("INSERT INTO meta VALUES ('schema', ?)", (schema,))
    con.execute("INSERT INTO meta VALUES ('imported', '2026-01-01 00:00:00')")
    con.execute("INSERT INTO meta VALUES ('fixture', 'synthetic test entries, not real dictionary text')")
    con.commit()
    con.close()


def main() -> int:
    here = os.path.dirname(os.path.abspath(__file__))
    fixtures = os.path.normpath(os.path.join(here, "..", "tests", "fixtures"))
    out = os.path.join(fixtures, "eudic-sample.db")
    build(out)
    print(f"wrote {out}")
    legacy = os.path.join(fixtures, "eudic-legacy-schema.db")
    build(legacy, schema="1")
    print(f"wrote {legacy}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
