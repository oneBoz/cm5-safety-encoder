#!/usr/bin/env python3
"""Generate the tutorial's HTML lesson pages from the Markdown lessons (stdlib only).

The Markdown files docs/tutorial/L*.md are the source: every command and every
expected output lives there once (openspec add-beginner-tutorial, design D3).
This script turns each into docs/tutorial/L*.html in the overview page's style,
with previous/next navigation. Edit the Markdown, then rerun:

  python3 tools/tutorial_html.py            write docs/tutorial/L*.html
  python3 tools/tutorial_html.py --check    exit 1 if any page is missing or out of date

It converts exactly the Markdown the lessons use: headings, paragraphs, nested
ordered and unordered lists (with code blocks inside items), fenced code,
tables, block quotes, raw <details>/<summary> lines, and inline code, bold,
italic and links. Links to other lessons (L*.md) become links to their .html
pages; links to the rest of docs/ are kept as they are.
"""
import argparse
import html
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
TUTORIAL = REPO / "docs" / "tutorial"
LESSON_GLOB = "L[0-9]-*.md"

FENCE_RE = re.compile(r"^(\s*)(```+)(\w*)\s*$")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
LIST_RE = re.compile(r"^(\s*)([-*]|\d+\.)\s+(.*)$")
TABLE_SEP_RE = re.compile(r"^\s*\|?\s*:?-{3,}:?\s*(\|\s*:?-{3,}:?\s*)*\|?\s*$")
RAW_HTML_RE = re.compile(r"^\s*</?(details|summary)\b", re.I)


# ------------------------------------------------------------------ inline

def _slug(text):
    s = re.sub(r"<[^>]+>", "", text).lower()
    s = re.sub(r"[^\w\s-]", "", s)
    return re.sub(r"\s+", "-", s.strip())


def _href(url):
    """Lesson .md links point at the generated .html pages."""
    m = re.match(r"^(L\d-[\w-]+)\.md(#.*)?$", url)
    if m:
        return m.group(1) + ".html" + (m.group(2) or "")
    return url


def inline(text):
    """Escape, then apply code spans, links, bold and italic."""
    codes = []

    def keep_code(m):
        codes.append("<code>" + html.escape(m.group(1), quote=False) + "</code>")
        return f"\x00{len(codes) - 1}\x00"

    text = re.sub(r"`([^`]+)`", keep_code, text)
    text = html.escape(text, quote=False)
    text = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)",
                  lambda m: f'<a href="{html.escape(_href(m.group(2)))}">{m.group(1)}</a>', text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    text = re.sub(r"(?<![\w*])\*(?!\s)(.+?)(?<!\s)\*(?![\w*])", r"<em>\1</em>", text)
    return re.sub(r"\x00(\d+)\x00", lambda m: codes[int(m.group(1))], text)


# ------------------------------------------------------------------ blocks

def _indent(line):
    return len(line) - len(line.lstrip(" "))


def _dedent(lines, n):
    return [l[n:] if l[:n].strip() == "" else l.lstrip(" ") for l in lines]


def _table(rows):
    def cells(r):
        r = r.strip()
        if r.startswith("|"):
            r = r[1:]
        if r.endswith("|"):
            r = r[:-1]
        return [c.strip() for c in r.split("|")]

    head, body = cells(rows[0]), [cells(r) for r in rows[2:]]
    out = ['<div class="scroll"><table>', "<thead><tr>"]
    out += [f"<th>{inline(c)}</th>" for c in head]
    out.append("</tr></thead><tbody>")
    for r in body:
        out.append("<tr>" + "".join(f"<td>{inline(c)}</td>" for c in r) + "</tr>")
    out.append("</tbody></table></div>")
    return "".join(out)


