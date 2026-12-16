"""构造兼容性夹具的自检（tests/fixtures/compat/）。"""
import unittest
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
COMPAT = ROOT / "tests" / "fixtures" / "compat"
SENTENCES = [
    "She saw him duck as a duck flew past.",
    "He took her silence for granted.",
    "She found his attitude rather trying.",
]
LONG_FIRST = "The proposal that the reviewers had rejected was adopted"
LONG_SECOND = "after the evidence changed."


class CompatFixturesTest(unittest.TestCase):
    def test_docx_is_valid_and_contains_constructed_text(self):
        path = COMPAT / "reading.docx"
        self.assertTrue(path.exists(), path)
        with ZipFile(path) as z:
            self.assertIsNone(z.testzip())
            xml = z.read("word/document.xml").decode("utf-8")
        for sentence in SENTENCES:
            self.assertIn(sentence, xml)
        self.assertIn(LONG_FIRST, xml)
        self.assertIn(LONG_SECOND, xml)

    def test_selectable_pdf_has_expected_structure(self):
        path = COMPAT / "reading-selectable.pdf"
        self.assertTrue(path.exists(), path)
        raw = path.read_bytes()
        self.assertTrue(raw.startswith(b"%PDF-"))
        self.assertIn(b"/Font", raw)
        self.assertNotIn(b"/Image", raw)

    def test_scanned_pdf_is_image_only(self):
        path = COMPAT / "reading-scanned.pdf"
        self.assertTrue(path.exists(), path)
        self.assertTrue((COMPAT / "reading-scanned-page.png").exists())
        raw = path.read_bytes()
        self.assertTrue(raw.startswith(b"%PDF-"))
        self.assertIn(b"/Image", raw)

    def test_pdf_text_layer_with_pymupdf_when_available(self):
        try:
            import pymupdf
        except ImportError:
            try:
                import fitz as pymupdf
            except ImportError:
                self.skipTest("pymupdf 未安装")
        doc = pymupdf.open(str(COMPAT / "reading-selectable.pdf"))
        text = doc[0].get_text()
        doc.close()
        for sentence in SENTENCES:
            self.assertIn(sentence, text)
        self.assertIn(LONG_FIRST, text)
        self.assertIn(LONG_SECOND, text)
        self.assertIn("No one saw the signal.", text)
        scanned = pymupdf.open(str(COMPAT / "reading-scanned.pdf"))
        self.assertEqual(scanned[0].get_text().strip(), "")
        self.assertEqual(len(scanned[0].get_images()), 1)
        scanned.close()


if __name__ == "__main__":
    unittest.main()
