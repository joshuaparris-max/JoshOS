"""Finish and verify the product profile before invoking mkarchiso."""
import hashlib
import os
from pathlib import Path
import sys

profile = Path(sys.argv[1])
root = profile / 'airootfs'
scan = root / 'opt/josh-os/parrisscan.py'
if hashlib.sha256(scan.read_bytes()).hexdigest() != '5a775cd821f7fde3da74728e7d4183bdc7d4d7b621479af13e84e37950aa372e':
    sys.exit('ParrisScan integrity failure')
(root / 'etc/josh-os-release').write_text(
    f'NAME="Josh OS"\nSTAGE="0-wayland-live"\nBUILD="{sys.argv[2]}"\n'
    f'PARRISSCAN="{sys.argv[3]}"\nSOURCE_DATE_EPOCH="{os.environ["SOURCE_DATE_EPOCH"]}"\n')
shadow = root / 'etc/shadow'
shadow.write_text(shadow.read_text().replace('root::', 'root:!:'))
hook = root / 'etc/pacman.d/hooks/20-josh-live-user.hook'
hook.write_text(hook.read_text().replace("-p ''", "-p '!'"))
with (profile / 'profiledef.sh').open('a') as out:
    print('\niso_name="josh-os"\niso_publisher="Josh OS"\niso_application="Josh OS Wayland Live"',file=out)
    for directory in ['usr/local/bin','usr/local/lib/josh-os']:
        for path in sorted((root/directory).glob('josh-*' if directory.endswith('/bin') else '*')):
            if path.is_file():
                path.chmod(0o755)
                print(f'file_permissions["/{path.relative_to(root)}"]="0:0:0755"',file=out)
for filename, old, new in [('syslinux/archiso_sys.cfg','TIMEOUT 150','TIMEOUT 20'),
                            ('efiboot/loader/loader.conf','timeout 15','timeout 2')]:
    path=profile/filename
    data=path.read_text().replace(old,new)
    if new not in data:
        sys.exit(f'Unrecognised boot menu: {filename}')
    path.write_text(data)
for path in [profile/'syslinux/archiso_sys-linux.cfg', *sorted((profile/'efiboot/loader/entries').glob('*linux*.conf'))]:
    data=path.read_text().replace('Arch Linux install medium','Josh OS Live')
    path.write_text(data.replace('%KERNEL_PARAMS%', '%KERNEL_PARAMS% console=ttyS0,115200 console=tty0'))
for path in ['etc/xdg/labwc/autostart','etc/greetd/config.toml','usr/local/bin/josh-os-session',
             'usr/lib/systemd/system/josh-proof.service','usr/local/lib/josh-os/desktop-test']:
    if not (root/path).is_file():
        sys.exit(f'Missing required file {path}')
