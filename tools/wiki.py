#!/usr/bin/env python3
"""The GitHub wiki, made from docs/wiki/ (stdlib only).

The pages are written in the repository, reviewed like code, and published to the repository's wiki by
.github/workflows/wiki.yml on every push to main that touches them: the wiki is a copy, and an edit made there is
overwritten by the next publish.

  tools/wiki.py check                     every link of every page resolves, every page is in the sidebar, and
                                          every link to the wiki from elsewhere in the repository names a page and
                                          heading that are there
  tools/wiki.py build <dir> [--repo o/r] [--ref main]
                                          the pages as the wiki takes them, into <dir> (its other files removed,
                                          .git kept)

Links are written as they work in the repository, so the pages read right on GitHub's file view too:
  [Wake word end](Wake-word-end.md#anchor)      another page of the wiki: becomes Wake-word-end#anchor
  [the guide](../GUIDE.md#voice)                a file of the repository: becomes https://github.com/<repo>/blob/<ref>/...
  ![figure](../img/x.svg)                       an image of the repository: becomes .../raw/<ref>/...
  <picture><source media="(prefers-color-scheme: dark)" srcset="img/x-dark.png">
           <img alt="..." src="img/x-light.png"></picture>
                                                a figure in light and dark: both become raw URLs
Wiki syntax ([[Page]]) is refused: it does not read in the repository.
"""
import argparse
import html
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WIKI = os.path.join(ROOT, "docs", "wiki")
SPECIAL = ("_Sidebar.md", "_Footer.md")
PAGE_NAME = re.compile(r"^_?[A-Za-z0-9][A-Za-z0-9-]*\.md$")
# [text](target "title"): the target in <...> (spaces allowed) or bare; a title in "", '' or (); the text may hold
# one level of brackets ([![fig](x.svg)](Page.md): the image is found by a second look into the text)
LINK = re.compile(r"""(!?)\[((?:[^\[\]\n]|\[[^\[\]\n]*\])*)\]\(\s*(?:<([^>\n]*)>|([^)\s<]*))"""
                  r"""(?:\s+(?:"[^"\n]*"|'[^'\n]*'|\([^)\n]*\)))?\s*\)""")
REFDEF = re.compile(r"^ {0,3}\[(?!\^)[^\]\n]+\]:[ \t]*(?:<([^>\n]*)>|(\S+))", re.M)   # [^1]: is a footnote
# an HTML reference: <img src> and <source srcset> (a <picture>'s light and dark figure) are images, checked and
# converted as ![](...) is; any other (<a href>, <video src>) is refused where relative
HTML_REF = re.compile(r"<(img|a|source|video|audio)\b[^>]*?\b(src|href|srcset)\s*=\s*[\"']([^\"']+)", re.I)
FENCE = re.compile(r"^( {0,3})(```+|~~~+)")
# an inline code span: backticks not escaped, closed by as many, never across a blank line
CODE = re.compile(r"(?<![\\`])(`+)(?!`)((?:(?!\n[ \t]*\n).)+?)(?<!`)\1(?!`)", re.S)
MASK = "\x01"


def pages():
    return sorted(f for f in os.listdir(WIKI) if f.endswith(".md"))


def mask_fences(text):
    """The text with every fenced code block's characters but newlines masked: offsets and lines stay."""
    out, fence = [], None
    for line in text.splitlines(keepends=True):
        m = FENCE.match(line)
        if fence is None and m:
            fence = m.group(2)[0] * len(m.group(2)); out.append(re.sub(r"[^\n]", MASK, line))
        elif fence is not None:
            out.append(re.sub(r"[^\n]", MASK, line))
            if m and m.group(2).startswith(fence) and not line[m.end():].strip():
                fence = None
        else:
            out.append(line)
    return "".join(out)


def mask_code(text):
    """mask_fences, and inline code spans masked too (same length): what is left are Markdown's own links."""
    return CODE.sub(lambda m: MASK * len(m.group(0)), mask_fences(text))


def slug(heading):
    """GitHub's anchor for a heading: its text, lower case, punctuation dropped, spaces as dashes.  A code span's
    content counts as written; elsewhere links count by their text, and tags and emphasis are markup."""
    parts, pos = [], 0
    for m in CODE.finditer(heading):
        parts.append((False, heading[pos:m.start()])); parts.append((True, m.group(2))); pos = m.end()
    parts.append((False, heading[pos:]))
    out = []
    for code, t in parts:
        if not code:
            t = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", t)           # links: their text
            t = re.sub(r"<[^>]+>", "", t)                                # tags
            t = html.unescape(t).replace("*", "").replace("~", "")
            t = re.sub(r"(?<![A-Za-z0-9])_+|_+(?![A-Za-z0-9])", "", t)  # emphasis underscores, not snake_case
        out.append(t)
    t = "".join(out).strip().lower()
    t = re.sub(r"[^\w\- ]", "", t)
    return t.replace(" ", "-")