def blocks(lines):
    """Markdown block parser for the subset described in the module docstring."""
    out, i, n = [], 0, len(lines)
    while i < n:
        line = lines[i]
        if not line.strip():
            i += 1
            continue
        m = FENCE_RE.match(line)
        if m:
            ind, fence, lang = len(m.group(1)), m.group(2), m.group(3)
            body, i = [], i + 1
            while i < n and not (lines[i].strip() == fence and _indent(lines[i]) <= ind + 3):
                body.append(lines[i])
                i += 1
            i += 1
            code = "\n".join(_dedent(body, ind))
            cls = f' class="lang-{lang}"' if lang else ""
            out.append(f"<pre><code{cls}>{html.escape(code, quote=False)}</code></pre>")
            continue
        m = HEADING_RE.match(line)
        if m:
            lvl, text = len(m.group(1)), inline(m.group(2))
            out.append(f'<h{lvl} id="{_slug(text)}">{text}</h{lvl}>')
            i += 1
            continue
        if RAW_HTML_RE.match(line):
            out.append(line.strip())
            i += 1
            continue
        if line.lstrip().startswith("|") and i + 1 < n and TABLE_SEP_RE.match(lines[i + 1]):
            rows = []
            while i < n and lines[i].lstrip().startswith("|"):
                rows.append(lines[i])
                i += 1
            out.append(_table(rows))
            continue
        if line.lstrip().startswith(">"):
            quoted = []
            while i < n and lines[i].lstrip().startswith(">"):
                quoted.append(re.sub(r"^\s*> ?", "", lines[i]))
                i += 1
            out.append("<blockquote>" + blocks(quoted) + "</blockquote>")
            continue
        m = LIST_RE.match(line)
        if m:
            html_list, i = _list(lines, i)
            out.append(html_list)
            continue
        para = []
        while i < n and lines[i].strip() and not (
                FENCE_RE.match(lines[i]) or HEADING_RE.match(lines[i]) or LIST_RE.match(lines[i])
                or RAW_HTML_RE.match(lines[i]) or lines[i].lstrip().startswith(">")):
            para.append(lines[i].strip())
            i += 1
        out.append("<p>" + inline(" ".join(para)) + "</p>")
    return "\n".join(out)


def _list(lines, i):
    """One list (ordered or not) starting at lines[i]; returns (html, next index)."""
    n = len(lines)
    m = LIST_RE.match(lines[i])
    base = len(m.group(1))
    ordered = m.group(2)[0].isdigit()
    start = int(m.group(2)[:-1]) if ordered else 1
    items = []
    while i < n:
        m = LIST_RE.match(lines[i])
        if not m or len(m.group(1)) != base or m.group(2)[0].isdigit() != ordered:
            break
        col = base + len(m.group(2)) + 1
        item = [m.group(3)]
        i += 1
        while i < n:
            l = lines[i]
            if not l.strip():
                # a blank line continues the item only if indented content follows
                j = i
                while j < n and not lines[j].strip():
                    j += 1
                if j < n and _indent(lines[j]) >= col:
                    item += [""] * (j - i)
                    i = j
                    continue
                break
            lm = LIST_RE.match(l)
            if lm and len(lm.group(1)) <= base:
                break
            if _indent(l) < col and (FENCE_RE.match(l) or HEADING_RE.match(l) or RAW_HTML_RE.match(l)
                                     or l.lstrip().startswith(("|", ">"))):
                break
            item.append(l[col:] if _indent(l) >= col else l.strip())   # nested, or a wrapped line
            i += 1
        body = blocks(item)
        if body.startswith("<p>") and body.count("<p>") == 1:
            body = body[3:].replace("</p>", "", 1)              # tight item: no paragraph margins
        items.append(f"<li>{body}</li>")
        # a blank line between items of the same list does not end it
        j = i
        while j < n and not lines[j].strip():
            j += 1
        nm = LIST_RE.match(lines[j]) if j < n else None
        if nm and len(nm.group(1)) == base and nm.group(2)[0].isdigit() == ordered:
            i = j
    tag = "ol" if ordered else "ul"
    attr = f' start="{start}"' if ordered and start != 1 else ""
    return f"<{tag}{attr}>" + "".join(items) + f"</{tag}>", i


# ------------------------------------------------------------------ page

