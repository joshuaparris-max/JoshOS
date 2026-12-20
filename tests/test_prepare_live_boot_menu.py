import importlib.util
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location(
    "boot_menu", Path(__file__).resolve().parents[1] / "scripts/boot_menu.py"
)
BOOT_MENU = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BOOT_MENU)

SYSLINUX = """LABEL arch
TEXT HELP
Boot the Arch Linux install medium on BIOS.
ENDTEXT
MENU LABEL Arch Linux install medium (%ARCH%, BIOS)
LINUX /%INSTALL_DIR%/boot/%ARCH%/vmlinuz-linux
INITRD /%INSTALL_DIR%/boot/%ARCH%/initramfs-linux.img
APPEND archisobasedir=%INSTALL_DIR% archisosearchuuid=%ARCHISO_UUID% %KERNEL_PARAMS%

# Accessibility boot option
LABEL archspeech
MENU LABEL Arch Linux install medium (%ARCH%, BIOS) with ^speech
LINUX /%INSTALL_DIR%/boot/%ARCH%/vmlinuz-linux
INITRD /%INSTALL_DIR%/boot/%ARCH%/initramfs-linux.img
APPEND archisobasedir=%INSTALL_DIR% archisosearchuuid=%ARCHISO_UUID% accessibility=on %KERNEL_PARAMS%
"""

EFI_ENTRY = """title    Arch Linux install medium (%ARCH%, UEFI)
sort-key 01
linux    /%INSTALL_DIR%/boot/%ARCH%/vmlinuz-linux
initrd   /%INSTALL_DIR%/boot/%ARCH%/initramfs-linux.img
options  archisobasedir=%INSTALL_DIR% archisosearchuuid=%ARCHISO_UUID% %KERNEL_PARAMS%
"""


class BootMenuTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.profile = Path(self.directory.name)
        (self.profile / "syslinux").mkdir()
        entries = self.profile / "efiboot/loader/entries"
        entries.mkdir(parents=True)
        (self.profile / "syslinux/archiso_sys.cfg").write_text(
            "DEFAULT arch\nTIMEOUT 150\nINCLUDE archiso_sys-linux.cfg\n"
        )
        (self.profile / "syslinux/archiso_sys-linux.cfg").write_text(SYSLINUX)
        (self.profile / "efiboot/loader/loader.conf").write_text(
            "timeout 15\ndefault 01-archiso-linux.conf\n"
        )
        (entries / "01-archiso-linux.conf").write_text(EFI_ENTRY)
        (entries / "02-archiso-speech-linux.conf").write_text(
            EFI_ENTRY.replace("sort-key 01", "sort-key 02").replace(
                "%KERNEL_PARAMS%", "accessibility=on %KERNEL_PARAMS%"
            )
        )

    def test_default_entry_stays_first_and_keeps_kms(self):
        BOOT_MENU.configure(self.profile)
        data = (self.profile / "syslinux/archiso_sys-linux.cfg").read_text()
        self.assertIn("DEFAULT arch", (self.profile / "syslinux/archiso_sys.cfg").read_text())
        self.assertLess(data.index("LABEL arch\n"), data.index("LABEL joshsafe"))
        self.assertLess(data.index("LABEL joshsafe"), data.index("LABEL archspeech"))
        default = data.split("LABEL arch\n", 1)[1].split("LABEL ", 1)[0]
        self.assertNotIn("josh.safegraphics=1", default)
        self.assertNotIn("nomodeset", default)

    def test_explicit_safe_graphics_entries_preserve_kms(self):
        BOOT_MENU.configure(self.profile)
        syslinux = (self.profile / "syslinux/archiso_sys-linux.cfg").read_text()
        safe = syslinux.split("LABEL joshsafe\n", 1)[1].split("# Accessibility", 1)[0]
        self.assertIn("josh.safegraphics=1", safe)
        self.assertNotIn("nomodeset", safe)
        self.assertIn("software rendering", safe.lower())
        safe_efi = (
            self.profile / "efiboot/loader/entries" / BOOT_MENU.SAFE_EFI_FILENAME
        ).read_text()
        self.assertIn("Josh OS Live (Safe Graphics, UEFI)", safe_efi)
        self.assertIn("sort-key 015", safe_efi)
        self.assertIn("josh.safegraphics=1", safe_efi)
        self.assertNotIn("nomodeset", safe_efi)
        for path in [
            self.profile / "syslinux/archiso_sys-linux.cfg",
            *sorted((self.profile / "efiboot/loader/entries").glob("*.conf")),
        ]:
            text = path.read_text()
            self.assertNotIn("nomodeset", text, path.name)
            self.assertIn(
                "%KERNEL_PARAMS% console=ttyS0,115200 console=tty0", text, path.name
            )

    def test_boot_menu_rewrite_is_idempotent(self):
        BOOT_MENU.configure(self.profile)
        files = [
            self.profile / "syslinux/archiso_sys-linux.cfg",
            self.profile / "efiboot/loader/entries/01-archiso-linux.conf",
            self.profile / "efiboot/loader/entries/02-archiso-speech-linux.conf",
            self.profile / "efiboot/loader/entries" / BOOT_MENU.SAFE_EFI_FILENAME,
        ]
        before = {path: path.read_text() for path in files}
        BOOT_MENU.configure(self.profile)
        for path, contents in before.items():
            self.assertEqual(path.read_text(), contents, path.name)
        syslinux = files[0].read_text()
        self.assertEqual(syslinux.count("LABEL joshsafe"), 1)
        self.assertEqual(syslinux.count("console=ttyS0,115200 console=tty0"), 3)

    def test_missing_boot_configuration_fails_loudly(self):
        (self.profile / "efiboot/loader/loader.conf").unlink()
        with self.assertRaises(ValueError):
            BOOT_MENU.configure(self.profile)


if __name__ == "__main__":
    unittest.main()
