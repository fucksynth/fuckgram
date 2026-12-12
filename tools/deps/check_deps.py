"""Checks the libraries the client is built with for known holes and updates.

Usage:
    python tools/deps/check_deps.py            a report in Markdown
    python tools/deps/check_deps.py --warn     GitHub Actions warnings
    python tools/deps/check_deps.py --issue    opens, updates or closes the
                                               "deps" issue (GH_TOKEN, GITHUB_REPOSITORY)

What it looks at:
- the versions pinned in Telegram/build/prepare/prepare.py and
  Telegram/build/qt_version.py: a newer release of the same library;
- OSV (osv.dev): known vulnerabilities of the exact commit we build;
- Telegram Desktop: a newer release than the base of fuckgram.

It never fails a build: network errors become lines of the report.
"""
import json
import os
import re
import subprocess
import sys
import urllib.error
import urllib.request

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PREPARE = os.path.join(ROOT, "Telegram", "build", "prepare", "prepare.py")
QT_VERSION = os.path.join(ROOT, "Telegram", "build", "qt_version.py")
VERSION_H = os.path.join(ROOT, "Telegram", "SourceFiles", "core", "version.h")
ISSUE_TITLE = "deps: holes or updates in the libraries"

# Stage name in prepare.py -> how to read its releases. "tags" is a regex
# for the release tags, its groups are the version numbers.
LIBRARIES = {
    "ffmpeg": {"tags": r"^n(\d+)\.(\d+)(?:\.(\d+))?$", "same": 2},
    "openssl3": {"tags": r"^openssl-(\d+)\.(\d+)\.(\d+)$", "same": 2},
    "zlib": {"tags": r"^v(\d+)\.(\d+)(?:\.(\d+))?(?:\.(\d+))?$"},
    "xz": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$", "same": 2},
    "mozjpeg": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
    "dav1d": {"tags": r"^(\d+)\.(\d+)\.(\d+)$"},
    "openh264": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
    "libavif": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
    "libwebp": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
    "libjxl": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
    "libvpx": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
    "liblcms2": {"tags": r"^lcms(\d+)\.(\d+)(?:\.(\d+))?$"},
    "libheif": {"tags": r"^v(\d+)\.(\d+)\.(\d+)$"},
}

# OSV knows these repositories by their canonical URL.
OSV_REPOS = {
    "ffmpeg": "https://github.com/FFmpeg/FFmpeg",
    "openssl3": "https://github.com/openssl/openssl",
    "zlib": "https://github.com/madler/zlib",
    "libwebp": "https://chromium.googlesource.com/webm/libwebp",
    "libvpx": "https://chromium.googlesource.com/webm/libvpx",
}


def http(url, data=None, headers=None, method=None):
    request = urllib.request.Request(url, data=data, method=method, headers={
        "User-Agent": "fuckgram-deps-check",
        **(headers or {}),
    })
    with urllib.request.urlopen(request, timeout=30) as reply:
        return reply.read()


