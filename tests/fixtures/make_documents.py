"""Make a small public fixture for real PDF and EPUB selection checks."""
from html import escape
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED, ZIP_STORED
from reportlab.pdfgen import canvas
from reportlab.lib.colors import HexColor
from pypdf import PdfReader

OUT = Path(__file__).resolve().parents[2] / "output/pdf"
OUT.mkdir(parents=True, exist_ok=True)
WORDS = ["She found his attitude rather trying.", "He took her silence for granted.",
         "She saw him duck as a duck flew past.",
         "The proposal that the reviewers had rejected was adopted after the evidence changed.",
         "The reader closed the book."]


def pdf():
    path = OUT / "ReaderLab.pdf"
    doc = canvas.Canvas(str(path), pagesize=(612, 792), invariant=1)
    doc.setTitle("Reader Lab - Text Selection")
    ink, green, gray = "#1E302D", "#11614E", "#55645E"

    def line(text, x, y, font="Times-Roman", size=19, color=ink):
        doc.setFillColor(HexColor(color))
        doc.setFont(font, size)
        assert x + doc.stringWidth(text, font, size) < 573, text
        doc.drawString(x, y, text)

    def page(n, title):
        doc.setStrokeColor(HexColor(green))
        doc.setLineWidth(1.5)
        doc.line(46, 746, 566, 746)
        line("READER LAB     /     ENGLISH TEXT SELECTION", 46, 723, "Helvetica-Bold", 10, green)
        line(title, 46, 672, "Times-Bold", 30)
        line("Local test document     /     Selectable text", 46, 36, "Helvetica", 10, gray)
        line(f"0{n}   /   02", 507, 36, "Helvetica-Bold", 10, green)

    page(1, "Words in context")
    line("The archive held several unrelated examples.", 46, 626, size=16, color=gray)
    for i, example in enumerate(WORDS[:3]):
        line(example, 46, 574 - i*43)
    line("The proposal that the reviewers had rejected was adopted", 46, 443)
    line("after the evidence changed.", 46, 417)
    line("The next examples are set in separate columns.", 46, 365, size=16, color=gray)
    doc.setLineWidth(0.6)
    doc.line(46, 337, 566, 337)
    doc.line(305, 315, 305, 126)
    line("LEFT COLUMN", 46, 299, "Helvetica-Bold", 10, green)
    line("The group met at dawn.", 46, 265, size=16)
    line("The inter-", 46, 234, size=16)
    line("national group met again.", 46, 212, size=16)
    line("The reader closed the book.", 46, 178, size=16)
    line("RIGHT COLUMN", 330, 299, "Helvetica-Bold", 10, green)
    line("A train left the station.", 330, 265, size=16)
    line("No one saw the signal.", 330, 234, size=16)
    line("A distant bell rang twice.", 330, 212, size=16)
    line("Passengers began to board.", 330, 178, size=16)
    doc.showPage()
    page(2, "A new page")
    line("The light fell across the open book.", 46, 600)
    line(WORDS[2], 46, 556)
    line("The reader closed the book.", 46, 512)
    doc.save()
    pages = PdfReader(path).pages
    assert len(pages) == 2
    assert WORDS[2] in pages[0].extract_text() and WORDS[2] in pages[1].extract_text()
    assert "inter-\nnational" in pages[0].extract_text()
    return path


def epub():
    path = OUT / "ReaderLab.epub"
    document = '\n'.join("<p>"+escape(s)+"</p>" for s in WORDS)
    with ZipFile(path, "w", compression=ZIP_DEFLATED) as book:
        book.writestr("mimetype", "application/epub+zip", compress_type=ZIP_STORED)
        book.writestr("META-INF/container.xml", """<?xml version="1.0"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
<rootfiles><rootfile full-path="package.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>""")
        book.writestr("package.opf", """<?xml version="1.0"?>
<package unique-identifier="book" version="3.0" xmlns="http://www.idpf.org/2007/opf">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
<dc:title>Reader Lab</dc:title><dc:identifier id="book">urn:uuid:63fedfd4-03ec-4fc2-873a-a88ab3b08ffb</dc:identifier>
<dc:language>en</dc:language><dc:creator>Reader Lab</dc:creator>
<meta property="dcterms:modified">2026-12-15T00:00:00Z</meta></metadata>
<manifest><item id="nav" properties="nav" href="nav.xhtml" media-type="application/xhtml+xml"/>
<item id="reading" href="reading.xhtml" media-type="application/xhtml+xml"/></manifest>
<spine><itemref idref="reading"/></spine></package>""")
        book.writestr("nav.xhtml", """<html xmlns="http://www.w3.org/1999/xhtml"
xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Contents</title></head><body>
<nav epub:type="toc"><ol><li><a href="reading.xhtml">Words in context</a></li></ol></nav></body></html>""")
        book.writestr("reading.xhtml", f"""<html xmlns="http://www.w3.org/1999/xhtml">
<head><title>Reader Lab</title></head><body><h1>Words in context</h1>
<p>The archive held several unrelated examples.</p>{document}</body></html>""")
    with ZipFile(path) as book:
        assert book.testzip() is None
    return path


if __name__ == "__main__":
    print(pdf(), epub())
