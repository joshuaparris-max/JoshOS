"""Unit tests for the public app-bundle policy (no network)."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("bundle", Path(__file__).parent / "bundle-apps.py")
bundle = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bundle)

SHA_A = "a" * 40
SHA_B = "b" * 40
SHA_C = "c" * 40


def write_lock(manifest, root):
    lock = Path(root) / "lock.json"
    lock.write_text(json.dumps(manifest))
    return lock


def fixture_manifest():
    manifest = json.loads(bundle.LOCK.read_text())
    app = manifest["apps"][0]
    manifest["apps"] = [dict(app, files={"index.html": SHA_A, "LICENSE": SHA_B})]
    manifest["launchers"] = [dict(manifest["launchers"][0])] if manifest.get("launchers") else []
    return manifest


def fixture_record(app):
    return {
        "id": app["id"],
        "repo": app["repo"],
        "partition": "public",
        "visibility": "PUBLIC",
        "status": "live",
        "sensitive": False,
        "isPrivate": False,
        "isArchived": False,
        "isFork": False,
        "category": "Games",
    }


def fake_data(record):
    def data(url, _):
        if url.endswith("/index.html"):
            return b"<title>test</title>"
        if url.endswith("/LICENSE"):
            return b"MIT License\n"
        return json.dumps({"projects": [record]}).encode()
    return data


class BundleTests(unittest.TestCase):
    def test_external_scripts(self):
        src = b'<script src="https://parris-tech-services.github.io/WhirringWilderness/network/portal-adapter.js?v=3"></script><script>PortalAdapter.init("breach-command");</script><script src="game.js"></script>'
        self.assertEqual(bundle.sanitise_html(src), b'<script src="game.js"></script>')
        for src in (b'<script src="https://evil.example/a.js"></script>', b'<link href="//evil.example/x.css">'):
            with self.assertRaises(ValueError):
                bundle.sanitise_html(src)

    def test_paths(self):
        for name in ("index.html", "assets/ui/icons.svg", "icons/icon-192.svg"):
            self.assertTrue(bundle.safe_filename(name))
        for name in ("../secret", "/root", "foo//bar", "x/../../y", "a\\b", ".", ""):
            self.assertFalse(bundle.safe_filename(name))

    def test_production_lock_shape(self):
        lock = bundle.validate_lock(json.loads(bundle.LOCK.read_text()))
        self.assertEqual(lock["schemaVersion"], 2)
        self.assertGreaterEqual(len(lock["apps"]), 2)
        self.assertTrue(all(app["classification"] == "offline-capable" for app in lock["apps"]))
        self.assertTrue(all(app["licence"] in {"MIT", "ISC"} for app in lock["apps"]))
        self.assertTrue(all({"LICENSE", "package.json"} & app["files"].keys() for app in lock["apps"]))
        self.assertTrue(all("index.html" in app["files"] for app in lock["apps"]))
        llm = next(app for app in lock["apps"] if app["id"] == "parris-tech-services-llm")
        self.assertEqual(llm["licence"], "ISC")
        self.assertIn("package.json", llm["files"])
        self.assertEqual(lock["launchers"][0]["classification"], "cloud-dependent")

    def test_editions_and_private_rejection(self):
        manifest = fixture_manifest()
        app = manifest["apps"][0]
        record = fixture_record(app)

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            lock = write_lock(manifest, root)
            with patch.object(bundle, "LOCK", lock), patch.object(bundle, "download", fake_data(record)):
                for edition, count in (("lite", 0), ("complete", 1), ("personal", 1)):
                    target = root / edition
                    bundle.main(target, edition)
                    installed = json.loads((target / "opt/josh-os/apps/installed.json").read_text())
                    self.assertEqual(installed["edition"], edition)
                    self.assertEqual(len(installed["apps"]), count)
                    if count:
                        self.assertEqual(installed["apps"][0]["files"]["index.html"],
                                         hashlib.sha256(b"<title>test</title>").hexdigest())
                        self.assertEqual(installed["apps"][0]["licence"], "MIT")
                record["isPrivate"] = True
                with self.assertRaises(ValueError):
                    bundle.main(root / "private", "complete")

    def test_private_authenticated_entries_never_enter_public_lock(self):
        for mutate in (
            lambda lock: lock["apps"][0].update(classification="private-authenticated"),
            lambda lock: lock["launchers"][0].update(classification="private-authenticated"),
        ):
            lock = fixture_manifest()
            mutate(lock)
            with self.assertRaisesRegex(ValueError, "private/authenticated"):
                bundle.validate_lock(lock)

    def test_payload_and_launcher_classifications_are_not_interchangeable(self):
        lock = fixture_manifest()
        lock["apps"][0]["classification"] = "cloud-dependent"
        with self.assertRaisesRegex(ValueError, "offline-capable apps"):
            bundle.validate_lock(lock)
        lock = fixture_manifest()
        lock["launchers"][0]["classification"] = "offline-capable"
        with self.assertRaisesRegex(ValueError, "cloud-dependent"):
            bundle.validate_lock(lock)

    def test_launcher_hosts_are_allowlisted_and_https_only(self):
        for url in (
            "http://joshhub-gold.vercel.app/estate",
            "https://evil.example/estate",
            "https://user:pass@joshhub-gold.vercel.app/estate",
            "https://joshhub-gold.vercel.app/estate with space",
        ):
            lock = fixture_manifest()
            lock["launchers"][0]["url"] = url
            with self.assertRaises(ValueError):
                bundle.validate_lock(lock)

    def test_package_json_licence_evidence_accepts_isc_and_rejects_mismatch(self):
        manifest = fixture_manifest()
        app = manifest["apps"][0]
        app["licence"] = "ISC"
        app["files"] = {"index.html": SHA_A, "package.json": SHA_B}
        record = fixture_record(app)

        def data(url, _):
            if url.endswith("/index.html"):
                return b"<title>test</title>"
            if url.endswith("/package.json"):
                return b'{"license":"ISC"}'
            return json.dumps({"projects": [record]}).encode()

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            lock = write_lock(manifest, root)
            with patch.object(bundle, "LOCK", lock), patch.object(bundle, "download", data):
                bundle.main(root / "isc", "complete")
                installed = json.loads((root / "isc/opt/josh-os/apps/installed.json").read_text())
                self.assertEqual(installed["apps"][0]["licence"], "ISC")
                self.assertIn("package.json", installed["apps"][0]["files"])
                app["licence"] = "MIT"
                lock.write_text(json.dumps(manifest))
                with self.assertRaisesRegex(ValueError, "package licence declaration mismatch"):
                    bundle.main(root / "mismatch", "complete")

    def test_registry_eligibility_requires_public_live_non_fork_non_archived(self):
        app = fixture_manifest()["apps"][0]
        record = fixture_record(app)
        self.assertIs(bundle.validate_registry_entry(record, app), record)
        for field, value in (
            ("partition", "private"),
            ("visibility", "PRIVATE"),
            ("status", "none"),
            ("sensitive", True),
            ("isPrivate", True),
            ("isArchived", True),
            ("isFork", True),
        ):
            record = fixture_record(app)
            record[field] = value
            with self.assertRaises(ValueError):
                bundle.validate_registry_entry(record, app)

    def test_unpinned_or_unlicensed_payloads_are_rejected(self):
        lock = fixture_manifest()
        del lock["apps"][0]["files"]["LICENSE"]
        with self.assertRaisesRegex(ValueError, "licence evidence"):
            bundle.validate_lock(lock)
        lock = fixture_manifest()
        lock["apps"][0]["licence"] = ""
        with self.assertRaises(ValueError):
            bundle.validate_lock(lock)
        lock = fixture_manifest()
        lock["apps"][0]["files"]["index.html"] = "not-a-blob"
        with self.assertRaises(ValueError):
            bundle.validate_lock(lock)


if __name__ == "__main__":
    unittest.main()
