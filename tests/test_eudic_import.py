"""Tests for tools/import_eudic_dicts.py (欧路词典 MDX → SQLite index).

Everything here is synthetic: the MDX files are built on the fly in a temporary directory, so
no real dictionary text is ever needed, read or committed.
"""

import os
import sqlite3
import struct
import sys
import tempfile
import unittest
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import import_eudic_dicts as imp  # noqa: E402

# --------------------------------------------------------------------------------------
# A minimal MDX 2.0 writer, mirroring the layout the reader implements
# --------------------------------------------------------------------------------------
def _block(payload: bytes) -> bytes:
    """Compressed block: 4-byte type (2 = zlib) + 4-byte adler32 + stream."""
    return struct.pack("<II", 2, zlib.adler32(payload) & 0xFFFFFFFF) + zlib.compress(payload)


def build_mdx(path: str, entries: list[tuple[str, str]], title: str = "Test Book") -> None:
    """Write a tiny MDX 2.0 book with one key block and one record block."""
    header = ('<Dictionary GeneratedByEngineVersion="2.0" RequiredEngineVersion="2.0" '
              'Format="Html" KeyCaseSensitive="No" StripKey="Yes" Encrypted="2" '
              f'Encoding="UTF-8" Title="{title}"/>').encode("utf-16-le") + b"\x00\x00"
    header_size = 4 + len(header)
    records = b""
    key_block = b""
    for key, body in entries:
        key_block += struct.pack(">Q", len(records)) + key.encode("utf-8") + b"\x00"
        records += body.encode("utf-8") + b"\x00"
    key_blocks = _block(key_block)
    record_block = _block(records)
    numbers = struct.pack(">QQQQQ", 1, len(entries), 0, 0, len(key_blocks))
    record_header = struct.pack(">QQQQ", 1, len(entries), 16, len(record_block))
    record_info = struct.pack(">QQ", len(record_block), len(records))
    with open(path, "wb") as f:
        f.write(struct.pack(">I", header_size))
        f.write(header)
        # The real books pad the header to a 4-byte boundary and store an adler32 right after
        # it; the reader skips both, so the numbers always start at header_size + 8.
        f.write(b"\x00\x00\x00\x00")
        f.write(struct.pack("<I", zlib.adler32(header) & 0xFFFFFFFF))
        f.write(numbers)
        f.write(b"\x00\x00\x00\x00")          # the 4 bytes the key block info block carries
        f.write(key_blocks)
        f.write(record_header)
        f.write(record_info)
        f.write(record_block)


class NormalizeHeadwordTest(unittest.TestCase):
    def test_lowercases_and_strips_punctuation(self):
        self.assertEqual(imp.normalize_headword("Contribution"), "contribution")
        self.assertEqual(imp.normalize_headword("  Take for Granted. "), "takeforgranted")
        self.assertEqual(imp.normalize_headword("grant-aided"), "grantaided")
        self.assertEqual(imp.normalize_headword("O'Brien"), "obrien")
        self.assertEqual(imp.normalize_headword("Grundrisse"), "grundrisse")
        self.assertEqual(imp.normalize_headword("duck(s)"), "ducks")

    def test_keeps_non_ascii_and_is_empty_safe(self):
        self.assertEqual(imp.normalize_headword("café"), "café")
        self.assertEqual(imp.normalize_headword("鸡蛋"), "鸡蛋")
        self.assertEqual(imp.normalize_headword(""), "")
        self.assertEqual(imp.normalize_headword("  .-  "), "")


class LookupCandidatesTest(unittest.TestCase):
    def test_inflections_are_tried_after_the_word_itself(self):
        self.assertEqual(imp.lookup_candidates("duck"), ["duck"])
        self.assertIn("grant", imp.lookup_candidates("granted"))
        self.assertEqual(imp.lookup_candidates("granted")[0], "granted")
        self.assertIn("try", imp.lookup_candidates("trying"))
        self.assertIn("duck", imp.lookup_candidates("ducks"))
        self.assertIn("try", imp.lookup_candidates("tries"))
        self.assertIn("carry", imp.lookup_candidates("carried"))
        self.assertIn("quick", imp.lookup_candidates("quickly"))
        self.assertEqual(imp.lookup_candidates(""), [])
        # No duplicate candidates, whatever the word looks like.
        for word in ("granted", "trying", "ducks", "quickly", "", "s"):
            keys = imp.lookup_candidates(word)
            self.assertEqual(len(keys), len(set(keys)))


