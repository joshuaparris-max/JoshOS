#!/usr/bin/env python3
"""Build the approved public, offline subset. Never clone private repos or run upstream code."""
import hashlib
import json
from pathlib import Path
import re
import sys
import time
import urllib.request

LOCK = Path(__file__).resolve().parents[1] / "iso" / "app-bundle.lock.json"
REMOTE_SCRIPT = re.compile(r'<script\b[^>]*\bsrc\s*=\s*["\x27]https?://[^"\x27]+["\x27][^>]*>\s*</script\s*>', re.I)
KNOWN_SCRIPT_HOSTS = {"cloud.umami.is", "parris-analytics.parris-neathaustralia.workers.dev", "parris-tech-services.github.io"}


def download(url, blob):
    for attempt in range(3):
        try:
            with urllib.request.urlopen(url, timeout=30) as response:
                data = response.read(4 * 1024 * 1024 + 1)
            break
        except OSError:
            if attempt == 2:
                raise
            time.sleep(2)
    if len(data) > 4 * 1024 * 1024:
        raise ValueError(f"oversized app input: {url}")
    actual = hashlib.sha1(f"blob {len(data)}\0".encode() + data).hexdigest()
    if actual != blob:
        raise ValueError(f"Git blob integrity failure: {url}")
    return data


def sanitise_html(data):
    from urllib.parse import urlsplit
    def remove_known(match):
        src = re.search(r'\bsrc\s*=\s*["\x27]([^"\x27]+)', match.group(0), re.I).group(1)
        if urlsplit(src).hostname not in KNOWN_SCRIPT_HOSTS:
            raise ValueError(f"unexpected external script: {src}")
        return ""
    text = REMOTE_SCRIPT.sub(remove_known, data.decode("utf-8"))
    if re.search(r'\b(?:src|href)\s*=\s*["\x27](?:https?:)?//', text, re.I):
        raise ValueError("unexpected external HTML dependency")
    return text.encode("utf-8")


def main(root):
    lock = json.loads(LOCK.read_text())
    destination = root / "opt/josh-os/apps"
    destination.mkdir(parents=True, exist_ok=True)
    menu = root / "usr/share/applications"
    menu.mkdir(parents=True, exist_ok=True)
    registry = lock["registry"]
    source = download(f'https://raw.githubusercontent.com/{registry["repo"]}/{registry["commit"]}/{registry["path"]}', registry["blob"])
    records = {p["id"]: p for p in json.loads(source)["projects"]}
    installed = []
    for app in lock["apps"]:
        record = records[app["id"]]
        if (record["repo"] != app["repo"] or record["partition"] != "public"
                or record["sensitive"] or record["isPrivate"] or record["isArchived"] or record["isFork"]):
            raise ValueError(f"not eligible for public ISO: {app['id']}")
        folder = destination / app["id"]
        folder.mkdir()
        hashes = {}
        for filename, blob in app["files"].items():
            if not re.fullmatch(r"[A-Za-z0-9_.-]+", filename) or filename in {".", ".."}:
                raise ValueError("invalid app filename")
            data = download(f'https://raw.githubusercontent.com/{app["repo"]}/{app["commit"]}/{filename}', blob)
            if filename == "index.html":
                data = sanitise_html(data)
            (folder / filename).write_bytes(data)
            hashes[filename] = hashlib.sha256(data).hexdigest()
        installed.append({"id": app["id"], "name": app["name"], "repo": app["repo"],
                          "commit": app["commit"], "port": app["port"], "files": hashes})
        (menu / f'josh-app-{app["id"]}.desktop').write_text(
            f'[Desktop Entry]\nType=Application\nName={app["name"]}\n'
            f'Comment=Bundled offline JoshSuite game\nExec=firefox --new-window http://127.0.0.1:{app["port"]}/\n'
            'Icon=applications-games\nCategories=Game;\nTerminal=false\n')
    (destination / "installed.json").write_text(json.dumps({"schemaVersion": 1, "apps": installed}, indent=2) + "\n")
    (menu / "josh-suite-catalogue.desktop").write_text(
        "[Desktop Entry]\nType=Application\nName=JoshSuite — online catalogue\n"
        "Comment=Browse the canonical JoshHub Estate (internet and sign-in may be required)\n"
        "Exec=firefox --new-window https://joshhub-gold.vercel.app/estate\n"
        "Icon=applications-other\nCategories=Utility;\nTerminal=false\n")
    print(f"Bundled {len(installed)} offline apps from pinned public registry IDs")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
