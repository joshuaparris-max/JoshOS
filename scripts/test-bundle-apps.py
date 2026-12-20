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

    def test_editions_and_private_rejection(self):
        manifest = json.loads(bundle.LOCK.read_text())
        app = manifest["apps"][0]
        manifest["apps"] = [dict(app, files={"index.html": "x", "LICENSE": "y"})]
        record = dict(id=app["id"], repo=app["repo"], partition="public", sensitive=False,
                      isPrivate=False, isArchived=False, isFork=False)

        def data(url, _):
            if url.endswith("/index.html"):
                return b"<title>test</title>"
            if url.endswith("/LICENSE"):
                return b"MIT License\n"
            return json.dumps({"projects": [record]}).encode()

        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            lock = root / "lock.json"
            lock.write_text(json.dumps(manifest))
            with patch.object(bundle, "LOCK", lock), patch.object(bundle, "download", data):
                for edition, count in (("lite", 0), ("complete", 1), ("personal", 1)):
                    target = root / edition
                    bundle.main(target, edition)
                    installed = json.loads((target / "opt/josh-os/apps/installed.json").read_text())
                    self.assertEqual(installed["edition"], edition)
                    self.assertEqual(len(installed["apps"]), count)
                    if count:
                        self.assertEqual(installed["apps"][0]["files"]["index.html"],
                                         hashlib.sha256(b"<title>test</title>").hexdigest())
                record["isPrivate"] = True
                with self.assertRaises(ValueError):
                    bundle.main(root / "private", "complete")


if __name__ == "__main__":
    unittest.main()
