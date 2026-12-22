#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# Copyright (c) 2026 Ga Hing Woo
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.
"""Repository rules check.  Python 3.11 or later, standard library only.

The same file is used in several repositories; what differs is config.toml
next to it.  Run it from anywhere inside the repository:

  check.py                        the tracked files
  check.py --commits BASE..HEAD   also the commit messages of that range
  check.py --commits ci           the range of the push or pull request
  check.py --write-baseline       accept today's files without a licence line
  check.py --web                  only the web links; always exits 0

Every finding is printed as "file:line: rule: text" and says how to allow it.
A finding never prints the text that it matched, because that may be private.

REPO_POLICY_PRIVATE in the environment may hold regular expressions, one per
line, for names that must not even appear in config.toml (a Wi-Fi name, an old
address).  In CI it comes from a repository secret of the same name.
"""

import argparse
import concurrent.futures
import fnmatch
import os
import posixpath
import re
import subprocess
import sys
import tomllib
import unicodedata
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(HERE, "config.toml")
BASELINE = os.path.join(HERE, "baseline.txt")

SOURCE = tuple(
    ".c .h .cc .cpp .cxx .hpp .hxx .s .asm .asl .aslc .asi .inc .inf .dec .dsc .fdf "
    ".vfr .uni .dts .dtsi .py .sh .ps1 .psm1 .cmd .bat .js .mjs .cjs .ts "
    ".tsx .jsx .css .rs .go .cl .hlsl .glsl .rc .idl .cmake".split())

HEADER = re.compile(
    r"SPDX-License-Identifier:|Permission is hereby granted|Redistribution and use"
    r"|GNU (Lesser |Library )?General Public License|Licensed under|Apache License"
    r"|licensed and made available under|MIT License|public domain"
    r"|This software is provided 'as-is', without any express", re.I)

# Name of a licence family: how a text or a README names it.
LICENCES = {
    "GPL-2.0": r"GPL-{1,2}2\.0|GPLv2|GNU GENERAL PUBLIC LICENSE\s+Version 2",
    "GPL-3.0": r"(?<![AL])GPL-{1,2}3\.0|(?<![AL])GPLv3|GNU GENERAL PUBLIC LICENSE\s+Version 3",
    "BSD-2-Clause-Patent": r"BSD-{1,2}2-{1,2}Clause-{1,2}Patent",
    "MIT": r"\bMIT\b|Permission is hereby granted, free of charge",
    "Apache-2.0": r"Apache-{1,2}2\.0|Apache License\s+Version 2\.0",
}

MEDIA = (b"\x89PNG", b"\xff\xd8\xff", b"GIF8", b"wOFF", b"wOF2", b"\0\0\1\0")
MAGIC = (
    (0, b"\x7fELF", "ELF program or object"),
    (0, b"MZ", "Windows or UEFI program"),
    (0, b"PK\3\4", "zip archive"),
    (0, b"\x1f\x8b", "gzip archive"),
    (0, b"\xfd7zXZ\0", "xz archive"),
    (0, b"\x28\xb5\x2f\xfd", "zstd archive"),
    (0, b"BZh", "bzip2 archive"),
    (0, b"7z\xbc\xaf\x27\x1c", "7z archive"),
    (0, b"Rar!", "rar archive"),
    (0, b"MSCF", "cabinet archive"),
    (0, b"MSWIM\0", "Windows image"),
    (0, b"!<arch>\n", "object library"),
    (257, b"ustar", "tar archive"),
    (0, b"PAGEDU64", "Windows memory dump"),
    (0, b"MDMP", "Windows minidump"),
    (0, b"regf", "Windows registry hive"),
    (0, b"ElfFile\0", "Windows event log"),
    (0, b"SQLite format 3\0", "SQLite database"),
    (0, b"\xd0\x0d\xfe\xed", "device tree or FIT image"),
    (0, b"LDR ", "Rockchip loader"),
    (0, b"BOOT", "Rockchip loader"),
    (0, b"RKFW", "Rockchip firmware image"),
    (0, b"RKAF", "Rockchip firmware image"),
    (0, b"RKNN", "NPU model"),
    (0, b"RKNS", "Rockchip boot image"),
    (0x8000, b"RKNS", "disk image with a Rockchip loader"),
    (512, b"EFI PART", "disk image"),
    (0x28, b"_FVH", "UEFI firmware volume"),
    (0x8001, b"CD001", "ISO image"),
)
# Certificate and key containers that may hold a private key.
KEY_FILES = (".pfx", ".p12", ".jks", ".keystore", ".pvk", ".snk", ".kdbx", ".ppk")

