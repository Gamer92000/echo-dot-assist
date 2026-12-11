#!/usr/bin/env python3
"""tools/wiki.py: docs/wiki/ as it is (every link resolves), and the checker and converter on pages made up here:
broken links and anchors found, links turned into the wiki's and GitHub's, code left alone."""
import importlib.util
import os
import re
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
spec = importlib.util.spec_from_file_location("wiki", os.path.join(ROOT, "tools", "wiki.py"))
wiki = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wiki)

fails = 0


def ok(cond, what):
    global fails
    if not cond:
        fails += 1
        print(f"FAIL {what}")


# GitHub's anchors
for heading, want in [("The clock is wrong, certificates are \"not yet valid\"", "the-clock-is-wrong-certificates-are-not-yet-valid"),
                      ("What each model's page covers", "what-each-models-page-covers"),
                      ("Thread and Zigbee (Echo 4)", "thread-and-zigbee-echo-4"),
                      ("hassmic.conf", "hassmicconf"),
                      ("`FAILED busy ...` from `ota-push.sh`", "failed-busy--from-ota-pushsh"),
                      ("**Bold** and [a link](x.md)", "bold-and-a-link"),
                      ("snake_case stays", "snake_case-stays")]:
    ok(wiki.slug(heading) == want, f"slug({heading!r}) = {wiki.slug(heading)!r}, want {want!r}")

for heading, want in [("The `-w remote` mode", "the--w-remote-mode"),
                      ("`devices/<codename>/` layout", "devicescodename-layout"),
                      ("`__init__` hooks", "__init__-hooks"),
                      ("Q&amp;A", "qa")]:
    ok(wiki.slug(heading) == want, f"slug({heading!r}) = {wiki.slug(heading)!r}, want {want!r}")

# headings: code in them, setext, none from a code span's '#' or a fence
hs = wiki.headings("## The `-w` mode\n\nrun `make` # not a heading\n\nSetext one\n===\n\n```\n# in a fence\n```\n"
                   "- a list item\n---\n")
ok(hs == ["The `-w` mode", "Setext one"], f"headings: {hs}")


def targets(text):
    return [t for _, t, _, _ in wiki.links(text)]


# links in the file's order, each once, whatever their form (the targets' offsets are the text's own)
for text, want in [
    ("[g]: ../GUIDE.md\n\nsee [home](Home.md) and [g]\n", ["../GUIDE.md", "Home.md"]),
    ("see [the `-w remote` mode](FAQ.md#x)\n", ["FAQ.md#x"]),
    ("a ` b\n\n[faq](FAQ.md)\n\nc ` d\n", ["FAQ.md"]),
    ("[faq](FAQ.md 'The FAQ') [faq](FAQ.md (The FAQ)) [x](<a b.md>)\n", ["FAQ.md", "FAQ.md", "a b.md"]),
    ("[![fig](../img/x.svg)](FAQ.md)\n", ["../img/x.svg", "FAQ.md"]),
    ("[^1]: Measured on a Dot 3.\n[x]: <../GUIDE.md>\n", ["../GUIDE.md"]),
    ("`[not](A.md)` and \\`[yes](B.md)\\`\n", ["B.md"]),
    ("```\n[no](A.md)\n```\n[yes](B.md)\n", ["B.md"]),
]:
    got = targets(text)
    ok(got == want, f"links({text!r}) = {got}, want {want}")
    for _, t, a, b in wiki.links(text):
        ok(text[a:b] == t, f"links({text!r}): {t!r} not at {a}:{b}")

# the real pages, and every link to them from elsewhere in the repository
errors = wiki.check() + wiki.check_urls()
ok(not errors, "docs/wiki/: " + "; ".join(errors))

