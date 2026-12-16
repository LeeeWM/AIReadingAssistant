"""Tests for tools/import_eudic_dicts.py (欧路词典 MDX → SQLite index).

Everything here is synthetic: the MDX files are built on the fly in a temporary directory, so
no real dictionary text is ever needed, read or committed.
"""

import os
import re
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


class RichTextTest(unittest.TestCase):
    """Schema 2: an entry keeps the layout the book itself carries (see "Rich text" in the tool).

    The samples below mirror the two books' real markup (span.hg / span.pr / div.se2 /
    span.df / div.eg / span.ex, 优词's span.number + span.shorthead + span.explanation).
    """

    def test_comprehensive_entry_keeps_every_block(self):
        html = (
            '<link rel="stylesheet" type="text/css" href="ecd.css" />'
            '<body style="height:2000px;"><div id="topAnchor"></div>'
            '<a href="#topAnchor">回到顶部</a></body><a href="#n.">n.|</a>'
            '<div class="e" type="standard"><div class="hg">'
            '<span class="hw" syllabified="con·tri·bu·tion">contribution'
            '<span class="syllabified">con·tri·bu·tion</span></span>'
            '<span class="pr">ˌkɒntrɪˈbjuːʃ<span class="i">ə</span>n</span></div>'
            '<div class="sg"><div class="se1"><div class="posg">'
            '<span class="pos" value="n." id="n."> n. </span></div>'
            '<div class="se2"><span class="df">捐款；贡献</span>'
            '<div class="eg"><span class="ex">a contribution of money</span>对…的捐款</div>'
            '<div class="eg"><span class="ex">make a <span class="i">notable</span> one</span>作出显著贡献</div>'
            '</div><div class="se2"><span class="sj">律</span><span class="df">分担额</span></div>'
            '</div></div>'
            '<div class="subentryblock"><div class="phrase">'
            '<span class="l">lay under contribution</span>'
            '<div class="se2"><span class="df">强行征收特别税</span></div></div></div>'
            '<div class="subentryblock"><div class="derivative"><span class="lemmag1">'
            '<span class="l" syllabified="con·tri·bu·tion·al">contributional'
            '<span class="syllabified">con·tri·bu·tion·al</span></span></span>'
            '<div class="posg"><span class="pos" value="a." id="a."> a. </span></div></div></div>'
            '<div class="etym">[&lt; L <span class="i">contribuere</span>]</div></div>')
        lines = imp.book_body(html, "contribution", 4000).split("\n")
        self.assertIn('<div class="head"><b>contribution</b> '
                      '<span class="ipa">/ˌkɒntrɪˈbjuːʃən/</span></div>', lines)
        self.assertIn('<div class="pos"><span class="pos">n.</span></div>', lines)
        self.assertIn('<div class="sense">捐款；贡献</div>', lines)
        self.assertIn('<div class="eg" lv="1"><i><span class="dim">a contribution of money</span></i>'
                      '对…的捐款</div>', lines)
        self.assertIn('<div class="eg" lv="1"><i><span class="dim">make a notable one</span></i>'
                      '作出显著贡献</div>', lines)
        self.assertIn('<div class="sense"><span class="lab">律</span>分担额</div>', lines)
        self.assertIn('<div class="phrase"><b>lay under contribution</b></div>', lines)
        self.assertIn('<div class="sense" lv="1">强行征收特别税</div>', lines)
        self.assertIn('<div class="deriv"><b>contributional</b> <span class="pos">a.</span></div>',
                      lines)
        self.assertIn('<div class="etym">[&lt; L <i>contribuere</i>]</div>', lines)
        body = "\n".join(lines)
        # Reading order: the headword, then n., then the senses, the phrase, the derivative.
        self.assertLess(body.index("class=\"head\""), body.index("class=\"pos\""))
        self.assertLess(body.index("class=\"pos\""), body.index("class=\"sense\""))
        self.assertLess(body.index("class=\"phrase\""), body.index("class=\"deriv\""))
        # No css, no reading-aid links, no syllable duplicate, no raw tag left over.
        for noise in ["ecd.css", "回到顶部", "n.|", "con·tri·bu·tion", "<span class=\"hw\""]:
            self.assertNotIn(noise, body)

    def test_etymology_book_numbered_senses_and_roots(self):
        html = (
            '<link rel="stylesheet" href="ciyuan.css">\n\n<a name="_tope"> <a>\n\n'
            '<font size=+1 color=#008CF2 style="font-weight: 700;">posthumous</font>\n\n'
            '<hr style="height:0px;border-top:1px solid #008CF2;">\n\n'
            '<a name="_hke1"> </a><a style="text-decoration:none" href="entry://#_tope">\n\n'
            '<br><span class="number">&nbsp;1&nbsp;</span></a>'
            '<span class="shorthead"><a href="/ciyuan/s/posthumous">posthumous</a>：死后</span>\n\n'
            '<br><span class="explanation">来自拉丁语postumus，最后生的。</span><br>\n\n'
            '<a name="_hke2"> </a><a style="text-decoration:none" href="entry://#_tope">\n\n'
            '<br><span class="number">&nbsp;2&nbsp;</span></a>'
            '<span class="shorthead"><a href="/ciyuan/s/posthumous">posthumous</a>：遗腹的</span>\n\n'
            '<br><span class="explanation">词根词缀： post-后 + -hum-地下 + -ous形容词词尾</span><br>\n\n'
            '<br><span class="explanation">词义受 humus 影响，'
            '<span class="Yinbiao">[\'pɔstjuməs]</span> n.遗腹子</span><br>\n\n')
        lines = imp.book_body(html, "posthumous", 4000).split("\n")
        self.assertEqual(lines[0], '<div class="head"><b>posthumous</b></div>')
        self.assertIn('<div class="sense"><span class="num">1</span>死后</div>', lines)
        self.assertIn('<div class="etym">来自拉丁语postumus，最后生的。</div>', lines)
        self.assertIn('<div class="sense"><span class="num">2</span>遗腹的</div>', lines)
        # The repeated headword is dropped, the root label is set in bold, the rest stays.
        self.assertIn('<div class="etym"><b>词根词缀：</b> post-后 + -hum-地下 + -ous形容词词尾</div>',
                      lines)
        self.assertIn('<div class="etym">词义受 humus 影响，'
                      '<span class="ipa">[\'pɔstjuməs]</span> n.遗腹子</div>', lines)
        # Every <br> separated paragraph is its own block: no two explanations run together.
        self.assertEqual(len([line for line in lines if line.startswith('<div class="etym"')]), 3)

    def test_truncation_lands_on_a_block_boundary_and_says_so(self):
        html = "".join(
            f'<div class="se2"><span class="df">第{n}条释义，一条占七个字。</span></div>'
            for n in range(1, 40))
        body = imp.book_body(html, "test", 80)
        lines = body.split("\n")
        self.assertTrue(lines[-1].startswith('<div class="note">'))
        self.assertIn("已截断", lines[-1])
        visible = sum(len(imp.html_to_text(line)) for line in lines[:-1])
        self.assertLessEqual(visible, 80)
        # No half-written tag survives: every line is a complete block.
        for line in lines:
            self.assertTrue(line.startswith('<div class="') and line.endswith("</div>"), line)

    def test_unknown_and_broken_markup_keeps_the_text(self):
        html = ('<span class="hw">AB</span hw>abbr.<span class="table">'
                '<span class="num">1.</span num>一条释义</span table>'
                '<span class="table"><span class="num">2.</span num>另一条</span table>'
                '<foo>未知标签</foo><p>段落 &amp; 实体 &lt;x&gt; &#65;</p>出自<圣经>的说法')
        body = imp.book_body(html, "AB", 4000)
        text = imp.html_to_text(body)
        for needle in ["AB", "abbr.", "一条释义", "另一条", "未知标签", "段落 & 实体 <x> A", "出自<圣经>的说法"]:
            self.assertIn(needle, text)
        lines = body.split("\n")
        # The number sits inside the block in this older markup: it still numbers it.
        self.assertIn('<div class="sense"><span class="num">1</span>一条释义</div>', lines)
        self.assertEqual(len([line for line in lines if '<span class="num">2</span>' in line]), 1)
        self.assertNotIn("<foo>", body)
        self.assertNotIn("<span class=\"hw\">", body)
        # Only the canonical markup survives: no tag the reader does not know.
        residual = re.sub(r"</?(?:b|i|div)[^>]*>|<span class=\"(?:num|ipa|pos|lab|dim)\">|</span>",
                          "", body).replace("&lt;", "")
        self.assertNotIn("<", residual)

    def test_plain_text_without_markup_still_reads(self):
        body = imp.book_body("一行纯文本\n第二行", "plain", 4000)
        self.assertEqual(body.split("\n"),
                         ['<div class="text">一行纯文本</div>', '<div class="text">第二行</div>'])
        self.assertEqual(imp.book_body("", "empty", 4000), "")

    def test_nested_structure_survives_the_parse(self):
        # A definition that carries an example which is closed before its translation
        # (英汉大词典 does this in a few dozen entries) keeps the two together.
        html = ('<div class="e"><div class="sg"><div class="se1"><div class="posg">'
                '<span class="pos" value="vt."> vt. </span></div>'
                '<div class="se2"><span class="df">延期讨论</span>'
                '<div class="eg"><span class="ex">The case was adjourned.</span></div>该案延期审理。'
                '</div></div></div></div>')
        lines = imp.book_body(html, "adjourn", 4000).split("\n")
        self.assertIn('<div class="eg" lv="1"><i><span class="dim">The case was adjourned.</span>'
                      '</i>该案延期审理。</div>', lines)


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


