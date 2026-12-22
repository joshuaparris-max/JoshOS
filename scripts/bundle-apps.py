#!/usr/bin/env python3
"""Build the approved public, offline subset. Never clone private repos or run upstream code."""
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import urlsplit
import urllib.request

LOCK = Path(__file__).resolve().parents[1] / "iso" / "app-bundle.lock.json"
SCHEMA_VERSION = 2
REMOTE_SCRIPT = re.compile(r'<script\b[^>]*\bsrc\s*=\s*["\x27]https?://[^"\x27]+["\x27][^>]*>\s*</script\s*>', re.I)
KNOWN_SCRIPT_HOSTS = {"cloud.umami.is", "parris-analytics.parris-neathaustralia.workers.dev", "parris-tech-services.github.io"}
ALLOWED_LAUNCHER_HOSTS = {"joshhub-gold.vercel.app"}
ID_RE = re.compile(r"[a-z0-9][a-z0-9-]*\Z")
REPO_RE = re.compile(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+\Z")
SHA_RE = re.compile(r"[0-9a-f]{40}\Z")
CLASSIFICATIONS = ("offline-capable", "cloud-dependent", "private-authenticated")


def _text(value, field, *, allow_empty=False):
    if not isinstance(value, str) or (not allow_empty and not value.strip()):
        raise ValueError(f"invalid {field}")
    if any(ord(char) < 32 for char in value):
        raise ValueError(f"control character in {field}")
    return value


def _mapping(value, field):
    if not isinstance(value, dict):
        raise ValueError(f"{field} must be an object")
    return value


def _repo(value, field):
    if not isinstance(value, str) or REPO_RE.fullmatch(value) is None:
        raise ValueError(f"invalid {field}")
    return value


def _sha(value, field):
    if not isinstance(value, str) or SHA_RE.fullmatch(value) is None:
        raise ValueError(f"invalid {field}")
    return value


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
    def remove_known(match):
        src = re.search(r'\bsrc\s*=\s*["\x27]([^"\x27]+)', match.group(0), re.I).group(1)
        if urlsplit(src).hostname not in KNOWN_SCRIPT_HOSTS:
            raise ValueError(f"unexpected external script: {src}")
        return ""
    text = REMOTE_SCRIPT.sub(remove_known, data.decode("utf-8"))
    # The portal adapter was deliberately removed with its external script.
    text = re.sub(r'<script>\s*PortalAdapter\.init\("[a-z-]+"\);\s*</script>', "", text)
    if re.search(r'\b(?:src|href)\s*=\s*["\x27](?:https?:)?//', text, re.I):
        raise ValueError("unexpected external HTML dependency")
    return text.encode("utf-8")


def safe_filename(filename):
    return all(re.fullmatch(r"[A-Za-z0-9_.-]+", part) and part not in {".", ".."}
               for part in filename.split("/"))


def validate_lock(lock):
    """Reject private, cloud-payload and unpinned entries before any download."""
    lock = _mapping(lock, "lock")
    if lock.get("schemaVersion") != SCHEMA_VERSION:
        raise ValueError("unsupported lock schema")
    registry = _mapping(lock.get("registry"), "registry")
    _repo(registry.get("repo"), "registry repo")
    _text(registry.get("path"), "registry path")
    _sha(registry.get("commit"), "registry commit")
    _sha(registry.get("blob"), "registry blob")
    apps = lock.get("apps")
    launchers = lock.get("launchers", [])
    if not isinstance(apps, list) or not apps:
        raise ValueError("lock must pin at least one offline app")
    if not isinstance(launchers, list):
        raise ValueError("launchers must be a list")
    ids = set()
    ports = set()
    for app in apps:
        app = _mapping(app, "app")
        app_id = _text(app.get("id"), "app id")
        if ID_RE.fullmatch(app_id) is None:
            raise ValueError(f"invalid app id: {app_id}")
        if app_id in ids:
            raise ValueError(f"duplicate id: {app_id}")
        ids.add(app_id)
        _text(app.get("name"), "app name")
        _repo(app.get("repo"), "app repo")
        _sha(app.get("commit"), "app commit")
        licence = _text(app.get("licence"), "app licence")
        if licence not in {"MIT", "ISC"}:
            raise ValueError(f"unreviewed licence for {app_id}: {licence}")
        classification = app.get("classification")
        if classification not in CLASSIFICATIONS:
            raise ValueError(f"unknown classification for {app_id}")
        if classification == "private-authenticated":
            raise ValueError(f"private/authenticated entry must not enter the public ISO: {app_id}")
        if classification != "offline-capable":
            raise ValueError(f"only offline-capable apps may carry payloads: {app_id}")
        port = app.get("port")
        if not isinstance(port, int) or not 17401 <= port <= 17999 or port in ports:
            raise ValueError(f"invalid or duplicate port for {app_id}")
        ports.add(port)
        files = _mapping(app.get("files"), "app files")
        if "index.html" not in files or not ({"LICENSE", "package.json"} & files.keys()):
            raise ValueError(f"missing licence evidence or entry point: {app_id}")
        for filename, blob in files.items():
            if not safe_filename(filename):
                raise ValueError(f"invalid app filename: {filename!r}")
            _sha(blob, f"blob for {app_id}/{filename}")
    for launcher in launchers:
        launcher = _mapping(launcher, "launcher")
        launcher_id = _text(launcher.get("id"), "launcher id")
        if ID_RE.fullmatch(launcher_id) is None:
            raise ValueError(f"invalid launcher id: {launcher_id}")
        if launcher_id in ids:
            raise ValueError(f"duplicate id: {launcher_id}")
        ids.add(launcher_id)
        _text(launcher.get("name"), "launcher name")
        classification = launcher.get("classification")
        if classification not in CLASSIFICATIONS:
            raise ValueError(f"unknown classification for {launcher_id}")
        if classification == "private-authenticated":
            raise ValueError(f"private/authenticated entry must not enter the public ISO: {launcher_id}")
        if classification != "cloud-dependent":
            raise ValueError(f"launchers must be cloud-dependent: {launcher_id}")
        url = _text(launcher.get("url"), "launcher url")
        if any(char.isspace() for char in url):
            raise ValueError(f"invalid launcher url: {launcher_id}")
        parsed = urlsplit(url)
        if (parsed.scheme != "https" or parsed.hostname not in ALLOWED_LAUNCHER_HOSTS
                or parsed.username is not None or parsed.password is not None):
            raise ValueError(f"launcher host is not allowlisted: {launcher_id}")
        requires = launcher.get("requires", [])
        if not isinstance(requires, list) or any(not isinstance(item, str) or not item for item in requires):
            raise ValueError(f"invalid launcher requirements: {launcher_id}")
    return lock


def validate_registry_entry(record, app):
    """Confirm the payload is a live, public, non-fork, non-archived registry entry."""
    if not isinstance(record, dict):
        raise ValueError(f"missing registry record: {app['id']}")
    if record.get("id") != app["id"] or record.get("repo") != app["repo"]:
        raise ValueError(f"registry identity mismatch: {app['id']}")
    if record.get("partition") != "public" or record.get("visibility") != "PUBLIC":
        raise ValueError(f"not public: {app['id']}")
    if (record.get("sensitive") or record.get("isPrivate") or record.get("isArchived")
            or record.get("isFork")):
        raise ValueError(f"not eligible for public ISO: {app['id']}")
    if record.get("status") != "live":
        raise ValueError(f"registry record is not verified live: {app['id']}")
    return record


def desktop_entry(name, comment, exec_url, icon, categories):
    return (
        '[Desktop Entry]\nType=Application\n'
        f'Name={name}\nComment={comment}\n'
        f'Exec=firefox --new-window {exec_url}\n'
        f'Icon={icon}\nCategories={categories}\nTerminal=false\n'
    )


def main(root, edition="complete"):
    if edition not in {"lite", "complete", "personal"}:
        raise ValueError("Unknown ISO edition")
    lock = validate_lock(json.loads(LOCK.read_text()))
    destination = root / "opt/josh-os/apps"
    destination.mkdir(parents=True, exist_ok=True)
    menu = root / "usr/share/applications"
    menu.mkdir(parents=True, exist_ok=True)
    registry = lock["registry"]
    source = download(f'https://raw.githubusercontent.com/{registry["repo"]}/{registry["commit"]}/{registry["path"]}', registry["blob"])
    records = {p["id"]: p for p in json.loads(source)["projects"]}
    installed = []
    chosen = [] if edition == "lite" else lock["apps"]
    for app in chosen:
        record = validate_registry_entry(records.get(app["id"]), app)
        folder = destination / app["id"]
        folder.mkdir()
        def fetch_file(item):
            filename, blob = item
            data = download(f'https://raw.githubusercontent.com/{app["repo"]}/{app["commit"]}/{filename}', blob)
            if filename == "index.html":
                data = sanitise_html(data)
            if filename == "LICENSE":
                expected = b"ISC License" if app["licence"] == "ISC" else b"MIT License"
                if not data.startswith(expected):
                    raise ValueError("licence file does not match declared licence")
            if filename == "package.json":
                try:
                    declared = json.loads(data).get("license")
                except (TypeError, ValueError):
                    raise ValueError("unreadable package licence declaration")
                if declared != app["licence"]:
                    raise ValueError("package licence declaration mismatch")
            target = folder / filename
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            return filename, hashlib.sha256(data).hexdigest()
        with ThreadPoolExecutor(max_workers=6) as pool:
            hashes = dict(pool.map(fetch_file, app["files"].items()))
        installed.append({"id": app["id"], "name": app["name"], "repo": app["repo"],
                          "commit": app["commit"], "licence": app["licence"],
                          "classification": app["classification"], "port": app["port"],
                          "files": hashes})
        is_game = record.get("category") == "Games"
        (menu / f'josh-app-{app["id"]}.desktop').write_text(desktop_entry(
            app["name"],
            "Bundled offline JoshSuite game" if is_game else "Bundled offline JoshSuite application",
            f'http://127.0.0.1:{app["port"]}/',
            "applications-games" if is_game else "applications-other",
            "Game;" if is_game else "Utility;",
        ))
    for launcher in lock.get("launchers", []):
        (menu / f'josh-launcher-{launcher["id"]}.desktop').write_text(desktop_entry(
            launcher["name"],
            "Cloud-dependent JoshSuite catalogue link (network and sign-in may be required)",
            launcher["url"],
            "applications-other",
            "Utility;",
        ))
    (destination / "installed.json").write_text(json.dumps(
        {"schemaVersion": SCHEMA_VERSION, "edition": edition, "apps": installed}, indent=2) + "\n")
    print(f"Bundled {len(installed)} offline apps from pinned public registry IDs")


if __name__ == "__main__":
    main(Path(sys.argv[1]), os.environ.get("JOSH_ISO_EDITION", "complete"))
