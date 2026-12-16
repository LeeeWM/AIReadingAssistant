#!/usr/bin/env python3
"""Import the two 欧路词典 (Eudic) MDict books this app shows as its second row.

Reads
    %APPDATA%\\Francochinois\\eudic\\Dicts\\<hash>\\优词英语词源词典.mdx   (词源)
    %APPDATA%\\Francochinois\\eudic\\Dicts\\<hash>\\英汉大词典（第2版）.mdx  (综合)
and writes a small SQLite index to
    %APPDATA%\\ReadingAssistant\\eudic-dicts.db

The MDX files stay where the user installed them; only plain-text bodies, the IPA of the
headword and the book name are copied into the index, so the index can be deleted and
rebuilt at any time. Nothing from the books is ever written into this repository.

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
    """Plain text of one record.

    优词 repeats the headword on its own <font> line at the top of every record; the popup
    already prints the word in its title row, so that one line goes.
    """
    lines = html_to_text(html).split("\n")
    if lines and lines[0].strip().lower() == headword.strip().lower():
        lines = lines[1:]
    return limit_text("\n".join(lines).strip(), max_chars)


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
    con.execute("INSERT OR REPLACE INTO meta VALUES ('schema', '1')")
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
    con = sqlite3.connect(out_path)
    print(f"index: {out_path} ({os.path.getsize(out_path) / 1e6:.1f} MB)")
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
            first = body.splitlines()[0] if body else ""
            print(f"  [{source}] {title} · {headword}  ipa={ipa or '-'}")
            print(f"    {len(body)} chars | {first[:110]}")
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