# The base64 body must follow, so code that only names the marker is fine.
PRIVATE_KEY = re.compile(
    rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----"
    rb"(?:[\s\\nr\"'+,]|[A-Za-z-]+: [^\n]*\n)*[A-Za-z0-9+/=]{40}")
TOKEN = re.compile(
    rb"\bgh[pousr]_[A-Za-z0-9]{36}|\bgithub_pat_[A-Za-z0-9_]{50}|\bAKIA[0-9A-Z]{16}\b"
    rb"|\bsk-(?:ant-|proj-)?[A-Za-z0-9_-]{40}|\bxox[abprs]-[0-9A-Za-z-]{20}"
    rb"|\bnpm_[A-Za-z0-9]{36}|\bAIza[0-9A-Za-z_-]{35}|\bxsmtpsib-[0-9a-f]{40}"
    rb"|\bxkeysib-[0-9a-f]{40}")

HOME = re.compile(
    rb"(?:(?<![\w./$}])(?<![\w}][\"'])|(?<=file://)|(?<=-[IL]))/(?:home|Users)/(\w[\w.-]*)"
    rb"|\b[A-Za-z]:(?:\\{1,2}|/)Users(?:\\{1,2}|/)(\w[\w.-]*)")
NOBODY = {"user", "username", "users", "you", "me", "name", "runner", "public",
          "default", "all", "example", "alice", "bob", "someone", "linuxbrew",
          "runneradmin"}
IPV4 = re.compile(r"(?<![\w.-])(?:192\.168|10\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01]))"
                  r"\.(\d{1,3})\.(\d{1,3})(?![\w]|\.\d)")
EMAIL = re.compile(r"(?<![\w.%+-])([\w.%+-]+)@([\w-]+(?:\.[\w-]+)*\.[A-Za-z]{2,})\b")
NOT_MAIL = re.compile(r"(^|\.)example\.(com|org|net)$|users\.noreply\.github\.com$"
                      r"|\.(lan|local|localdomain|test|example|invalid|home|internal"
                      r"|png|jpg|webp|svg|js|service)$", re.I)
# Lines where an upstream author gave the address in public.
CREDIT = re.compile(r"copyright|\(c\)|©|author|maintainer|contribut|written by"
                    r"|-by:|^[ +-]*\W*(from|cc|to|reported|link):", re.I)
WIFI = re.compile(
    r"\b(?:wpa_?)?(?:ssid|psk|passphrase|wi-?fi[_-]?(?:pass(?:word)?|key|name))\b[\"']?"
    r"\s*[:=]\s*[\"'][^\"'$<{%\s][^\"'$<{%]{2,}[\"']"
    r"|<key[M]aterial>[^<${%]+<|\bsshpass\s+-p\s*[\"']?[^\s\"'$<]"
    r"|wi-?fi connect .*\bpassword\s+[\"']?[^\s\"'$<]", re.I)

AI = r"(claude|anthropic|copilot|chatgpt|openai|\bgpt-|gemini|cursor|codex|devin\b)"
TRAILER = re.compile(
    r"^[ \t]*[\w-]+-by[ \t]*:.*" + AI + r"|^[ \t]*claude-[\w-]+[ \t]*:"
    r"|^\W*generated (with|by)\b.*" + AI + r"|noreply@anthropic\.com", re.I | re.M)

