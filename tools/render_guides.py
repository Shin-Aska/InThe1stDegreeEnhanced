# SPDX-License-Identifier: GPL-3.0-only
"""Render the optional offline reference from the same Markdown as GitHub."""
from pathlib import Path
import argparse
import html
import re
from urllib.parse import unquote, urlsplit
from zipfile import ZipFile, ZIP_DEFLATED

from bs4 import BeautifulSoup
from markdown_it import MarkdownIt

ROOT = Path(__file__).resolve().parent.parent
REPO = "https://github.com/Shin-Aska/InThe1stDegreeEnhanced"
PAGES = {
    "docs/playing.md": ("index.html", "Player guide"),
    "docs/ai-remastered.md": ("filters.html", "Graphics"),
    "docs/disc-profile.md": ("case.html", "Disc profile · spoilers"),
    "docs/building.md": ("building.html", "Building"),
    "THIRD_PARTY.md": ("credits.html", "Credits"),
}

STYLE = """
*{box-sizing:border-box}
html{scroll-padding-top:1.5rem;color-scheme:dark;background:#10161b}
body{margin:0;color:#e6e9e9;font:17px/1.65 system-ui,sans-serif}
header{background:#060a0d;border-bottom:1px solid #aa7835}
main,nav{max-width:980px;margin:auto;padding:20px 34px}
nav,nav div{display:flex;align-items:center;gap:8px 22px;flex-wrap:wrap}
nav strong{font:600 19px Georgia,serif;color:#ffcb78}
nav div{width:100%;font-size:15px}
nav a{text-decoration:none}
a{color:#86d3ec;text-underline-offset:3px}
a:hover,a[aria-current]{color:#ffcb78;text-decoration:underline}
h1,h2,h3,h4{color:#ffdb97;line-height:1.24;text-wrap:balance}
h1,h2{font-family:Georgia,serif;font-weight:500}
h1{font-size:clamp(30px,5vw,46px);margin:18px 0}
h2{font-size:31px;border-top:1px solid #42464a;padding-top:24px;margin-top:45px}
h3{margin-top:32px;font-size:1.25rem}
strong{color:#fff3d4}li{margin:7px 0}
p,li,td,th{overflow-wrap:anywhere}
code{font-size:.89em;background:#1e2b34;padding:.1em .3em;border-radius:4px}
pre{overflow:auto;background:#1e2b34;padding:12px 16px}
pre code{padding:0}
figure{margin:16px 0;overflow:auto}
table{width:100%;border-collapse:collapse;font-size:15px;text-align:left}
th{background:#222f37;color:#ffdb97}
td,th{padding:10px 12px;border:1px solid #3f4a51;vertical-align:top}
tr:nth-child(even){background:#172128}
img{display:block;max-width:100%;height:auto;margin:auto}
main img{border:1px solid #715435}
table:has(img){table-layout:fixed}
@media(max-width:600px){main,nav{padding:14px 16px}body{font-size:16px}nav div{gap:4px 14px}
td,th{padding:6px}table:not(:has(img)){min-width:440px}ol,ul{padding-left:22px}}
@media print{html,body{background:white;color:black}header{display:none}
h1,h2,h3,strong,a,th{color:black}td,th,code,pre,tr:nth-child(even){background:white}}
"""


def render(source, version):
    md = MarkdownIt("commonmark", {"html": True}).enable("table")
    soup = BeautifulSoup(md.render((ROOT / source).read_text(encoding="utf-8")), "html.parser")
    for h in soup.find_all(re.compile(r"^h[1-6]$")):
        h["id"] = re.sub(r"[^\w -]", "", h.get_text().lower()).strip().replace(" ", "-")
    for image in soup.find_all("img"):
        if image["src"].startswith("https://"):
            # Avoid fetching the online build badge when opening the local manual.
            image.parent.decompose()
            continue
        if image.parent.name != "a":
            image.wrap(soup.new_tag("a", href=image["src"]))
    for anchor in soup.find_all("a"):
        url = urlsplit(anchor["href"])
        if url.scheme or not url.path:
            continue
        path = (ROOT / source).parent / unquote(url.path)
        dest = path.resolve().relative_to(ROOT).as_posix()
        if dest in PAGES:
            target = PAGES[dest][0]
        elif dest.startswith("docs/images/"):
            target = dest.removeprefix("docs/")
        else:
            target = f"{REPO}/blob/main/{dest}"
        anchor["href"] = target + ("#" + url.fragment if url.fragment else "")
    for table in soup.find_all("table"):
        table.wrap(soup.new_tag("figure"))
    links = []
    for doc, (filename, name) in PAGES.items():
        current = ' aria-current="page"' if doc == source else ""
        links.append(f'<a href="{filename}"{current}>{name}</a>')
    title = html.escape(soup.h1.get_text())
    return f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title><link rel="stylesheet" href="guide.css"></head>
<body><header><nav><img width="40" height="40" style="margin:0" alt="" src="icon.svg">
<strong>In the 1st Degree Enhanced · {version}</strong><div>{''.join(links)}</div></nav></header>
<main>{soup}</main></body></html>"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    version = re.search(r"project\(InThe1stDegreeEnhanced VERSION ([0-9.]+)",
                        (ROOT / "CMakeLists.txt").read_text()).group(1)
    args.output.mkdir(parents=True, exist_ok=True)
    name = f"InThe1stDegreeEnhanced-{version}-Guides"
    with ZipFile(args.output / (name + ".zip"), "w", ZIP_DEFLATED) as archive:
        archive.writestr(f"{name}/guide.css", STYLE)
        archive.write(ROOT / "packaging/inthe1stdegree.svg", f"{name}/icon.svg")
        for image in sorted((ROOT / "docs/images").glob("*.png")):
            archive.write(image, f"{name}/images/{image.name}")
        for doc, (filename, _) in PAGES.items():
            archive.writestr(f"{name}/{filename}", render(doc, version))


if __name__ == "__main__":
    main()
