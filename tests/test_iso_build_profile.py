import importlib.util
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location(
    "iso_build_profile", Path(__file__).resolve().parents[1] / "scripts/iso_build_profile.py"
)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)

PROFILE = """airootfs_image_type="squashfs"
airootfs_image_tool_options=('-comp' 'xz' '-Xbcj' 'x86' '-b' '1M')
"""
INITRAMFS = 'HOOKS=(base udev)\nCOMPRESSION="xz"\nCOMPRESSION_OPTIONS=(-9e)\n'
PACMAN = """[options]
ParallelDownloads = 5
SigLevel = Required DatabaseOptional
[core]
Include = /etc/pacman.d/mirrorlist
"""


class ProfileTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.profile = Path(self.directory.name)
        self.initramfs = self.profile / "airootfs/etc/mkinitcpio.conf.d/archiso.conf"
        self.initramfs.parent.mkdir(parents=True)
        self.initramfs.write_text(INITRAMFS)
        (self.profile / "profiledef.sh").write_text(PROFILE)
        (self.profile / "pacman.conf").write_text(PACMAN)

    def test_fast_preserves_trust_and_block_size(self):
        MODULE.configure(self.profile, "fast", 8)
        output = (self.profile / "profiledef.sh").read_text()
        self.assertIn("'-comp' 'zstd' '-Xcompression-level' '3' '-b' '1M'", output)
        self.assertEqual(self.initramfs.read_text(), INITRAMFS.replace('"xz"', '"zstd"').replace('-9e', '-3 -T0'))
        config = (self.profile / "pacman.conf").read_text()
        self.assertEqual(config, PACMAN.replace("ParallelDownloads = 5", "ParallelDownloads = 8"))
        MODULE.configure(self.profile, "fast", 8)
        self.assertEqual((self.profile / "profiledef.sh").read_text(), output)
        self.assertEqual((self.profile / "pacman.conf").read_text(), config)

    def test_compact_preserves_upstream_compression(self):
        MODULE.configure(self.profile, "compact", 5)
        self.assertEqual((self.profile / "profiledef.sh").read_text(), PROFILE)
        self.assertEqual(self.initramfs.read_text(), INITRAMFS)

    def test_missing_download_setting(self):
        (self.profile / "pacman.conf").write_text(PACMAN.replace("ParallelDownloads = 5\n", ""))
        MODULE.configure(self.profile, "fast", 8)
        self.assertIn("[options]\nParallelDownloads = 8\n", (self.profile / "pacman.conf").read_text())

    def test_invalid_settings_do_not_mutate_profile(self):
        for compression, downloads in (("unknown", 8), ("fast", 0), ("fast", 17)):
            with self.assertRaises(ValueError):
                MODULE.configure(self.profile, compression, downloads)
        self.assertEqual((self.profile / "profiledef.sh").read_text(), PROFILE)
        self.assertEqual((self.profile / "pacman.conf").read_text(), PACMAN)
        self.assertEqual(self.initramfs.read_text(), INITRAMFS)


if __name__ == "__main__":
    unittest.main()