INLINE = re.compile(r"repo-policy: allow ([\w, -]+)")
RULES = ("licence", "spdx", "binary", "large", "secret", "home-path", "email",
         "address", "wifi", "private", "link", "dash", "trailer")


def git(*args):
    return subprocess.run(("git",) + args, check=True, capture_output=True,
                          text=True, errors="replace").stdout


class Check:
    def __init__(self, root, config):
        self.root = root
        self.config = config
        self.findings = []
        self.files = {}
        for entry in git("-C", root, "ls-files", "-s", "-z").split("\0"):
            if entry:
                meta, path = entry.split("\t", 1)
                self.files[path] = meta.split()[0]
        self.dirs = {"."}
        for path in self.files:
            while path := posixpath.dirname(path):
                self.dirs.add(path)
        self.cache = {}
        self.anchors = {}
        self.owner = re.compile("|".join(config.get("owner_names", [])) or r"(?!)", re.I)
        self.mails = {m.lower() for m in config.get("emails", [])}
        self.people = NOBODY | {n.lower() for n in config.get("names", [])}
        try:
            self.private = [re.compile(p.strip(), re.I) for p in
                            os.environ.get("REPO_POLICY_PRIVATE", "").splitlines()
                            if p.strip()]
        except re.error:
            sys.exit("REPO_POLICY_PRIVATE holds a line that is not a regular expression")

        for entry in config.get("allow", []):
            if entry.get("rule") not in RULES or not entry.get("path") \
                    or not entry.get("reason"):
                sys.exit("config.toml: [[allow]] needs a known rule, a path and a reason")

    def add(self, path, line, rule, text, content=""):
        inline = INLINE.search(content)
        if inline and rule in re.split(r"[,\s]+", inline.group(1)):
            return
        for entry in self.config.get("allow", []):
            if entry["rule"] == rule and fnmatch.fnmatchcase(path, entry["path"]):
                return
        self.findings.append((path, line, rule, text))

    def data(self, path):
        if path not in self.cache:
            try:
                with open(os.path.join(self.root, path), "rb") as handle:
                    self.cache[path] = handle.read()
            except FileNotFoundError:
                self.cache[path] = b""
        return self.cache[path]

    def text(self, path):
        """The file as text, or None when it is binary."""
        data = self.data(path)
        if data[:2] in (b"\xff\xfe", b"\xfe\xff"):
            return data.decode("utf-16", "replace")
        if b"\0" in data:
            return None
        return data.decode("utf-8-sig", "replace")

    def regular(self):
        return [p for p, mode in sorted(self.files.items()) if mode.startswith("100")]

    def vendored(self, path):
        return any(fnmatch.fnmatchcase(path, p) for p in self.config.get("vendored", []))

    def docs(self):
        return [p for p in self.regular() if p.lower().endswith(".md")
                and not self.vendored(p)]

    # Rules

    def licence(self):
        want = self.config["licence"]
        path = self.config.get("licence_file", "LICENSE")
        if path not in self.files:
            self.add(path, 1, "licence", "the repository has no licence file")
        elif not re.search(LICENCES[want], self.data(path).decode("utf-8", "replace")[:3000]):
            self.add(path, 1, "licence", f"this is not {want}, which config.toml names")
        lines = (self.text("README.md") or "").splitlines()
        named = [n for n, line in enumerate(lines, 1) if re.search(LICENCES[want], line)]
        if not named:
            self.add("README.md", 1, "licence", f"the README does not name {want}")
        elif path in self.files and f"]({path})" not in "\n".join(lines):
            self.add("README.md", named[0], "licence", f"the README does not link to {path}")

    def unlicensed(self):
        for path in self.regular():
            name = posixpath.basename(path).lower()
            if not (name.endswith(SOURCE) or name in ("makefile", "cmakelists.txt")) \
                    or self.vendored(path):
                continue
            text = self.text(path)
            if text and not HEADER.search("\n".join(text.splitlines()[:200])):
                yield path

    def spdx(self):
        known = set()
        if os.path.exists(BASELINE):
            with open(BASELINE, encoding="utf-8") as handle:
                known = {l.strip() for l in handle if l.strip() and l[0] != "#"}
        bare = set(self.unlicensed())
        for path in sorted(bare - known):
            self.add(path, 1, "spdx", "a new source file needs an SPDX-License-Identifier line")
        if known - bare:
            print(f"note: {len(known - bare)} baseline entries are no longer needed;"
                  " --write-baseline drops them")

    def contents(self):
        limit = self.config.get("max_kib", 1024) * 1024
        for path in self.regular():
            data = self.data(path)
            text = self.text(path)
            if path.lower().endswith(KEY_FILES):
                self.add(path, 0, "secret", "a key container, which may hold a private key")
            kind = next((k for at, m, k in MAGIC if data[at:at + len(m)] == m
                         and (text is None or at)), None)
            media = data.startswith(MEDIA) or data[8:12] == b"WEBP" or data[4:8] == b"ftyp" \
                or data[:2] == b"BM" and int.from_bytes(data[2:6], "little") == len(data)
            if kind or (text is None and not media):
                self.add(path, 0, "binary", f"{kind or 'unknown binary data'}, {len(data)} bytes")
            elif len(data) > limit:
                self.add(path, 0, "large", f"{len(data)} bytes, over {limit}")

            for rule, expr, what in (("secret", PRIVATE_KEY, "a private key"),
                                     ("secret", TOKEN, "an access token")):
                for hit in expr.finditer(data):
                    self.add(path, self.line(data, hit.start(), text), rule, what)
            if self.vendored(path):
                continue
            if text is None:
                if any(self.stranger(h) for h in HOME.finditer(data)):
                    self.add(path, 0, "home-path", "a home folder path inside a binary file")
                continue
            for number, line in enumerate(text.splitlines(), 1):
                self.personal(path, number, line)

    @staticmethod
    def line(data, offset, text):
        return 0 if text is None else data.count(b"\n", 0, offset) + 1

    def stranger(self, hit):
        name = (hit.group(1) or hit.group(2)).decode("ascii", "replace")
        return len(name) > 1 and name.lower() not in self.people

    def personal(self, path, number, line):
        if any(self.stranger(h) for h in HOME.finditer(line.encode("utf-8", "replace"))):
            self.add(path, number, "home-path", "a person's home folder path", line)
        for hit in IPV4.finditer(line):
            if all(int(part) < 256 for part in hit.group(0).split(".")) and hit.group(2) != "0":
                self.add(path, number, "address", "an address of a home or office network", line)
                break
        # Web links hold message ids and git@ remotes, which are no addresses.
        for local, domain in EMAIL.findall(re.sub(r"https?://\S+", "", line)):
            if f"{local}@{domain}".lower() in self.mails or NOT_MAIL.search(domain) \
                    or local == "git":
                continue
            if self.owner.search(line):
                self.add(path, number, "email", "another address of the public author", line)
            elif not CREDIT.search(line):
                self.add(path, number, "email", "an e-mail address outside an author line", line)
        if WIFI.search(line):
            self.add(path, number, "wifi", "a Wi-Fi name, password or login", line)
        if any(p.search(line) for p in self.private):
            self.add(path, number, "private", "matches REPO_POLICY_PRIVATE", line)

    # Links

    @staticmethod
    def prose(text):
        """The text with code blocks, code spans and comments blanked."""
        out, fence = [], None
        for line in text.splitlines():
            mark = re.match(r"[\s>]*(?:[-*+]\s+|\d+[.)]\s+)?(`{3,}|~{3,})(.*)", line)
            if fence:
                if mark and mark.group(1).startswith(fence) and not mark.group(2).strip():
                    fence = None
                out.append("")
            elif mark and "`" not in mark.group(2):
                fence = mark.group(1)
                out.append("")
            else:
                out.append(line)
        text = "\n".join(out)
        blank = lambda m: re.sub(r"[^\n]", " ", m.group(0))
        text = re.sub(r"<!--.*?-->", blank, text, flags=re.S)
        return text, re.sub(r"(?<!`)(`+)(?!`)(?:(?!\n\n).)+?(?<!`)\1(?!`)", blank, text, flags=re.S)

    def slugs(self, path):
        """The anchors that GitHub makes for a Markdown file."""
        if path not in self.anchors:
            text, _ = self.prose(self.text(path) or "")
            found, seen = set(), {}
            titles = re.findall(r"^ {0,3}#{1,6}[ \t]+(.+?)[ \t]*#*[ \t]*$|^(\S.*)\n(?:=+|-{2,})[ \t]*$",
                                text, re.M)
            for title in (a or b for a, b in titles):
                title = re.sub(r"!\[[^\]]*\]\([^)]*\)", "", title)
                title = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", title)
                title = re.sub(r"</?[a-zA-Z][^>]*>", "", title)
                slug = "".join(c for c in title.strip().lower() if c in "-_ "
                               or unicodedata.category(c)[0] in "LMN").replace(" ", "-")
                count = seen.get(slug, 0)
                seen[slug] = count + 1
                found.add(f"{slug}-{count}" if count else slug)
            found.update(a.lower() for a in re.findall(r"<[^>]*\b(?:id|name)=[\"']([^\"']+)", text))
            self.anchors[path] = found
        return self.anchors[path]

    def targets(self, path):
        _, text = self.prose(self.text(path) or "")
        for expr in (r"\]\(\s*<?((?:[^()\s<>]|\([^()\s]*\))+)",
                     r"^ {0,3}\[[^\]^]+\]:\s*<?([^\s>]+)",
                     r"<(?:a|img|source|video)\b[^>]*?\b(?:href|src|srcset)=[\"']([^\"']+)",
                     r"<(https?://[^\s>]+)>"):
            for hit in re.finditer(expr, text, re.M):
                yield text.count("\n", 0, hit.start(1)) + 1, hit.group(1)

    def links(self):
        modules = [p for p, mode in self.files.items() if mode == "160000"]
        for path in self.docs():
            lines = self.text(path).splitlines()
            for number, target in self.targets(path):
                if re.match(r"[a-zA-Z][\w+.-]*:|//", target):
                    continue
                name, _, anchor = target.partition("#")
                name = urllib.parse.unquote(name.partition("?")[0])
                base = "" if name.startswith("/") else posixpath.dirname(path)
                full = posixpath.normpath(posixpath.join(base, name.lstrip("/"))) if name else path
                if full.startswith("..") or any(full.startswith(m + "/") for m in modules):
                    continue        # a page of the web site, or another repository
                if full not in self.files and full not in self.dirs:
                    self.add(path, number, "link", f"{target}: no such file", lines[number - 1])
                elif anchor and full.lower().endswith(".md") and full in self.files \
                        and urllib.parse.unquote(anchor).lower() not in self.slugs(full):
                    self.add(path, number, "link", f"{target}: no such heading", lines[number - 1])

    def dashes(self):
        if not self.config.get("no_dashes"):
            return
        for path in self.docs():
            for number, line in enumerate(self.text(path).splitlines(), 1):
                if re.search("[\u2013\u2014]", line):
                    self.add(path, number, "dash", "an em or en dash", line)

    # Commits

    def commits(self, spec):
        if spec == "ci":
            before = os.environ.get("POLICY_BEFORE", "")
            default = "origin/" + os.environ.get("POLICY_DEFAULT_BRANCH", "main")
            known = before.strip("0") and subprocess.run(
                ["git", "-C", self.root, "cat-file", "-e", before + "^{commit}"],
                capture_output=True).returncode == 0
            # A new branch or a forced push: what the default branch lacks.
            args = [f"{before}..HEAD"] if known else ["HEAD", "--not", default]
        else:
            args = [spec]
        ids = git("-C", self.root, "rev-list", *args, "--").split()
        for commit in ids:
            message = git("-C", self.root, "log", "-1", "--format=%B", commit)
            for hit in TRAILER.finditer(message):
                number = message.count("\n", 0, hit.start()) + 1
                self.add(f"commit {commit[:12]}", number, "trailer", "an AI trailer")
        print(f"{len(ids)} commit messages checked")

    # Web links, for a job that never blocks

    def web(self):
        places = {}
        for path in self.docs():
            for number, target in self.targets(path):
                host = urllib.parse.urlsplit(target).hostname or ""
                if target.startswith(("http://", "https://")) and "." in host \
                        and not re.match(r"[\d.]+$|.*\bexample\.", host):
                    places.setdefault(target.partition("#")[0], f"{path}:{number}")

        def ask(url):
            for method in ("HEAD", "GET"):
                request = urllib.request.Request(
                    urllib.parse.quote(url, safe=":/?#[]@!$&'()*+,;=%~"), method=method,
                    headers={"User-Agent": "Mozilla/5.0 (compatible; link-check)"})
                try:
                    with urllib.request.urlopen(request, timeout=20):
                        return None
                except urllib.error.HTTPError as error:
                    if method == "GET":
                        return f"HTTP {error.code}"
                except (OSError, ValueError) as error:
                    if method == "GET":
                        return type(error).__name__

        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            results = list(zip(places, pool.map(ask, places)))
        # Sites that refuse a script say nothing about the link.
        dead = [(places[u], u, r) for u, r in results
                if r and r not in ("HTTP 401", "HTTP 403", "HTTP 405", "HTTP 429")]
        report = [f"{len(places)} web links, {len(dead)} do not answer"]
        report += [f"- {place}: {url} ({why})" for place, url, why in sorted(dead)]
        print("\n".join(report))
        if os.environ.get("GITHUB_STEP_SUMMARY"):
            with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as handle:
                handle.write("\n".join(report) + "\n")


