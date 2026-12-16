#!/usr/bin/env python3
"""Builds tests/fixtures/eudic-sample.db: a tiny, entirely made-up 欧路词典 index.

The C++ tests must never depend on the books a user happens to have installed (they are
licensed commercial dictionaries and differ per machine), so this fixture carries a handful
of invented entries with the very same schema tools/import_eudic_dicts.py writes. Every line
of it is test wording, not dictionary content.

    python tools/make_eudic_fixture.py            # writes tests/fixtures/eudic-sample.db
"""

from __future__ import annotations

import os
import sqlite3
import sys

SCHEMA = """
DROP TABLE IF EXISTS entries;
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
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""

ETYMOLOGY = "优词英语词源词典"
COMPREHENSIVE = "英汉大词典（第2版）"

# (source, title, headword, ipa, body) — invented text, only for tests.
ROWS = [
    ("etymology", ETYMOLOGY, "trying", "",
     "trying：测试用词条（自造）\n词根词缀： tri-（测试前缀） + -ing（测试后缀）"),
    ("etymology", ETYMOLOGY, "duck", "",
     "duck：测试用词条（自造）\n词根词缀： duc-（测试词根）"),
    ("etymology", ETYMOLOGY, "contribution", "",
     "contribution：测试用词条（自造）\n词根词缀： con-（测试前缀） + -tribut-（测试词根）"),
    ("etymology", ETYMOLOGY, "grant", "",
     "grant：测试用词条（自造）\n词源： 测试用来源说明"),
    ("comprehensive", COMPREHENSIVE, "trying", "/ˈtraɪɪŋ/",
     "a.\n测试释义一：令人心烦的（自造）\n测试例句：She found the wait trying.（自造）"),
    ("comprehensive", COMPREHENSIVE, "duck", "/dʌk/",
     "n.\n测试释义一：鸭子（自造）\nvi.\n测试释义二：低头躲闪（自造）"),
    ("comprehensive", COMPREHENSIVE, "Duck", "/ˈdʌk/",
     "n.\n测试释义：专有名词条目（自造）"),
    ("comprehensive", COMPREHENSIVE, "contribution", "/ˌkɒntrɪˈbjuːʃən/",
     "n.\n测试释义一：捐款（自造）\n测试例句：a contribution of time（自造）"),
    ("comprehensive", COMPREHENSIVE, "grant", "/ɡrɑːnt/",
     "vt.\n测试释义一：授予（自造）\n测试短语：take for granted（自造）"),
    ("comprehensive", COMPREHENSIVE, "take for granted", "/teɪk fə ˈɡrɑːntɪd/",
     "测试短语条目：视为理所当然（自造）"),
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


def build(path: str) -> None:
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    if os.path.exists(path):
        os.remove(path)
    con = sqlite3.connect(path)
    con.executescript(SCHEMA)
    con.executemany(
        "INSERT INTO entries (source, title, headword, norm, ipa, body) VALUES (?, ?, ?, ?, ?, ?)",
        [(source, title, headword, normalize_headword(headword), ipa, body)
         for source, title, headword, ipa, body in ROWS])
    con.execute("INSERT INTO meta VALUES ('schema', '1')")
    con.execute("INSERT INTO meta VALUES ('imported', '2026-01-01 00:00:00')")
    con.execute("INSERT INTO meta VALUES ('fixture', 'synthetic test entries, not real dictionary text')")
    con.commit()
    con.close()


def main() -> int:
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(here, "..", "tests", "fixtures", "eudic-sample.db")
    out = os.path.normpath(out)
    build(out)
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
