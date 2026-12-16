#!/usr/bin/env python3
# Copyright (c) 2026 MidiShip
# SPDX-License-Identifier: AGPL-3.0-or-later
# Markdown -> PDF via Google Chrome headless. Simple Markdown: headings, lists, code, bold, images.
# Usage: make_pdf.py [src.md] [out.pdf] [lang] [subtitle]   (default: README.md -> docs/USER_GUIDE.pdf, English)
import html, re, subprocess, sys, os, base64

here = os.path.dirname(os.path.abspath(__file__))
args = sys.argv[1:] + [None] * 4
SRC = args[0] or "README.md"
OUT = args[1] or os.path.join("docs", "USER_GUIDE.pdf")
LANG = args[2] or "en"
SUBTITLE = args[3] or "User guide"
src = open(os.path.join(here, SRC), encoding="utf-8").read()
src = re.sub(r'<img src="([^"]+)" alt="([^"]*)"[^>]*>', r"![\2](\1)", src)   # HTML <img> -> Markdown image

def img_data(path):
    p = os.path.join(here, re.sub(r"^(\.\./)+", "", path))   # paths relative to the repository root
    return "data:image/png;base64," + base64.b64encode(open(p, "rb").read()).decode() if os.path.exists(p) else path

def inline(t):
    t = html.escape(t, quote=False)
    t = re.sub(r"!\[([^\]]*)\]\(([^)]+)\)", lambda m: f'<img alt="{m[1]}" src="{img_data(m[2])}" class="shot">', t)
    t = re.sub(r"`([^`]+)`", r"<code>\1</code>", t)
    t = re.sub(r"\*\*([^*]+)\*\*", r"<b>\1</b>", t)
    t = re.sub(r"(?<![\w*])\*([^*\s][^*]*)\*(?!\w)", r"<i>\1</i>", t)
    return t

out, para, stack, code = [], [], [], None
def flush():
    global para
    if para: out.append("<p>" + inline(" ".join(para)) + "</p>"); para = []
def close_lists(level=-1):
    while stack and stack[-1][0] > level:
        out.append(f"</{stack.pop()[1]}>")

for line in src.splitlines():
    if code is not None:
        if line.startswith("```"): out.append("<pre>" + html.escape("\n".join(code)) + "</pre>"); code = None
        else: code.append(line)
        continue
    if line.startswith("```"): flush(); close_lists(); code = []; continue
    if line.startswith("|"):   # Markdown table
        flush(); close_lists()
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if all(re.fullmatch(r":?-{3,}:?", c) for c in cells): continue
        first = not out or not out[-1].endswith("</tr>")
        tagc = "th" if first else "td"
        row = "<tr>" + "".join(f"<{tagc}>{inline(c)}</{tagc}>" for c in cells) + "</tr>"
        out.append(("<table>" if first else "") + row)
        continue
    if out and out[-1].endswith("</tr>"): out[-1] += "</table>"
    m = re.match(r"^(#{1,4}) (.*)", line)
    if m: flush(); close_lists(); n = len(m[1]); out.append(f"<h{n}>{inline(m[2])}</h{n}>"); continue
    m = re.match(r"^(\s*)([*-]|\d+\.) (.*)", line)
    if m:
        flush()
        level = len(m[1]) // 2
        tag = "ol" if m[2][0].isdigit() else "ul"
        close_lists(level)
        if not stack or stack[-1][0] < level: out.append(f"<{tag}>"); stack.append((level, tag))
        out.append("<li>" + inline(m[3]) + "</li>")
        continue
    if not line.strip(): flush(); close_lists(); continue
    if stack and line.startswith("  "): out[-1] = out[-1][:-5] + " " + inline(line.strip()) + "</li>"; continue
    para.append(line.strip())
flush(); close_lists()

logo = img_data("logo.png")
doc = f"""<!DOCTYPE html><html lang="{LANG}"><head><meta charset="utf-8"><title>MidiShip Link Host</title><style>
@page {{ size: A4; margin: 16mm 15mm; }}
body {{ font: 10.5pt -apple-system, "Helvetica Neue", sans-serif; color: #1b1b1d; line-height: 1.45; }}
.cover {{ display: flex; align-items: center; gap: 14px; border-bottom: 2px solid #111; padding-bottom: 8px; margin-bottom: 10px; }}
.cover img {{ width: 64px; height: 64px; border-radius: 8px; }}
h1 {{ font-size: 22pt; margin: 0; }} h2 {{ font-size: 14pt; margin: 18px 0 6px; border-bottom: 1px solid #ccc; break-after: avoid; }}
h3 {{ font-size: 11.5pt; margin: 12px 0 4px; break-after: avoid; }}
code {{ font: 9pt Menlo, monospace; background: #f1f1f3; padding: 0 3px; border-radius: 3px; }}
pre {{ font: 9pt Menlo, monospace; background: #f1f1f3; padding: 8px; border-radius: 4px; white-space: pre-wrap; }}
img.shot {{ float: right; width: 150px; margin: 0 0 8px 14px; border-radius: 6px; }}
li {{ margin: 2px 0; }}
table {{ border-collapse: collapse; font-size: 9.5pt; margin: 6px 0; }} th, td {{ border: 1px solid #ccc; padding: 3px 5px; vertical-align: top; text-align: left; }} th {{ background: #f1f1f3; }}
</style></head><body><div class="cover"><img src="{logo}"><div><h1>MidiShip Link Host</h1>{SUBTITLE}</div></div>
{"".join(out).replace("<h1>MidiShip Link Host</h1>", "", 1)}</body></html>"""
htmlpath = os.path.join(here, "build", "USER_GUIDE.html")
os.makedirs(os.path.dirname(htmlpath), exist_ok=True)
open(htmlpath, "w", encoding="utf-8").write(doc)
chrome = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
subprocess.run([chrome, "--headless=new", "--disable-gpu", "--no-pdf-header-footer",
                "--print-to-pdf=" + os.path.join(here, OUT), "file://" + htmlpath],
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
print(OUT)