HOW = {
    "licence": "set licence and licence_file in config.toml",
    "spdx": "add the line, or [[allow]] in config.toml for generated files",
    "trailer": "amend the message; there is no allow entry for old pushes",
}


def main():
    parser = argparse.ArgumentParser(description="Repository rules check")
    parser.add_argument("--commits", metavar="RANGE")
    parser.add_argument("--write-baseline", action="store_true")
    parser.add_argument("--web", action="store_true")
    options = parser.parse_args()

    root = git("-C", HERE, "rev-parse", "--show-toplevel").strip()
    with open(CONFIG, "rb") as handle:
        check = Check(root, tomllib.load(handle))

    if options.web:
        check.web()
        return 0
    if options.write_baseline:
        with open(BASELINE, "w", encoding="utf-8", newline="\n") as handle:
            handle.write("# Source files from before the check that have no licence line.\n"
                         "# Made by check.py --write-baseline; only let it get shorter.\n")
            handle.writelines(path + "\n" for path in check.unlicensed())
        return 0

    check.licence()
    check.spdx()
    check.contents()
    check.links()
    check.dashes()
    if options.commits:
        check.commits(options.commits)

    where = posixpath.relpath(CONFIG, root)
    for path, line, rule, text in sorted(set(check.findings)):
        how = HOW.get(rule) or (f"[[allow]] rule = \"{rule}\" in {where}" + (
            f", or \"repo-policy: allow {rule}\" on the line" if line else ""))
        print(f"{path}:{line}: {rule}: {text}\n    to allow: {how}")
        if os.environ.get("GITHUB_ACTIONS") and not path.startswith("commit "):
            print(f"::error file={path},line={max(line, 1)},title={rule}::{text}")
    if not check.private:
        print("note: REPO_POLICY_PRIVATE is not set, so no private names were looked for")
    print(f"{len(check.files)} files, {len(set(check.findings))} findings")
    return 1 if check.findings else 0


if __name__ == "__main__":
    sys.exit(main())