def headings(text):
    """The headings' texts, in order: ATX (# ...) and setext (a line over === or ---), outside fences."""
    lines = mask_fences(text).split("\n")
    out = []
    for i, line in enumerate(lines):
        if MASK in line:
            continue
        m = re.match(r"^ {0,3}#{1,6}(?:[ \t]+(.*?))?(?:[ \t]+#+)?[ \t]*$", line)
        if m:
            out.append(m.group(1) or ""); continue
        if (i + 1 < len(lines) and line.strip() and not line.startswith((" " * 4, "\t"))
                and re.match(r"^ {0,3}(=+|-+)[ \t]*$", lines[i + 1])
                and not re.match(r"^ {0,3}([-*+]|\d+[.)]|>|\|)", line)):
            out.append(line.strip())
    return out


def anchors(path):
    """Every anchor a Markdown file has: its headings (repeats numbered as GitHub does) and explicit ids."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    seen, out = {}, set()
    for h in headings(text):
        s = slug(h)
        n = seen.get(s, 0); seen[s] = n + 1
        out.add(s if n == 0 else f"{s}-{n}")
    for m in re.finditer(r"<a\s+(?:id|name)=\"([^\"]+)\"", mask_code(text)):
        out.add(m.group(1))
    return out


_anchor_cache = {}


def has_anchor(path, anchor):
    if path not in _anchor_cache:
        _anchor_cache[path] = anchors(path)
    return anchor.lower() in _anchor_cache[path] or anchor in _anchor_cache[path]


def external(target):
    return re.match(r"^[a-z][a-z0-9+.-]*:", target, re.I) is not None


def resolve(page, target):
    """(kind, where, anchor, error): kind 'self' | 'page' | 'repo' | 'url'."""
    if external(target):
        return "url", target, None, None
    path, _, anchor = target.partition("#")
    if not path:
        return "self", page, anchor, None
    if path.startswith("/"):
        return None, None, None, "a path from the root: write it relative to docs/wiki/"
    full = os.path.normpath(os.path.join(WIKI, path))
    if os.path.relpath(full, ROOT).startswith(".."):
        return None, None, None, "outside the repository"
    if os.path.dirname(full) == WIKI and full.endswith(".md"):
        if not os.path.isfile(full):
            return None, None, None, "no such page"
        return "page", os.path.basename(full), anchor, None
    if not os.path.exists(full):
        return None, None, None, "no such file in the repository"
    return "repo", os.path.relpath(full, ROOT).replace(os.sep, "/"), anchor, None


def links(text):
    """(is_image, target, start, end) of every link outside code, reference definitions included, in the file's
    order; start and end are the target's place in the text."""
    m_text = mask_code(text)
    found = []

    def scan(lo, hi):
        for m in LINK.finditer(m_text, lo, hi):
            g = 3 if m.group(3) is not None else 4
            found.append((m.group(1) == "!", text[m.start(g):m.end(g)], m.start(g), m.end(g)))
            if "](" in m.group(2):                                   # [![fig](x.svg)](Page.md)
                scan(m.start(2), m.end(2))

    scan(0, len(m_text))
    for m in HTML_REF.finditer(m_text):
        if image_tag(m):
            found.append((True, text[m.start(3):m.end(3)], m.start(3), m.end(3)))
    for m in REFDEF.finditer(m_text):
        g = 1 if m.group(1) is not None else 2
        found.append((False, text[m.start(g):m.end(g)], m.start(g), m.end(g)))
    found.sort(key=lambda f: f[2])
    out, last = [], -1
    for f in found:                                                  # a span counted once
        if f[2] >= last:
            out.append(f); last = f[3]
    return out


def image_tag(m):
    """An HTML_REF match that is an image: <img src=...>, or <source srcset=...> with one address (no sizes)."""
    tag, attr, value = m.group(1).lower(), m.group(2).lower(), m.group(3)
    return (tag, attr) in (("img", "src"), ("source", "srcset")) and not re.search(r"[\s,]", value.strip())