STYLE = """
:root{color-scheme:light dark;
--bg:#eef0f2;--panel:#fff;--ink:#121417;--mute:#5a606a;--line:#cbd0d6;
--link:#1f6fd1;--code-bg:#f3f4f6;--chip:#e6e9ed;--safe:#b3261e}
@media (prefers-color-scheme:dark){:root:not([data-theme=light]){
--bg:#131518;--panel:#1c1f23;--ink:#eceef0;--mute:#a3a9b1;--line:#353940;
--link:#6aaaff;--code-bg:#15171a;--chip:#2a2e34;--safe:#ff8a80}}
:root[data-theme=dark]{
--bg:#131518;--panel:#1c1f23;--ink:#eceef0;--mute:#a3a9b1;--line:#353940;
--link:#6aaaff;--code-bg:#15171a;--chip:#2a2e34;--safe:#ff8a80}
*{box-sizing:border-box;min-width:0}
body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.6 system-ui,-apple-system,"Segoe UI",sans-serif;overflow-x:clip}
.wrap{max-width:820px;margin:0 auto;padding:clamp(20px,4vw,40px) max(16px,4vw) 48px}
nav.lessons{display:flex;flex-wrap:wrap;gap:8px 16px;align-items:center;font-size:14px;color:var(--mute);margin-bottom:20px}
nav.lessons a{color:var(--link);text-decoration:none}
nav.lessons a:hover{text-decoration:underline}
nav.lessons .here{font:600 12px ui-monospace,Menlo,monospace;padding:2px 8px;border-radius:6px;background:var(--chip);color:var(--ink)}
nav.lessons .spacer{flex:1}
article{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:clamp(18px,4vw,36px)}
h1{font-size:clamp(28px,4vw,38px);line-height:1.12;letter-spacing:-.02em;margin:0 0 6px;font-weight:650}
h2{font-size:21px;margin:34px 0 10px;padding-top:14px;border-top:1px solid var(--line);font-weight:650;letter-spacing:-.01em}
h3{font-size:17px;margin:24px 0 8px;font-weight:650}
p{margin:0 0 12px}
a{color:var(--link)}
ul,ol{margin:0 0 12px;padding-left:24px}
li{margin:4px 0}
li>ul,li>ol{margin:6px 0}
li>p{margin:6px 0}
code{font:13.5px ui-monospace,Menlo,monospace;background:var(--code-bg);border-radius:5px;padding:1px 5px}
pre{background:var(--code-bg);border:1px solid var(--line);border-radius:10px;padding:12px 14px;overflow-x:auto;margin:8px 0 14px;line-height:1.45}
pre code{background:none;padding:0;font-size:13px;white-space:pre;tab-size:4}
.scroll{overflow-x:auto;margin:8px 0 14px}
table{border-collapse:collapse;width:100%;font-size:15px}
th,td{text-align:left;padding:8px 10px;border-bottom:1px solid var(--line);vertical-align:top}
th{color:var(--mute);font-weight:550}
blockquote{margin:10px 0 14px;padding:10px 16px;border-left:4px solid var(--safe);background:var(--code-bg);border-radius:8px}
blockquote p:last-child{margin:0}
details{margin:10px 0;padding:10px 14px;border:1px solid var(--line);border-radius:10px}
summary{cursor:pointer;font-weight:600}
footer{margin-top:20px;color:var(--mute);font-size:13px}
@media(max-width:560px){table{font-size:14px}th,td{padding:6px 8px}}
"""


def lesson_files(root=TUTORIAL):
    return sorted(root.glob(LESSON_GLOB))


def render(md_path, prev_md, next_md):
    lines = md_path.read_text(encoding="utf-8").splitlines()
    # The Markdown's own navigation line ("[Overview](index.html) · **L0** · ...")
    # is replaced by the page's nav bar.
    title_line = lines[0]
    body = [l for l in lines[1:] if not re.match(r"^\[(Overview|← L\d)\]\(", l)]
    title = re.sub(r"^#\s+", "", title_line)
    code = md_path.name.split("-")[0]
    nav = ['<nav class="lessons" aria-label="Lessons">', '<a href="index.html">Overview</a>']
    nav.append(f'<span class="here">{code}</span>')
    nav.append('<span class="spacer"></span>')
    if prev_md:
        nav.append(f'<a href="{prev_md.stem}.html">← {prev_md.name.split("-")[0]}</a>')
    if next_md:
        nav.append(f'<a href="{next_md.stem}.html">{next_md.name.split("-")[0]} →</a>')
    nav.append("</nav>")
    nav_html = "".join(nav)
    return (
        "<!doctype html>\n"
        '<html lang="en"><head>\n<meta charset="utf-8">\n'
        '<meta name="viewport" content="width=device-width,initial-scale=1">\n'
        f"<!-- Generated from {md_path.name} by tools/tutorial_html.py. Edit the Markdown, then rerun. -->\n"
        f"<title>{html.escape(title)}</title>\n<style>{STYLE}</style>\n</head><body>\n"
        f'<div class="wrap">\n{nav_html}\n<article>\n<h1>{inline(title)}</h1>\n'
        f"{blocks(body)}\n</article>\n{nav_html}\n"
        f'<footer>Generated from <code>{md_path.name}</code>. '
        "Commands and outputs are kept in the Markdown; this page is rebuilt from it.</footer>\n"
        "</div>\n</body></html>\n")


def build(root=TUTORIAL):
    """{html path: content} for every lesson."""
    files = lesson_files(root)
    out = {}
    for k, md in enumerate(files):
        prev_md = files[k - 1] if k > 0 else None
        next_md = files[k + 1] if k + 1 < len(files) else None
        out[md.with_suffix(".html")] = render(md, prev_md, next_md)
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="report pages that are missing or out of date")
    ap.add_argument("--root", default=str(TUTORIAL), help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    pages = build(Path(a.root))
    if not pages:
        print(f"tutorial_html: no lessons in {a.root}", file=sys.stderr)
        return 1
    if a.check:
        stale = [p for p, c in pages.items() if not p.exists() or p.read_text(encoding="utf-8") != c]
        for p in stale:
            print(f"tutorial_html: out of date: {p.name} (run python3 tools/tutorial_html.py)")
        return 1 if stale else 0
    for p, c in pages.items():
        p.write_text(c, encoding="utf-8")
        print(f"tutorial_html: wrote {p.relative_to(REPO)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