class HtmlToTextTest(unittest.TestCase):
    def test_drops_noise_and_keeps_structure(self):
        html = (
            '<link rel="stylesheet" href="ecd.css" />'
            '<a href="#topAnchor">回到顶部</a><a href="#n.">n.|</a><a href="#a.">a.|</a>'
            '<div class="e"><div class="hg"><span class="hw" syllabified="duck">duck'
            '<span class="syllabified">duck</span></span><span class="pr">d&#65290;k</span></div>'
            '<div class="sg"><div class="se1"><div class="posg"><span class="pos">n.</span></div>'
            '<div class="se2"><span class="df">鸭子 &amp; 鸭肉</span>'
            '<div class="eg"><span class="ex">a duck</span>一只鸭</div></div></div></div></div>'
            '<script>var x = 1;</script><style>.a{color:red}</style>'
        )
        text = imp.html_to_text(html)
        self.assertNotIn("href", text)
        self.assertNotIn("syllabified", text)
        self.assertNotIn("回到顶部", text)
        self.assertNotIn("n.|", text)
        self.assertNotIn("duckduck", text)
        self.assertNotIn("var x", text)
        self.assertNotIn("color:red", text)
        lines = text.split("\n")
        self.assertIn("n.", lines)
        self.assertIn("鸭子 & 鸭肉", lines)          # entity decoded
        self.assertIn("a duck一只鸭", lines)         # example and its translation stay together
        self.assertTrue(all(line == line.strip() for line in lines))
        self.assertNotIn("\n\n\n", text)

    def test_empty_input(self):
        self.assertEqual(imp.html_to_text(""), "")
        self.assertEqual(imp.html_to_text("   \n  "), "")


class ExtractIpaTest(unittest.TestCase):
    def test_nested_span_keeps_the_whole_transcription(self):
        html = ('<span class="pr">ˌkɒntrɪˈbjuːʃ<span class="i">ə</span>n</span>')
        self.assertEqual(imp.extract_ipa(html), "/ˌkɒntrɪˈbjuːʃən/")

    def test_two_readings_deduplicated_and_brackets_kept(self):
        html = ('<span class="pr">ˈtraɪɪŋ</span><span class="pr">[ˈtraɪɪŋ]</span>'
                '<span class="pr">ˈtraɪɪŋ</span>')
        self.assertEqual(imp.extract_ipa(html), "/ˈtraɪɪŋ/ [ˈtraɪɪŋ]")
        self.assertEqual(imp.extract_ipa('<span class="pr">/dʌk/</span>'), "/dʌk/")

    def test_no_transcription(self):
        self.assertEqual(imp.extract_ipa("<b>duck</b>"), "")
        self.assertEqual(imp.extract_ipa(""), "")


class LimitTextTest(unittest.TestCase):
    def test_short_text_is_untouched(self):
        self.assertEqual(imp.limit_text("abc", 10), "abc")

    def test_cut_happens_on_a_line_boundary(self):
        text = "\n".join("line %d" % i for i in range(50))
        cut = imp.limit_text(text, 40)
        self.assertTrue(cut.endswith("…"))
        self.assertLessEqual(len(cut), 42)
        self.assertTrue(all(line.startswith("line ") for line in cut.split("\n")[:-1]))
        # No line is cut in half when a newline is available in the first half.
        self.assertEqual(cut.split("\n")[-2], "line 4")


class FindBooksTest(unittest.TestCase):
    def test_books_are_found_by_file_name_inside_hash_folders(self):
        with tempfile.TemporaryDirectory() as tmp:
            first = os.path.join(tmp, "A" * 40)
            second = os.path.join(tmp, "B" * 40)
            os.makedirs(first)
            os.makedirs(second)
            open(os.path.join(first, "优词英语词源词典.mdx"), "wb").close()
            open(os.path.join(first, "OALDPE.mdx"), "wb").close()
            open(os.path.join(second, "英汉大词典（第2版）.mdx"), "wb").close()
            found = imp.find_books(tmp)
            self.assertEqual(sorted(found), [imp.COMPREHENSIVE, imp.ETYMOLOGY])
            self.assertTrue(found[imp.ETYMOLOGY].endswith("优词英语词源词典.mdx"))
            self.assertTrue(found[imp.COMPREHENSIVE].endswith("英汉大词典（第2版）.mdx"))

    def test_missing_folder_and_missing_book_are_not_fatal(self):
        self.assertEqual(imp.find_books(os.path.join(ROOT, "no-such-folder")), {})
        with tempfile.TemporaryDirectory() as tmp:
            os.makedirs(os.path.join(tmp, "C" * 40))
            open(os.path.join(tmp, "C" * 40, "英汉大词典（第2版）.mdx"), "wb").close()
            found = imp.find_books(tmp)
            self.assertEqual(sorted(found), [imp.COMPREHENSIVE])