def github(path, data=None, method=None):
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    headers = {"Accept": "application/vnd.github+json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    if data is not None:
        data = json.dumps(data).encode()
        headers["Content-Type"] = "application/json"
    body = http("https://api.github.com" + path, data, headers, method)
    return json.loads(body) if body else None


def ls_remote(url):
    """{ tag: commit } of a repository, annotated tags peeled."""
    output = subprocess.run(
        ["git", "ls-remote", "--tags", url],
        check=True, capture_output=True, text=True, timeout=120,
        env={**os.environ, "GIT_TERMINAL_PROMPT": "0"}).stdout
    tags = {}
    for line in output.splitlines():
        sha, ref = line.split("\t")
        name = ref[len("refs/tags/"):]
        if name.endswith("^{}"):
            tags[name[:-3]] = sha  # the commit of an annotated tag wins
        else:
            tags.setdefault(name, sha)
    return tags


def stages():
    """{ stage: (url, pin, branch) } for the git stages of prepare.py."""
    text = open(PREPARE, encoding="utf-8").read()
    result = {}
    for match in re.finditer(r"^stage\('([^']+)', \"\"\"(.*?)^\"\"\"", text, re.S | re.M):
        name, body = match.group(1), match.group(2)
        clone = re.search(r"git clone(?: -b (\S+))?(?: --\S+)* (https://\S+)", body)
        if not clone:
            continue
        url = clone.group(2).removesuffix(".git")
        commit = re.search(r"git checkout ([0-9a-f]{40})\b", body)
        checkout = re.search(r"git checkout (\S+)", body)
        pin = (commit.group(1) if commit
               else clone.group(1) or (checkout.group(1) if checkout else None))
        result[name] = (url, pin, clone.group(1))
    return result


def version_of(match):
    return tuple(int(x) for x in match.groups() if x is not None)


def check_library(name, url, pin, branch, rules):
    """A list of report lines about one library, empty if all is fine."""
    lines = []
    tags = ls_remote(url)
    pattern = re.compile(rules["tags"])
    releases = {}
    for tag, sha in tags.items():
        match = pattern.match(tag)
        if match:
            releases[tag] = (version_of(match), sha)
    commit = tags.get(pin) or (pin if re.fullmatch(r"[0-9a-f]{40}", pin or "") else None)
    current = None
    if pin in releases:
        current = releases[pin][0]
    else:
        for tag, (version, sha) in releases.items():
            if sha == commit:
                current = version
    tagged = current is not None
    for named in (branch, pin):
        match = current is None and named and re.match(r"\D*(\d+)\.(\d+)", named)
        if match:  # a branch like v5.4 or release/8.1
            current = version_of(match)
    same = rules.get("same", 0) if current else 0
    newer = [
        (version, tag) for tag, (version, sha) in releases.items()
        if (current is None or version > current or not tagged)
        and (current is None or version[:same] == current[:same])
    ]
    if newer:
        version, tag = max(newer)
        if tagged:
            lines.append(f"**{name}**: {tag} is out, we build {pin}")
        elif commit and url.startswith("https://github.com/"):
            # A commit between releases: is that release after it?
            repo = url[len("https://github.com/"):]
            compare = github(f"/repos/{repo}/compare/{commit}...{tag}")
            if compare.get("status") == "ahead":
                lines.append(
                    f"**{name}**: {tag} is out, we build {commit[:12]} "
                    f"({compare['ahead_by']} commits behind it)")
    if name in OSV_REPOS and commit:
        query = {"commit": commit}
        answer = json.loads(http(
            "https://api.osv.dev/v1/query",
            json.dumps(query).encode(),
            {"Content-Type": "application/json"}) or b"{}")
        ids = sorted({v["id"] for v in answer.get("vulns", [])})
        if ids:
            shown = ", ".join(ids[:12]) + (" ..." if len(ids) > 12 else "")
            lines.append(f"**{name}**: OSV knows {len(ids)} hole(s) in {pin[:12]}: {shown}")
    return lines


def check_qt():
    text = open(QT_VERSION, encoding="utf-8").read()
    match = re.search(r"'QT'\] = '(\d+)\.(\d+)\.(\d+)'", text)
    if not match:
        return []
    current = tuple(int(x) for x in match.groups())
    tags = ls_remote("https://github.com/qt/qt5")
    newer = []
    for tag in tags:
        found = re.match(r"^v(\d+)\.(\d+)\.(\d+)$", tag)
        if found:
            version = version_of(found)
            if version > current and version[:2] == current[:2]:
                newer.append(version)
    if newer:
        latest = ".".join(map(str, max(newer)))
        return [f"**qt**: {latest} is out, we build {'.'.join(map(str, current))}"]
    return []


def check_telegram():
    text = open(VERSION_H, encoding="utf-8").read()
    match = re.search(r'AppVersionStr = "([\d.]+)"', text)
    if not match:
        return []
    current = tuple(int(x) for x in match.group(1).split("."))
    release = github("/repos/telegramdesktop/tdesktop/releases/latest")
    tag = release["tag_name"].lstrip("v")
    latest = tuple(int(x) for x in re.findall(r"\d+", tag))
    if latest > current:
        return [f"**telegram desktop**: {tag} is out, fuckgram is on {match.group(1)}"]
    return []


def report():
    lines, errors = [], []
    pinned = stages()
    for name, rules in LIBRARIES.items():
        if name not in pinned:
            errors.append(f"{name}: not found in prepare.py")
            continue
        url, pin, branch = pinned[name]
        try:
            lines += check_library(name, url, pin, branch, rules)
        except Exception as e:  # one broken library does not stop the rest
            errors.append(f"{name}: {e}")
    for check in (check_qt, check_telegram):
        try:
            lines += check()
        except Exception as e:
            errors.append(f"{check.__name__}: {e}")
    return lines, errors


def update_issue(lines, errors):
    repository = os.environ["GITHUB_REPOSITORY"]
    found = github(f"/search/issues?q=repo:{repository}+is:issue+is:open+in:title+%22{ISSUE_TITLE.split(':')[0]}%3A%22")
    issue = next((i for i in found.get("items", []) if i["title"] == ISSUE_TITLE), None)
    if not lines:
        if issue:
            github(f"/repos/{repository}/issues/{issue['number']}/comments",
                   {"body": "all clear now: closing / всё чисто, закрываю"})
            github(f"/repos/{repository}/issues/{issue['number']}",
                   {"state": "closed"}, "PATCH")
        return
    body = ("found by tools/deps/check_deps.py / нашёл скрипт проверки библиотек\n\n"
            + "\n".join(f"- {line}" for line in lines))
    if errors:
        body += "\n\nnot checked / не проверено:\n" + "\n".join(f"- {e}" for e in errors)
    if issue:
        github(f"/repos/{repository}/issues/{issue['number']}", {"body": body}, "PATCH")
    else:
        github(f"/repos/{repository}/issues",
               {"title": ISSUE_TITLE, "body": body}, "POST")


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    lines, errors = report()
    if mode == "--warn":
        for line in lines:
            print("::warning title=deps::" + line.replace("**", ""))
        for error in errors:
            print("deps check skipped " + error)
    elif mode == "--issue":
        for line in lines + errors:
            print(line)
        update_issue(lines, errors)
    else:
        print("\n".join(f"- {line}" for line in lines) or "all clear")
        if errors:
            print("\nnot checked:\n" + "\n".join(f"- {e}" for e in errors))


if __name__ == "__main__":
    main()
