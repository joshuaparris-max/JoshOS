import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from brand_boot import ART, ART_SHA256, LAYOUT, configure


class BootBrandingTests(unittest.TestCase):
    def test_default_art_and_recovery_preserved(self):
        with tempfile.TemporaryDirectory() as tmp:
            profile = Path(tmp)
            syslinux = profile / 'syslinux'
            syslinux.mkdir()
            head = syslinux / 'archiso_head.cfg'
            head.write_text('SERIAL 0 115200\nUI vesamenu.c32\nMENU TITLE Arch Linux\n'
                            'MENU BACKGROUND splash.png\nMENU VSHIFT 10\nMENU ROWS 7\n'
                            'MENU TABMSGROW 14\nMENU CMDLINEROW 14\nMENU HELPMSGROW 16\n'
                            'MENU HELPMSGENDROW 29\nMENU CLEAR\nMENU IMMEDIATE\n')
            (syslinux / 'splash.png').write_bytes(b'upstream')
            linux = syslinux / 'archiso_sys-linux.cfg'
            content = ('LABEL arch\nAPPEND %KERNEL_PARAMS%\nLABEL joshsafe\n'
                       'APPEND josh.safegraphics=1 %KERNEL_PARAMS%\nLABEL archspeech\n'
                       'APPEND accessibility=on %KERNEL_PARAMS%\n')
            linux.write_text(content + 'It allows you to install Arch Linux or perform system maintenance.\n')
            (syslinux / 'archiso_sys.cfg').write_text('DEFAULT arch\nTIMEOUT 20\n')
            efi = profile / 'efiboot/loader/entries'
            efi.mkdir(parents=True)
            entry = efi / 'safe.conf'
            entry.write_text('title Josh OS Live (Safe Graphics, UEFI)\noptions josh.safegraphics=1\n')
            before_efi = entry.read_bytes()
            configure(profile)
            first = head.read_text()
            configure(profile)
            self.assertEqual(first, head.read_text())
            self.assertEqual((syslinux / 'splash.png').read_bytes(), ART.read_bytes())
            self.assertEqual(hashlib.sha256(ART.read_bytes()).hexdigest(), ART_SHA256)
            self.assertTrue(ART.read_bytes().startswith(b'\xff\xd8'))
            for key, value in LAYOUT.items():
                self.assertEqual(first.splitlines().count(f'MENU {key} {value}'), 1)
            self.assertIn('SERIAL 0 115200', first)
            self.assertIn('MENU IMMEDIATE', first)
            self.assertEqual(linux.read_text().split('Start the JoshOS')[0], content)
            self.assertNotIn('Arch Linux', linux.read_text())
            self.assertEqual((syslinux / 'archiso_sys.cfg').read_text(), 'DEFAULT arch\nTIMEOUT 20\n')
            self.assertEqual(entry.read_bytes(), before_efi)

    def test_unknown_menu_fails_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            syslinux = Path(tmp) / 'syslinux'
            syslinux.mkdir()
            (syslinux / 'archiso_head.cfg').write_text('UI menu.c32\n')
            with self.assertRaises(ValueError):
                configure(Path(tmp))
            self.assertFalse((syslinux / 'splash.png').exists())


if __name__ == '__main__':
    unittest.main()