class PhoneticPairTest(unittest.TestCase):
    """extract_phonetic_pair(): the 英/美 音标 of an OALD-style entry (OALDPE markup)."""

    def test_british_and_american_blocks_are_read_apart(self):
        html = ('<span class="phonetics"> '
                '<div class="phons_br"><a class="sound audio_play_button pron-uk" '
                'href="sound://grant__gb_1.mp3"></a><span class="phon">/ɡrɑːnt/</span></div> '
                '<div class="phons_n_am"><a class="sound audio_play_button pron-us" '
                'href="sound://grant__us_1.mp3"></a><span class="phon">/ɡrænt/</span></div>'
                '</span>')
        self.assertEqual(imp.extract_phonetic_pair(html), ("/ɡrɑːnt/", "/ɡrænt/"))

    def test_two_readings_on_one_side_and_the_older_class_name(self):
        html = ('<div class="phons_br"><span class="phon">/ˈaɪðə(r)/</span><span class="sep">,</span> '
                '<span class="phon">/ˈiːðə(r)/</span></div>'
                '<div class="phons_am"><span class="phon">/ˈiːðər/</span></div>')
        self.assertEqual(imp.extract_phonetic_pair(html), ("/ˈaɪðə(r)/ /ˈiːðə(r)/", "/ˈiːðər/"))

    def test_verb_form_pronunciations_after_the_headword_are_ignored(self):
        html = ('<span class="phonetics"><div class="phons_br">'
                '<span class="phon">/ˈʃedjuːl/</span></div>'
                '<div class="phons_n_am"><span class="phon">/ˈskedʒuːl/</span></div></span>'
                '<table class="verb_forms_table"><tr><td class="verb_phons">'
                '<span class="phonetics"><div class="phons_br">'
                '<span class="phon">/ˈʃedjuːlɪŋ/</span></div>'
                '<div class="phons_n_am"><span class="phon">/ˈskedʒuːlɪŋ/</span></div></span>'
                '</td></tr></table>')
        self.assertEqual(imp.extract_phonetic_pair(html), ("/ˈʃedjuːl/", "/ˈskedʒuːl/"))

    def test_missing_side_or_markup_is_empty(self):
        self.assertEqual(imp.extract_phonetic_pair('<div class="phons_br">'
                                                   '<span class="phon">/dʌk/</span></div>'),
                         ("/dʌk/", ""))
        self.assertEqual(imp.extract_phonetic_pair("<b>duck</b>"), ("", ""))
        self.assertEqual(imp.extract_phonetic_pair(""), ("", ""))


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
            self.assertEqual(sorted(found), sorted([imp.COMPREHENSIVE, imp.ETYMOLOGY, imp.PHONETIC]))
            self.assertTrue(found[imp.ETYMOLOGY].endswith("优词英语词源词典.mdx"))
            self.assertTrue(found[imp.PHONETIC].endswith("OALDPE.mdx"))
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
            ("trying", '<font size=+1>trying</font>'
                       '<br><span class="number">&nbsp;1&nbsp;</span>'
                       '<span class="shorthead"><a href="/s/trying">trying</a>：测试词源（自造）</span>'
                       '<br><span class="explanation">词根词缀： tri-（自造）</span>'),
        ])
        build_mdx(comp, [
            ("trying", '<div class="hg"><span class="hw">trying</span>'
                       '<span class="pr">ˈtraɪɪŋ</span></div>'
                       '<div class="posg"><span class="pos">a.</span></div>'
                       '<div class="se2"><span class="df">测试释义（自造）</span>'
                       '<div class="eg"><span class="ex">a trying day</span>难捱的一天（自造）</div></div>'),
            ("duck", '<div class="hg"><span class="hw">duck</span><span class="pr">dʌk</span></div>'
                     '<div class="se2"><span class="df">测试释义二（自造）</span></div>'),
        ])
        return imp.build_index(out, {imp.ETYMOLOGY: etym, imp.COMPREHENSIVE: comp}, quiet=True)

    def test_index_rows_schema_and_lookup(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "eudic.db")
            counts = self._build(tmp, out)
            self.assertEqual(counts, {imp.ETYMOLOGY: 1, imp.COMPREHENSIVE: 2})
            con = sqlite3.connect(out)
            try:
                schema = con.execute("SELECT value FROM meta WHERE key = 'schema'").fetchone()
                self.assertEqual(schema[0], "2")           # rich text schema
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
                # The body carries the book's own blocks, not flattened text.
                self.assertEqual(comprehensive[5].split("\n"), [
                    '<div class="head"><b>trying</b> <span class="ipa">/ˈtraɪɪŋ/</span></div>',
                    '<div class="pos"><span class="pos">a.</span></div>',
                    '<div class="sense">测试释义（自造）</div>',
                    '<div class="eg" lv="1"><i><span class="dim">a trying day</span></i>'
                    '难捱的一天（自造）</div>',
                ])
                etymology = rows[1]
                self.assertEqual(etymology[1], "优词英语词源词典")
                self.assertEqual(etymology[4], "")
                self.assertEqual(etymology[5].split("\n"), [
                    '<div class="head"><b>trying</b></div>',
                    '<div class="sense"><span class="num">1</span>测试词源（自造）</div>',
                    '<div class="etym"><b>词根词缀：</b> tri-（自造）</div>',
                ])
            finally:
                con.close()

    def test_phonetics_book_feeds_the_phonetics_table(self):
        with tempfile.TemporaryDirectory() as tmp:
            etym = os.path.join(tmp, "优词英语词源词典.mdx")
            comp = os.path.join(tmp, "英汉大词典（第2版）.mdx")
            oald = os.path.join(tmp, "OALDPE.mdx")
            build_mdx(etym, [("trying", '<span class="explanation">词根（自造）</span>')])
            build_mdx(comp, [("trying", '<span class="pr">ˈtraɪɪŋ</span>'
                                        '<div class="se2"><span class="df">释义（自造）</span></div>')])
            build_mdx(oald, [
                ("trying", '<span class="phonetics"><div class="phons_br">'
                           '<span class="phon">/ˈtraɪɪŋ/</span></div>'
                           '<div class="phons_n_am"><span class="phon">/ˈtraɪɪŋ/</span></div></span>'
                           '<div class="se">正文不入索引</div>'),
                ("grant", '<span class="phonetics"><div class="phons_br">'
                          '<span class="phon">/ɡrɑːnt/</span></div>'
                          '<div class="phons_n_am"><span class="phon">/ɡrænt/</span></div></span>'),
                ("Grant", '<span class="phonetics"><div class="phons_br">'
                          '<span class="phon">/ɡrænt/</span></div></span>'),   # homograph: first wins
                ("nophon", '<div class="se">没有音标</div>'),
            ])
            out = os.path.join(tmp, "eudic.db")
            counts = imp.build_index(out, {imp.ETYMOLOGY: etym, imp.COMPREHENSIVE: comp,
                                           imp.PHONETIC: oald}, quiet=True)
            self.assertEqual(counts[imp.PHONETIC], 2)      # trying + grant; nophon skipped
            con = sqlite3.connect(out)
            try:
                rows = dict((norm, (uk, us, title)) for norm, uk, us, title in con.execute(
                    "SELECT norm, uk, us, title FROM phonetics"))
                self.assertEqual(rows["trying"], ("/ˈtraɪɪŋ/", "/ˈtraɪɪŋ/", "牛津高阶英汉双解词典"))
                self.assertEqual(rows["grant"], ("/ɡrɑːnt/", "/ɡrænt/", "牛津高阶英汉双解词典"))
                self.assertNotIn("nophon", rows)
                # The phonetic book's body never enters the entries table.
                self.assertEqual(con.execute(
                    "SELECT COUNT(*) FROM entries WHERE norm = 'grant'").fetchone()[0], 0)
            finally:
                con.close()

    def test_rebuild_is_repeatable(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "eudic.db")
            self._build(tmp, out)
            size = os.path.getsize(out)
            self._build(tmp, out)                      # rewrites the same index
            self.assertEqual(os.path.getsize(out), size)
            con = sqlite3.connect(out)
            try:
                self.assertEqual(con.execute("SELECT COUNT(*) FROM entries").fetchone()[0], 3)
            finally:
                con.close()


if __name__ == "__main__":
    unittest.main()
