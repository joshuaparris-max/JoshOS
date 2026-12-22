"""Install JoshOS's static Stage 0 BIOS artwork in the generated ArchISO profile."""
import hashlib
from pathlib import Path
import re
import sys

ART = Path(__file__).resolve().parents[1] / 'design/boot/joshos-splash.jpg'
ART_SHA256 = 'aac3af9a2f70d619c0738aa26001bfa693b4a12c456d327a696944eb3b0a094d'
LAYOUT = {
    'TITLE': 'JoshOS - Boot Menu',
    'BACKGROUND': 'splash.png',
    'ROWS': '6',
    'VSHIFT': '0',
    'TABMSGROW': '20',
    'CMDLINEROW': '20',
    'TIMEOUTROW': '21',
    'HELPMSGROW': '22',
    'HELPMSGENDROW': '29',
}


def configure(profile: Path) -> None:
    artwork = ART.read_bytes()
    if hashlib.sha256(artwork).hexdigest() != ART_SHA256:
        raise ValueError('JoshOS boot artwork integrity failure')
    syslinux = profile / 'syslinux'
    head = syslinux / 'archiso_head.cfg'
    data = head.read_text()
    if not re.search(r'^UI\s+vesamenu\.c32\s*$', data, re.M):
        raise ValueError('Unrecognised ArchISO BIOS graphical menu')
    for key, value in LAYOUT.items():
        pattern = rf'^MENU[ \t]+{key}[ \t]+[^\n]*$'
        replacement = f'MENU {key} {value}'
        if re.search(pattern, data, re.M):
            data = re.sub(pattern, replacement, data, flags=re.M)
        else:
            data = data.rstrip('\n') + '\n' + replacement + '\n'
    # ArchISO copies only syslinux/splash.png. Syslinux detects JPEG by its
    # signature, not the suffix; this exact 640x480 baseline JPEG was rendered
    # in the QEMU BIOS menu. No graphics driver or boot dependency is added.
    (syslinux / 'splash.png').write_bytes(artwork)
    head.write_text(data)
    for cfg in syslinux.glob('*.cfg'):
        text = cfg.read_text()
        revised = text.replace('It allows you to install Arch Linux or perform system maintenance',
                               'Start the JoshOS live desktop or perform system maintenance')
        if revised != text:
            cfg.write_text(revised)
    # UEFI systemd-boot is text-only; keep its existing entries and all kernel
    # parameters, serial output, accessibility, recovery and timeout intact.


if __name__ == '__main__':
    configure(Path(sys.argv[1]))
