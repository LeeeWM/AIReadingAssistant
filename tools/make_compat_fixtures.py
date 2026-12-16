"""Generate constructed compatibility fixtures (no private material).

Outputs to tests/fixtures/compat/:
  reading.docx             — selectable Word document (duck x2, granted, trying, wrapped long sentence)
  reading-selectable.pdf   — selectable two-column PDF with a sentence split across lines
  reading-scanned.pdf      — image-only scanned PDF (no text layer), for OCR checks
  reading-scanned-page.png — raster page used inside reading-scanned.pdf

Uses python-docx / Pillow / PyMuPDF (all optional dev dependencies; the generated
fixtures are committed). Run: python tools/make_compat_fixtures.py
"""
from pathlib import Path

import fitz  # PyMuPDF
from PIL import Image, ImageDraw, ImageFont
from docx import Document
from docx.shared import Pt

OUT = Path(__file__).resolve().parents[1] / "tests" / "fixtures" / "compat"
OUT.mkdir(parents=True, exist_ok=True)

SENTENCES = [
    "She saw him duck as a duck flew past.",
    "He took her silence for granted.",
    "She found his attitude rather trying.",
]
LONG_FIRST = "The proposal that the reviewers had rejected was adopted"
LONG_SECOND = "after the evidence changed."
LONG = LONG_FIRST + " " + LONG_SECOND
LEFT = ["The group met at dawn.", "The inter-", "national group met again.", "The reader closed the book."]
RIGHT = ["A train left the station.", "No one saw the signal.", "A distant bell rang twice."]
PARAGRAPHS = SENTENCES + [LONG, "The archive held several unrelated examples.",
                          "The reader closed the book."]


def docx():
    path = OUT / "reading.docx"
    doc = Document()
    style = doc.styles["Normal"]
    style.font.name = "Georgia"
    style.font.size = Pt(14)
    for text in PARAGRAPHS:
        p = doc.add_paragraph(text)
        p.paragraph_format.space_after = Pt(12)
        p.paragraph_format.line_spacing = 1.5
    props = doc.core_properties
    props.title = "Reader Lab Compatibility DOCX"
    props.author = "Reader Lab"
    doc.save(str(path))
    # Verify round-trip readability.
    again = Document(str(path))
    texts = [p.text for p in again.paragraphs]
    assert texts == PARAGRAPHS, texts
    return path


def selectable_pdf():
    path = OUT / "reading-selectable.pdf"
    doc = fitz.open()
    page = doc.new_page(width=612, height=792)

    def line(text, x, y, font="tiro", size=19, color=(0.12, 0.19, 0.18)):
        assert x + fitz.get_text_length(text, fontname=font, fontsize=size) < 573, text
        page.insert_text((x, y), text, fontname=font, fontsize=size, color=color)

    green, gray = (0.07, 0.38, 0.31), (0.33, 0.39, 0.37)
    page.draw_line((46, 746), (566, 746), color=green, width=1.5)
    line("READER LAB     /     COMPATIBILITY PDF", 46, 723, "hebo", 10, green)
    line("Words in context", 46, 672, "tibo", 30)
    line("Local test document     /     Selectable text", 46, 36, "helv", 10, gray)

    line("The archive held several unrelated examples.", 46, 620, size=16, color=gray)
    for i, text in enumerate(SENTENCES):
        line(text, 46, 566 - i * 43)
    # Cross-line long sentence (two drawn lines).
    line(LONG_FIRST, 46, 437)
    line(LONG_SECOND, 46, 411)

    line("The next examples are set in separate columns.", 46, 358, size=16, color=gray)
    page.draw_line((46, 332), (566, 332), color=(0.4, 0.4, 0.4), width=0.6)
    page.draw_line((305, 312), (305, 140), color=(0.4, 0.4, 0.4), width=0.6)
    line("LEFT COLUMN", 46, 296, "hebo", 10, green)
    for i, text in enumerate(LEFT):
        line(text, 46, 262 - i * 31, size=16)
    line("RIGHT COLUMN", 330, 296, "hebo", 10, green)
    for i, text in enumerate(RIGHT):
        line(text, 330, 262 - i * 31, size=16)
    doc.set_metadata({"title": "Reader Lab - Selectable Compatibility PDF", "creationDate": "", "modDate": ""})
    doc.save(str(path), garbage=3, deflate=True)
    doc.close()

    check = fitz.open(str(path))
    text = check[0].get_text()
    check.close()
    for s in SENTENCES:
        assert s in text, (s, text)
    assert LONG_FIRST in text and LONG_SECOND in text
    assert "No one saw the signal." in text
    return path


def _font(size, bold=False):
    candidates = [
        r"C:\Windows\Fonts\georgia.ttf" if not bold else r"C:\Windows\Fonts\georgiab.ttf",
        r"C:\Windows\Fonts\times.ttf" if not bold else r"C:\Windows\Fonts\timesbd.ttf",
        r"C:\Windows\Fonts\arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    ]
    for c in candidates:
        try:
            return ImageFont.truetype(c, size)
        except OSError:
            continue
    return ImageFont.load_default()


def scanned_page_image():
    # 1275x1650 = 150 dpi US Letter scan-like page.
    w, h = 1275, 1650
    img = Image.new("RGB", (w, h), "#FBFAF6")
    d = ImageDraw.Draw(img)
    title_font = _font(64, bold=True)
    body = _font(40)
    small = _font(26)
    d.text((110, 140), "Words in context", fill="#1E302D", font=title_font)
    d.line((110, 240, 1165, 240), fill="#11614E", width=3)
    y = 330
    for s in SENTENCES:
        d.text((110, y), s, fill="#1E302D", font=body)
        y += 92
    d.text((110, y), LONG_FIRST, fill="#1E302D", font=body)
    y += 62
    d.text((110, y), LONG_SECOND, fill="#1E302D", font=body)
    y += 140
    d.text((110, y), "The reader closed the book.", fill="#1E302D", font=body)
    d.text((110, 1540), "Local test document / Scanned image page", fill="#55645E", font=small)
    return img


def scanned_pdf():
    path = OUT / "reading-scanned.pdf"
    img = scanned_page_image()
    png_path = OUT / "reading-scanned-page.png"
    img.save(png_path, format="PNG", optimize=True)
    doc = fitz.open()
    page = doc.new_page(width=612, height=792)
    page.insert_image(page.rect, filename=str(png_path))
    doc.set_metadata({"title": "Reader Lab - Scanned Compatibility PDF", "creationDate": "", "modDate": ""})
    doc.save(str(path), garbage=3, deflate=True)
    doc.close()
    check = fitz.open(str(path))
    assert check[0].get_text().strip() == "", check[0].get_text()
    assert len(check[0].get_images()) == 1
    check.close()
    return path


if __name__ == "__main__":
    for p in (docx(), selectable_pdf(), scanned_pdf()):
        print(p)