# made-up pages: the module's folder pointed at a temporary one inside the repository (repo links resolve from it)
with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build") if os.path.isdir(os.path.join(ROOT, "build")) else ROOT) as tmp:
    d = os.path.join(tmp, "a", "wiki")                     # two levels down, as docs/wiki is
    os.makedirs(d)

    def page(name, text):
        with open(os.path.join(d, name), "w") as f:
            f.write(text)

    up = os.path.relpath(ROOT, d)                          # from the page to the repository's root
    page("Home.md", "# Home\n\n[A](A-page.md) [self](#home)\n")
    page("_Sidebar.md", "[A](A-page.md)\n")
    page("_Footer.md", f"[source]({up}/docs/wiki)\n")
    page("A-page.md",
         "# A page\n\n## Second part\n\n"
         "[home](Home.md#home) [part](#second-part) [guide]({up}/docs/GUIDE.md#voice) [ext](https://example.com/x.md)\n"
         f"![fig]({up}/docs/img/ring-light.svg)\n"
         f'<picture>\n  <source media="(prefers-color-scheme: dark)" srcset="{up}/docs/img/ring-dark.svg">\n'
         f'  <img alt="The ring" src="{up}/docs/img/ring-light.svg">\n</picture>\n\n'
         '`<img src="nowhere.png">`\n\n'
         f"[ref]: {up}/README.md#install\n\n"
         "`[not a link](Nowhere.md)`\n\n```\n[nor this](Nowhere.md)\n```\n".replace("{up}", up))
    wiki.WIKI = d
    wiki._anchor_cache.clear()
    errors = wiki.check()
    ok(not errors, "good pages: " + "; ".join(errors))

    out = os.path.join(tmp, "out")
    os.makedirs(os.path.join(out, ".git"))
    page_out = os.path.join(out, "Stale.md")
    open(page_out, "w").close()
    wiki.build(out, "owner/repo", "main")
    ok(not os.path.exists(page_out), "build: a page no longer in the source is removed")
    ok(os.path.isdir(os.path.join(out, ".git")), "build: .git kept")
    a = open(os.path.join(out, "A-page.md")).read()
    ok("](Home#home)" in a, "build: a page's link loses .md")
    ok("](#second-part)" in a, "build: an anchor in the page stays")
    ok("](https://github.com/owner/repo/blob/main/docs/GUIDE.md#voice)" in a, "build: a repository file: blob URL")
    ok("](https://github.com/owner/repo/raw/main/docs/img/ring-light.svg)" in a, "build: an image: raw URL")
    ok("[ref]: https://github.com/owner/repo/blob/main/README.md#install" in a, "build: a reference definition")
    ok('srcset="https://github.com/owner/repo/raw/main/docs/img/ring-dark.svg"' in a
       and 'src="https://github.com/owner/repo/raw/main/docs/img/ring-light.svg"' in a, "build: a <picture>: raw URLs")
    ok('`<img src="nowhere.png">`' in a, "build: HTML in code untouched")
    ok("](https://example.com/x.md)" in a, "build: an external link untouched")
    ok("`[not a link](Nowhere.md)`" in a and "[nor this](Nowhere.md)\n```" in a, "build: code untouched")
    conv = wiki.convert("A-page.md", f"[g]: {up}/docs/GUIDE.md\n\nsee [home](Home.md) and [g]\n", "o/r", "main")
    ok(conv == "[g]: https://github.com/o/r/blob/main/docs/GUIDE.md\n\nsee [home](Home) and [g]\n",
       f"convert: a reference definition first: {conv!r}")
    f = open(os.path.join(out, "_Footer.md")).read()
    ok("](https://github.com/owner/repo/tree/main/docs/wiki)" in f, "build: a folder: tree URL")

    # links to the wiki from elsewhere in the repository
    other = os.path.join(tmp, "other.md")
    with open(other, "w") as o:
        w = "https://github.com/Gamer92000/" + "echo-dot-assist/wiki"      # in two: this file is checked too
        o.write(f"{w}/A-page#second-part ok\n{w} home\n{w}/A-page#nowhere\n{w}/Missing\n")
    real_files = wiki.repo_files
    wiki.repo_files = lambda: [os.path.relpath(other, ROOT)]
    errors = wiki.check_urls()
    wiki.repo_files = real_files
    ok(len(errors) == 2 and "#nowhere" in errors[0] and "no such page" in errors[1], f"check_urls: {errors}")

    # each kind of mistake
    for name, text, want in [
        ("A-page.md", "# A page\n[x](Missing.md)\n", "no such page"),
        ("A-page.md", "# A page\n[x](Home.md#nowhere)\n", "no heading for #nowhere"),
        ("A-page.md", "# A page\n[x](#nowhere)\n", "no heading for #nowhere"),
        ("A-page.md", f"# A page\n[x]({up}/docs/NOPE.md)\n", "no such file"),
        ("A-page.md", f"# A page\n[x]({up}/docs/GUIDE.md#nowhere)\n", "no heading for #nowhere in docs/GUIDE.md"),
        ("A-page.md", f"# A page\n[x]({up}/../outside)\n", "outside the repository"),
        ("A-page.md", "# A page\n[[Home]]\n", "wiki syntax"),
        ("A-page.md", f'# A page\n<a href="{up}/docs/GUIDE.md">g</a>\n', "only <img src>"),
        ("A-page.md", f'# A page\n<img src="{up}/docs/img/nope.svg">\n', "no such file"),
        ("A-page.md", f'# A page\n<picture><source srcset="{up}/docs/img/a.svg 2x"></picture>\n', "only <img src>"),
        ("A-page.md", f'# A page\n<img src="{up}/docs/img">\n', "an image that is a folder"),
        ("A-page.md", "# A page\n[x](Home.md 'title') [y](Missing.md 'title')\n", "no such page"),
        ("Lost.md", "# Lost\n", "not in _Sidebar.md"),
        ("bad name.md", "# x\n[a](Home.md)\n", "letters, digits and dashes"),
    ]:
        keep = None
        if os.path.exists(os.path.join(d, name)):
            keep = open(os.path.join(d, name)).read()
        page(name, text)
        if name == "bad name.md":
            with open(os.path.join(d, "_Sidebar.md"), "a") as s:
                s.write("[b](bad%20name.md)\n")
        wiki._anchor_cache.clear()
        errors = wiki.check()
        ok(any(want in e for e in errors), f"{text.strip()!r}: wanted {want!r}, got {errors}")
        if keep is None:
            os.remove(os.path.join(d, name))
        else:
            page(name, keep)
        page("_Sidebar.md", "[A](A-page.md)\n")

print("wiki: " + ("ok" if not fails else f"{fails} failed"))
sys.exit(1 if fails else 0)
