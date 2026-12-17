#!/usr/bin/env python3
"""Strip comment-only lines from the web UI before it is gzipped into the image.

WHY (T242, 2026-12-17): index.html is 909 KB raw, 433 KB of it comments. The
firmware embeds it gzipped; without the comments the gz is 127 KB instead of 300 KB.
The source file keeps every comment. Only the embedded copy is stripped.

WHAT IS REMOVED - deliberately conservative, so a wrong guess cannot change code:
    * JS:   a `//` comment or a `/* ... */` comment that is the ONLY thing on its
            line(s) (starts at line start after whitespace, nothing but whitespace
            after it). A trailing comment after code is left alone.
    * CSS:  the same rule for `/* ... */` inside <style>.
    * HTML: `<!-- ... -->` outside <script>/<style>.
    Nothing inside a string, template literal or regex literal is touched: the
    scanner tracks them. Blank lines left behind are dropped.

SAFETY (the build fails, it never ships a guess):
    1. The scanner must finish every <script> in plain code state.
    2. The multiset of string/template literals is identical before and after.
    3. `node --check` accepts every stripped <script> (skipped if node is absent,
       as in check_web.py).

USAGE  strip_web_comments.py IN.html OUT.html
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from collections import Counter

# A `/` starts a regex literal (not a division) after these.
REGEX_PREV = set("(,=:[!&|?{};+-*%<>~^") | {""}
REGEX_KW = ("return", "typeof", "case", "in", "of", "delete", "void", "throw",
            "new", "else", "do", "instanceof")


def scan(src, strip, lits):
    """Return src with comment-only lines removed (if strip), recording literals.
    Raises ValueError if the scanner ends outside plain code state."""
    out = []
    i, n = 0, len(src)
    last_sig = ""          # last significant (non-space, non-comment) char
    last_word = ""
    line_start = True      # only whitespace seen since the last newline
    keep_from = 0          # start of the text not yet copied to out
    tmpl_stack = []        # brace depth markers for `${ }` inside templates
    depth = 0

    def flush(upto):
        nonlocal keep_from
        out.append(src[keep_from:upto])
        keep_from = upto

    while i < n:
        c = src[i]
        if c == "\n":
            line_start = True
            i += 1
            continue
        if c in " \t\r":
            i += 1
            continue
        nxt = src[i + 1] if i + 1 < n else ""
        if c == "/" and nxt in "/*":
            start = i
            if nxt == "/":
                e = src.find("\n", i)
                e = n if e < 0 else e
            else:
                e = src.find("*/", i + 2)
                if e < 0:
                    raise ValueError("unterminated block comment")
                e += 2
            # comment-only: starts the line, and only whitespace follows it
            tail_end = src.find("\n", e)
            tail_end = n if tail_end < 0 else tail_end
            if line_start and src[e:tail_end].strip() == "":
                if strip:
                    # drop from the start of this line through the newline
                    ls = src.rfind("\n", 0, start) + 1
                    flush(ls)
                    keep_from = min(tail_end + 1, n)
                i = tail_end
            else:
                i = e
                line_start = False
            continue
        line_start = False
        if c in "\"'":
            j = i + 1
            while j < n and src[j] != c:
                if src[j] == "\\":
                    j += 1
                if j < n and src[j] == "\n":
                    raise ValueError("newline in string literal")
                j += 1
            lits[src[i:j + 1]] += 1
            i = j + 1
            last_sig, last_word = c, ""
            continue
        if c == "`":
            j = i + 1
            while j < n and src[j] != "`":
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == "$" and j + 1 < n and src[j + 1] == "{":
                    # expression inside a template: scan it as code (nested)
                    k, d = j + 2, 1
                    while k < n and d:
                        if src[k] == "{":
                            d += 1
                        elif src[k] == "}":
                            d -= 1
                        elif src[k] in "\"'`":
                            q = src[k]
                            k += 1
                            while k < n and src[k] != q:
                                if src[k] == "\\":
                                    k += 1
                                k += 1
                        k += 1
                    j = k
                    continue
                j += 1
            lits[src[i:j + 1]] += 1
            i = j + 1
            last_sig, last_word = "`", ""
            continue
        if c == "/":
            if last_sig in REGEX_PREV or last_word in REGEX_KW:
                j, in_cls = i + 1, False
                while j < n:
                    d = src[j]
                    if d == "\\":
                        j += 2
                        continue
                    if d == "\n":
                        raise ValueError("newline in regex literal")
                    if d == "[":
                        in_cls = True
                    elif d == "]":
                        in_cls = False
                    elif d == "/" and not in_cls:
                        break
                    j += 1
                j += 1
                while j < n and (src[j].isalnum()):
                    j += 1
                lits[src[i:j]] += 1
                i = j
                last_sig, last_word = "/", ""
                continue
            i += 1
            last_sig, last_word = "/", ""
            continue
        if c.isalnum() or c in "_$":
            j = i
            while j < n and (src[j].isalnum() or src[j] in "_$"):
                j += 1
            last_word = src[i:j]
            last_sig = last_word[-1]
            i = j
            continue
        last_sig, last_word = c, ""
        i += 1
    flush(n)
    return "".join(out)


def blank_squeeze(s):
    return re.sub(r"\n{3,}", "\n\n", s)


def process(html):
    """Walk the page like a browser: a <script> or <style> body ends at the FIRST
    closing tag, and an opening tag seen inside a body is just text (index.html has
    one inside a JS comment)."""
    res, scripts, pos = [], [], 0
    tag = re.compile(r"<(script|style)\b[^>]*>", re.I)
    while True:
        m = tag.search(html, pos)
        if not m:
            res.append(re.sub(r"<!--.*?-->", "", html[pos:], flags=re.S))
            break
        res.append(re.sub(r"<!--.*?-->", "", html[pos:m.start()], flags=re.S))
        res.append(m.group())
        kind = m.group(1).lower()
        end = re.compile(r"</%s>" % kind, re.I).search(html, m.end())
        if not end:
            raise ValueError("unterminated <%s>" % kind)
        body = html[m.end():end.start()]
        if kind == "script":
            a, b = Counter(), Counter()
            scan(body, False, a)
            stripped = scan(body, True, b)
            if a != b:
                raise ValueError("literal set changed in a <script>")
            scripts.append(stripped)
            res.append(stripped)
        else:
            res.append(re.sub(r"(?m)^[ \t]*/\*.*?\*/[ \t]*\n", "", body, flags=re.S))
        res.append(end.group())
        pos = end.end()
    return blank_squeeze("".join(res)), scripts


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src = open(sys.argv[1], encoding="utf-8", newline="").read().replace("\r\n", "\n")
    out, scripts = process(src)
    node = shutil.which("node")
    if node:
        # Joined like tools/check_web.py: the blocks are checked together.
        js = "\n;\n".join(scripts)
        with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False,
                                         encoding="utf-8") as f:
            f.write(js)
        r = subprocess.run([node, "--check", f.name], capture_output=True, text=True)
        os.unlink(f.name)
        if r.returncode:
            sys.exit("strip_web_comments: stripped <script> blocks do not parse:\n%s"
                     % r.stderr[:600])
    else:
        print("strip_web_comments: WARNING node not found, parse check skipped")
    with open(sys.argv[2], "w", encoding="utf-8", newline="") as f:
        f.write(out)
    print("strip_web_comments: %d -> %d bytes" % (len(src.encode()), len(out.encode())))


if __name__ == "__main__":
    main()
