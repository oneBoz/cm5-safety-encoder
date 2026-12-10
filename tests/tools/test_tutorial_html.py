#!/usr/bin/env python3
"""add-beginner-tutorial: tools/tutorial_html.py, the lesson pages generated from
the Markdown lessons. Run from the repo root:
python3 -m unittest -v tests/tools/test_tutorial_html.py
"""
import re
import sys
import tempfile
import unittest
from html.parser import HTMLParser
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import tutorial_html as th  # noqa: E402

VOID = {"meta", "br", "img", "hr", "input", "link"}


def balanced(page):
    stack, bad = [], []

    class P(HTMLParser):
        def handle_starttag(self, t, a):
            if t not in VOID:
                stack.append(t)

        def handle_endtag(self, t):
            if stack and stack[-1] == t:
                stack.pop()
            else:
                bad.append(t)

    P().feed(page)
    return not stack and not bad


DIAGRAM_MAX_COLS = 72   # design D3b


def diagram_problems(md, name="lesson"):
    """D3b: a ```diagram line is at most 72 columns, and a box drawing (a line
    starting with +--) is never left in an untagged fence. Recorded outputs and
    code (other fences) may be any width."""
    problems, lang, start = [], None, 0
    for n, line in enumerate(md.splitlines(), 1):
        s = line.strip()
        if s.startswith("```"):
            if lang is None:
                lang, start = s[3:].strip(), n
            else:
                lang = None
            continue
        if lang == "diagram" and len(line) > DIAGRAM_MAX_COLS:
            problems.append(f"{name}:{n}: diagram line is {len(line)} columns (max {DIAGRAM_MAX_COLS})")
        if lang == "" and s.startswith("+--"):
            problems.append(f"{name}:{n}: box drawing in an untagged fence (line {start}); tag it ```diagram")
    return problems


class GeneratedPagesTest(unittest.TestCase):
    def test_pages_up_to_date(self):
        # Fails when a lesson's Markdown changed but its page was not regenerated.
        self.assertEqual(th.main(["--check"]), 0, "run: python3 tools/tutorial_html.py")

    def test_every_lesson_has_a_balanced_page_with_all_blocks(self):
        pages = th.build()
        self.assertEqual(len(pages), 8)
        for path, page in pages.items():
            md = path.with_suffix(".md").read_text(encoding="utf-8")
            fences = sum(1 for l in md.splitlines() if l.strip().startswith("```")) // 2
            self.assertTrue(balanced(page), path.name)
            self.assertEqual(page.count("<pre>"), fences, path.name)
            self.assertEqual(page.count("<details>"), md.count("<details>"), path.name)
            self.assertIsNone(re.search(r'href="L\d-[\w-]+\.md', page),
                              f"{path.name}: a lesson link still points at .md")

    def test_lesson_diagrams_fit(self):
        problems = []
        for md in sorted((REPO / "docs" / "tutorial").glob("L*.md")):
            problems += diagram_problems(md.read_text(encoding="utf-8"), md.name)
        self.assertEqual(problems, [])

    def test_diagram_check_catches_wide_and_untagged(self):
        ok = "```diagram\n" + "x" * 72 + "\n```\n```\n" + "y" * 120 + "\n```\n"
        self.assertEqual(diagram_problems(ok), [])           # outputs may be wide
        wide = "```diagram\n" + "x" * 80 + "\n```\n"
        self.assertEqual(len(diagram_problems(wide)), 1)
        box = "  ```\n  +-----+\n  | a |\n  +-----+\n  ```\n"
        self.assertEqual(len(diagram_problems(box)), 2)


class ConverterTest(unittest.TestCase):
    def test_inline(self):
        self.assertEqual(th.inline("a `x<y>` **b** *c* [L1](L1-hear-the-board.md#if-not)"),
                         'a <code>x&lt;y&gt;</code> <strong>b</strong> <em>c</em> '
                         '<a href="L1-hear-the-board.html#if-not">L1</a>')
        self.assertIn('href="../bringup.md#5-operation"', th.inline("[x](../bringup.md#5-operation)"))
        self.assertEqual(th.inline("2 * 3 * 4"), "2 * 3 * 4")      # not italic

    def test_list_with_code_and_continuation(self):
        md = ["1. Build:", "", "   ```sh", "   make", "   ```", "",
              "   Then check.", "2. Run it", "   on the board."]
        out = th.blocks(md)
        self.assertTrue(out.startswith("<ol>") and out.endswith("</ol>"), out)
        self.assertEqual(out.count("<li>"), 2)
        self.assertIn("<pre><code class=\"lang-sh\">make</code></pre>", out)
        self.assertIn("<p>Then check.</p>", out)
        self.assertIn("Run it on the board.", out)

    def test_nested_list_table_quote(self):
        out = th.blocks(["- a", "  - b", "- c", "", "| H | I |", "|---|---|", "| 1 | `2` |",
                         "", "> **Note** here"])
        self.assertIn("<ul><li>a<ul><li>b</li></ul></li><li>c</li></ul>", out.replace("\n", ""))
        self.assertIn("<th>H</th>", out)
        self.assertIn("<td><code>2</code></td>", out)
        self.assertIn("<blockquote><p><strong>Note</strong> here</p></blockquote>", out)

    def test_check_reports_stale_page(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "L0-x.md").write_text("# L0: X\n\n## Goal\n\nText.\n", encoding="utf-8")
            self.assertEqual(th.main(["--check", "--root", d]), 1)   # page missing
            for p, c in th.build(Path(d)).items():
                p.write_text(c, encoding="utf-8")
            self.assertEqual(th.main(["--check", "--root", d]), 0)
            (Path(d) / "L0-x.md").write_text("# L0: X\n\n## Goal\n\nChanged.\n", encoding="utf-8")
            self.assertEqual(th.main(["--check", "--root", d]), 1)


if __name__ == "__main__":
    unittest.main()