def check():
    errors = []
    names = pages()
    for name in names:
        if not PAGE_NAME.match(name):
            errors.append(f"{name}: a page's name is letters, digits and dashes (the wiki's URL)")
        if name.startswith("_") and name not in SPECIAL:
            errors.append(f"{name}: only {', '.join(SPECIAL)} start with _")
    for name in ("Home.md",) + SPECIAL:
        if name not in names:
            errors.append(f"{name} is missing")
    linked = set()
    for name in names:
        path = os.path.join(WIKI, name)
        with open(path, encoding="utf-8") as f:
            text = f.read()
        masked = mask_code(text)
        if re.search(r"\[\[[^\]\n]+\]\]", masked):
            errors.append(f"{name}: wiki syntax [[...]]: write [text](Page.md)")
        for m in HTML_REF.finditer(masked):
            if not image_tag(m) and not external(m.group(3)) and not m.group(3).startswith("#"):
                line = text.count("\n", 0, m.start()) + 1
                errors.append(f"{name}:{line}: {m.group(3)}: only <img src> and <source srcset> (one address) are "
                              "checked and converted: write Markdown, or a full URL")
        for image, target, start, _ in links(text):
            line = text.count("\n", 0, start) + 1
            if not target:
                errors.append(f"{name}:{line}: empty link"); continue
            kind, where, anchor, err = resolve(name, target)
            if err:
                errors.append(f"{name}:{line}: {target}: {err}"); continue
            if kind == "page":
                linked.add(where)
                if image:
                    errors.append(f"{name}:{line}: {target}: an image that is a page")
            if image and kind == "repo" and os.path.isdir(os.path.join(ROOT, where)):
                errors.append(f"{name}:{line}: {target}: an image that is a folder")
            if anchor and kind in ("self", "page"):
                if not has_anchor(os.path.join(WIKI, where), anchor):
                    errors.append(f"{name}:{line}: {target}: no heading for #{anchor}")
            elif anchor and kind == "repo" and where.endswith(".md"):
                if not has_anchor(os.path.join(ROOT, where), anchor):
                    errors.append(f"{name}:{line}: {target}: no heading for #{anchor} in {where}")
    with open(os.path.join(WIKI, "_Sidebar.md"), encoding="utf-8") as f:
        side = {r[1] for r in (resolve("_Sidebar.md", t) for _, t, _, _ in links(f.read())) if r[0] == "page"}
    for name in names:
        if name not in SPECIAL and name != "Home.md" and name not in side:
            errors.append(f"{name}: not in _Sidebar.md (every page is reachable from it)")
    return errors


# a link to the wiki from anywhere else in the repository (README, issue forms, the guide, code): checked too, so a
# page renamed or a heading changed never leaves one behind.  Forks link to this repository's wiki as well.
WIKI_URL = re.compile(r"https://github\.com/Gamer92000/echo-dot-assist/wiki(?:/([A-Za-z0-9_-]+))?(?:#([A-Za-z0-9_-]+))?")


def repo_files():
    """The repository's tracked and new text files (git ls-files), docs/wiki/ itself left out."""
    try:
        out = subprocess.run(["git", "-C", ROOT, "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                             capture_output=True, check=True).stdout.decode()
    except (OSError, subprocess.CalledProcessError):
        return []
    wiki = os.path.relpath(WIKI, ROOT).replace(os.sep, "/") + "/"
    return [f for f in out.split("\0") if f and not f.startswith(wiki)]


def check_urls():
    errors = []
    for rel in repo_files():
        path = os.path.join(ROOT, rel)
        try:
            with open(path, encoding="utf-8") as f:
                text = f.read()
        except (OSError, UnicodeDecodeError):
            continue
        if "echo-dot-assist/wiki" not in text:
            continue
        for m in WIKI_URL.finditer(text):
            page, anchor = m.group(1) or "Home", m.group(2)
            line = text.count("\n", 0, m.start()) + 1
            if not os.path.isfile(os.path.join(WIKI, page + ".md")):
                errors.append(f"{rel}:{line}: {m.group(0)}: no such page in docs/wiki/")
            elif anchor and not has_anchor(os.path.join(WIKI, page + ".md"), anchor):
                errors.append(f"{rel}:{line}: {m.group(0)}: no heading for #{anchor}")
    return errors


def convert(name, text, repo, ref):
    out, last = [], 0
    for image, target, start, end in links(text):
        kind, where, anchor, err = resolve(name, target)
        if err or kind == "url":
            continue
        frag = f"#{anchor}" if anchor else ""
        if kind == "self":
            new = frag
        elif kind == "page":
            new = where[:-3] + frag
        else:
            full = os.path.join(ROOT, where)
            how = "raw" if image else ("tree" if os.path.isdir(full) else "blob")
            new = f"https://github.com/{repo}/{how}/{ref}/{where}{frag}"
        out.append(text[last:start]); out.append(new); last = end
    out.append(text[last:])
    return "".join(out)


def build(dest, repo, ref):
    os.makedirs(dest, exist_ok=True)
    for f in os.listdir(dest):
        if f == ".git":
            continue
        p = os.path.join(dest, f)
        shutil.rmtree(p) if os.path.isdir(p) and not os.path.islink(p) else os.remove(p)
    for name in pages():
        with open(os.path.join(WIKI, name), encoding="utf-8") as f:
            text = f.read()
        with open(os.path.join(dest, name), "w", encoding="utf-8") as f:
            f.write(convert(name, text, repo, ref))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check")
    b = sub.add_parser("build")
    b.add_argument("dest")
    b.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", "Gamer92000/echo-dot-assist"))
    b.add_argument("--ref", default="main")
    a = ap.parse_args()
    errors = check() + check_urls()
    for e in errors:
        print(f"wiki: {e}", file=sys.stderr)
    if errors:
        sys.exit(1)
    if a.cmd == "build":
        build(a.dest, a.repo, a.ref)
        print(f"wiki: {len(pages())} pages into {a.dest}")
    else:
        print(f"wiki: {len(pages())} pages, every link resolves")


if __name__ == "__main__":
    main()
