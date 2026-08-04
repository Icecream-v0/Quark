#!/usr/bin/env python3
"""make_ppt.py — build a polished .pptx from a tiny content spec.

This is the kind of script a beginner asks hch to write and debug
("write a python script that makes my quarterly-review deck").
No design skills required: edit the CONTENT list, run once.

    pip install python-pptx
    python3 make_ppt.py            # writes deck.pptx
"""
from pptx import Presentation
from pptx.util import Inches, Pt, Emu
from pptx.dml.color import RGBColor
from pptx.enum.text import PP_ALIGN

# ---------- theme (edit these 4 colors) ----------
BG    = RGBColor(0x0D, 0x11, 0x17)   # slide background
PANEL = RGBColor(0x16, 0x1B, 0x22)   # card fill
ACC   = RGBColor(0x58, 0xA6, 0xFF)   # accent (titles, bars)
FG    = RGBColor(0xE6, 0xED, 0xF3)   # text
DIM   = RGBColor(0x8B, 0x94, 0x9E)   # secondary text

CONTENT = [
    ("title",   "quarterly review — q3 2026", "engineering · muzaffarpur team"),
    ("bullets", "where we won", [
        "hch agent: 48/48 end-to-end checks green",
        "startup 1.4 ms · idle memory 4.7 MB (goal <10 MB)",
        "shipped: sessions, auto-compact, prompt caching",
        "swarm now uses git worktrees — 20x faster on big repos",
    ]),
    ("bullets", "what broke", [
        "2 use-after-free bugs — caught by ASAN before release",
        "mid-stream drops duplicated text — fixed via prefill resume",
    ]),
    ("table",   "budget vs actual", [
        ["item", "planned", "actual"],
        ["API tokens", "12.0M", "9.2M"],
        ["infra", "$140", "$95"],
        ["headcount", "3", "2"],
    ]),
    ("bullets", "next quarter", [
        "MCP client — the one big ecosystem unlock",
        "image/vision input for UI debugging",
        "native Windows port",
    ]),
    ("closing", "thank you", "questions welcome — demo right after this"),
]

SW, SH = Inches(13.333), Inches(7.5)          # 16:9

def _bg(slide, prs):
    fill = slide.background.fill
    fill.solid(); fill.fore_color.rgb = BG
    # accent bar on the left edge
    bar = slide.shapes.add_shape(1, 0, 0, Inches(0.12), SH)
    bar.fill.solid(); bar.fill.fore_color.rgb = ACC
    bar.line.fill.background()
    bar.shadow.inherit = False

def _text(slide, x, y, w, h, lines, sizes, colors, bolds, aligns):
    box = slide.shapes.add_textbox(x, y, w, h)
    tf = box.text_frame; tf.word_wrap = True
    for i, (t, s, c, b) in enumerate(zip(lines, sizes, colors, bolds)):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.alignment = aligns[i] if aligns else PP_ALIGN.LEFT
        r = p.add_run(); r.text = t
        r.font.size = s; r.font.color.rgb = c; r.font.bold = b
        p.space_after = Pt(10)
    return box

def title_slide(prs, big, small):
    s = prs.slides.add_slide(prs.slide_layouts[6]); _bg(s, prs)
    _text(s, Inches(1), Inches(2.4), Inches(11.3), Inches(2.4),
          [big, small], [Pt(44), Pt(20)], [FG, DIM], [True, False],
          [PP_ALIGN.CENTER, PP_ALIGN.CENTER])

def bullets_slide(prs, head, items):
    s = prs.slides.add_slide(prs.slide_layouts[6]); _bg(s, prs)
    _text(s, Inches(0.7), Inches(0.45), Inches(12), Inches(1),
          [head], [Pt(30)], [ACC], [True], None)
    card = s.shapes.add_shape(1, Inches(0.7), Inches(1.5), Inches(11.9), Inches(5.4))
    card.fill.solid(); card.fill.fore_color.rgb = PANEL; card.line.fill.background()
    card.shadow.inherit = False
    tf = card.text_frame; tf.word_wrap = True
    tf.margin_left = Inches(0.4); tf.margin_top = Inches(0.3)
    for i, it in enumerate(items):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        r = p.add_run(); r.text = "▸ " + it
        r.font.size = Pt(19); r.font.color.rgb = FG
        p.space_after = Pt(14)

def table_slide(prs, head, rows):
    s = prs.slides.add_slide(prs.slide_layouts[6]); _bg(s, prs)
    _text(s, Inches(0.7), Inches(0.45), Inches(12), Inches(1),
          [head], [Pt(30)], [ACC], [True], None)
    nr, nc = len(rows), len(rows[0])
    tbl = s.shapes.add_table(nr, nc, Inches(1.2), Inches(1.8), Inches(10.9), Emu(400000)).table
    for i, row in enumerate(rows):
        for j, val in enumerate(row):
            c = tbl.cell(i, j)
            c.fill.solid(); c.fill.fore_color.rgb = PANEL if i else ACC
            tf = c.text_frame; tf.text = val
            for p in tf.paragraphs:
                for r in p.runs:
                    r.font.size = Pt(16); r.font.bold = (i == 0)
                    r.font.color.rgb = RGBColor(0xFF, 0xFF, 0xFF) if i == 0 else FG

def closing_slide(prs, big, small):
    title_slide(prs, big, small)

def main(out="deck.pptx"):
    prs = Presentation()
    prs.slide_width, prs.slide_height = SW, SH
    for kind, head, body in CONTENT:
        if kind == "title":    title_slide(prs, head, body)
        elif kind == "bullets": bullets_slide(prs, head, body)
        elif kind == "table":   table_slide(prs, head, body)
        elif kind == "closing": closing_slide(prs, head, body)
    prs.save(out)
    print(f"wrote {out} ({len(prs.slides.__iter__.__self__._sldIdLst)} slides)")

if __name__ == "__main__":
    main()