class MdxReaderTest(unittest.TestCase):
    def test_reads_entries_from_a_synthetic_book(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "book.mdx")
            build_mdx(path, [
                ("duck", '<div class="hg">duck</div><div class="se">鸭子</div>'),
                ("trying", '<span class="pr">ˈtraɪɪŋ</span><div class="se">令人心烦的</div>'),
            ], title="Synthetic Book")
            with imp.MdxReader(path) as reader:
                self.assertEqual(reader.header.num_entries, 2)
                self.assertEqual(reader.header.num_key_blocks, 1)
                self.assertEqual(reader.header.engine_version, "2.0")
                self.assertEqual(reader.header.title, "Synthetic Book")
                entries = list(reader.entries())
            self.assertEqual([key for key, _ in entries], ["duck", "trying"])
            self.assertIn("鸭子", entries[0][1])
            self.assertIn("ˈtraɪɪŋ", entries[1][1])

    def test_record_bodies_end_at_the_terminator(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "book.mdx")
            build_mdx(path, [("one", "body one")])
            with imp.MdxReader(path) as reader:
                (key, body), = list(reader.entries())
            self.assertEqual((key, body), ("one", "body one"))

    def test_rejects_a_file_that_is_not_an_mdx_book(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "broken.mdx")
            with open(path, "wb") as f:
                f.write(b"not a dictionary at all" * 8)
            with self.assertRaises(imp.MDictError):
                imp.MdxReader(path)


class BuildIndexTest(unittest.TestCase):
    def _build(self, tmp: str, out: str) -> dict:
        etym = os.path.join(tmp, "优词英语词源词典.mdx")
        comp = os.path.join(tmp, "英汉大词典（第2版）.mdx")
        build_mdx(etym, [
            ("trying", '<div class="hg">trying</div><div class="se">trying：测试词源（自造）</div>'),
        ])
        build_mdx(comp, [
            ("trying", '<div class="hg">trying</div><span class="pr">ˈtraɪɪŋ</span>'
                       '<div class="se">a.</div><div class="se">测试释义（自造）</div>'),
            ("duck", '<div class="hg">duck</div><span class="pr">dʌk</span>'
                     '<div class="se">测试释义二（自造）</div>'),
        ])
        return imp.build_index(out, {imp.ETYMOLOGY: etym, imp.COMPREHENSIVE: comp}, quiet=True)

    def test_index_rows_schema_and_lookup(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "eudic.db")
            counts = self._build(tmp, out)
            self.assertEqual(counts, {imp.ETYMOLOGY: 1, imp.COMPREHENSIVE: 2})
            con = sqlite3.connect(out)
            schema = con.execute("SELECT value FROM meta WHERE key = 'schema'").fetchone()
            self.assertEqual(schema[0], "1")
            rows = list(con.execute(
                "SELECT source, title, headword, norm, ipa, body FROM entries "
                "WHERE norm = 'trying' ORDER BY source"))
            self.assertEqual([row[0] for row in rows], [imp.COMPREHENSIVE, imp.ETYMOLOGY])
            for source, title, headword, norm, ipa, body in rows:
                self.assertEqual(headword, "trying")
                self.assertEqual(norm, "trying")
                self.assertTrue(title)
                self.assertTrue(body)
            comprehensive = rows[0]
            self.assertEqual(comprehensive[1], "英汉大词典（第2版）")
            self.assertEqual(comprehensive[4], "/ˈtraɪɪŋ/")
            self.assertIn("测试释义", comprehensive[5])
            # 词源 repeats the headword on its own line: that line is dropped, the rest stays.
            etymology = rows[1]
            self.assertEqual(etymology[1], "优词英语词源词典")
            self.assertEqual(etymology[4], "")
            self.assertTrue(etymology[5].startswith("trying：测试词源"))
            con.close()

    def test_rebuild_is_repeatable(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "eudic.db")
            self._build(tmp, out)
            size = os.path.getsize(out)
            self._build(tmp, out)                      # rewrites the same index
            self.assertEqual(os.path.getsize(out), size)
            con = sqlite3.connect(out)
            self.assertEqual(con.execute("SELECT COUNT(*) FROM entries").fetchone()[0], 3)
            con.close()


if __name__ == "__main__":
    unittest.main()
