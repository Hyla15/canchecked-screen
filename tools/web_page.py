# The web page as the firmware holds it, from web/ as it is in the repository: used by tools/embed_assets.py. The mock
# server does the same in tools/web_page.mjs, and test/js/web_page.test.mjs compares the two: change both.
#
#  - Every file but index.html is asked for under /v/<build>/, a fingerprint of the whole page. Relative imports keep it by
#    themselves. So a browser may keep those files for good, and a page never gets files of other software than its own.
#  - index.html gets that build in its addresses, and two lists that come from the imports in the files:
#    <link rel="modulepreload"> for every file the page starts with, so that a browser does not find them one after the
#    other; and for each import("...") in those a <meta name="later">, with the files it needs besides them. In steps, with
#    commas between them: what a file imports is always in an earlier step, so no import ever waits for another
#    (web/js/model/later.js says why).
#
# Run it by itself to see the result: python tools/web_page.py [folder]

import hashlib
import json
import os
import posixpath
import re
import sys

TYPES = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".json": "application/json",
    ".svg": "image/svg+xml",
    ".png": "image/png",
    ".ico": "image/x-icon",
    ".webmanifest": "application/manifest+json",
    ".txt": "text/plain; charset=utf-8",
}

INDEX = "/index.html"
START = "/js/app.js"

STATIC_IMPORT = re.compile(r"""^(?:import|export)\b[^'";]*?\bfrom\s*['"]([^'"]+)['"]|^import\s*['"]([^'"]+)['"]""", re.M)
LATER_IMPORT = re.compile(r"""\bimport\(\s*['"](\.[^'"]*/[^'"]+)['"]\s*\)""")
ADDRESS = re.compile(r"""\b(href|src)="/(js|css)/""")


# { path: content } of what is under `folder`, sorted by path. What starts with a dot or has another extension is not of the page.
def files_in(folder):
    found = {}
    for where, folders, names in os.walk(folder):
        folders[:] = [d for d in folders if not d.startswith(".")]
        for name in names:
            if name.startswith(".") or os.path.splitext(name)[1].lower() not in TYPES:
                continue
            full = os.path.join(where, name)
            with open(full, "rb") as fh:
                found["/" + os.path.relpath(full, folder).replace(os.sep, "/")] = fh.read()
    return dict(sorted(found.items()))


def fingerprint(files):
    h = hashlib.sha256()
    for path, content in files.items():
        h.update(("%s %s\n" % (path, hashlib.sha256(content).hexdigest())).encode("utf-8"))
    return h.hexdigest()[:12]


# The files that `path` imports with `pattern`, in their order.
def imports_of(files, path, pattern):
    out = []
    for m in pattern.finditer(files[path].decode("utf-8")):
        name = next(g for g in m.groups() if g)
        to = posixpath.normpath(posixpath.join(posixpath.dirname(path), name))
        if to not in files:
            raise RuntimeError("web%s imports %s, which is not there" % (path, name))
        if to not in out:
            out.append(to)
    return out


# `path` and everything it needs to run, the nearest first.
def needed_by(files, path):
    out = [path]
    for f in out:
        out += [i for i in imports_of(files, f, STATIC_IMPORT) if i not in out]
    return out


# What `path` needs besides `have`, in steps: a file comes after everything it imports.
def steps_to(files, path, have):
    step = {}

    def place(f, above):
        if f in above:
            raise RuntimeError("web%s imports itself, by way of others" % f)
        if f not in step:
            below = [place(i, above + [f]) for i in imports_of(files, f, STATIC_IMPORT) if i not in have]
            step[f] = 1 + max(below, default=-1)
        return step[f]

    last = place(path, [])
    return [sorted(f for f in step if step[f] == n) for n in range(last + 1)]


def index_of(files, build):
    first = needed_by(files, START)
    lines = ['<link rel="modulepreload" href="%s">' % f for f in first]
    for f in first:
        for tab in imports_of(files, f, LATER_IMPORT):
            steps = ",".join(" ".join(step) for step in steps_to(files, tab, first))
            lines.append('<meta name="later" content="%s">' % steps)
    html = files[INDEX].decode("utf-8")
    if html.count("</head>") != 1:
        raise RuntimeError("web%s needs one </head>, to put the lists before" % INDEX)
    html = html.replace("</head>", "\n".join(lines) + "\n</head>")
    return ADDRESS.sub(r'\1="/v/%s/\2/' % build, html).encode("utf-8")


# (build, { path: content }): the paths without /v/<build>, and index.html as it is sent.
def read_page(folder):
    files = files_in(folder)
    build = fingerprint(files)
    files[INDEX] = index_of(files, build)
    return build, files


def type_of(path):
    return TYPES[posixpath.splitext(path)[1].lower()]


if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    page_build, page = read_page(sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "web"))
    # For the test, that has no Python: every file's fingerprint, and index.html whole.
    print(json.dumps({
        "build": page_build,
        "files": {p: [type_of(p), hashlib.sha256(c).hexdigest()] for p, c in page.items()},
        "index": page[INDEX].decode("utf-8"),
    }))
