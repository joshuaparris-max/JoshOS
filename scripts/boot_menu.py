"""Keep the generated ArchISO boot menu in the Josh OS shape.

The default entry stays on the normal kernel modesetting (KMS) path. An
explicit Safe Graphics entry adds ``josh.safegraphics=1`` so the live session
uses the software compositor and client renderer while KMS remains enabled.
The entry deliberately does not add ``nomodeset``: Wayland support without KMS
is not guaranteed and must not be promised by the boot menu.
"""
from pathlib import Path

CONSOLE_PARAMS = "console=ttyS0,115200 console=tty0"
SAFE_PARAM = "josh.safegraphics=1"
SAFE_SYSLINUX_LABEL = "joshsafe"
SAFE_EFI_FILENAME = "01-archiso-linux-safe-graphics.conf"

SAFE_SYSLINUX_ENTRY = f"""# Josh OS safe graphics: software renderer, KMS remains enabled.
LABEL {SAFE_SYSLINUX_LABEL}
TEXT HELP
Boot Josh OS Live with the compositor and clients using software rendering
and the hardware cursor disabled. Kernel modesetting (KMS) remains enabled.
Choose this if the normal graphics session is corrupted or fails.
ENDTEXT
MENU LABEL Josh OS Live (%ARCH%, BIOS) - Safe Graphics
LINUX /%INSTALL_DIR%/boot/%ARCH%/vmlinuz-linux
INITRD /%INSTALL_DIR%/boot/%ARCH%/initramfs-linux.img
APPEND archisobasedir=%INSTALL_DIR% archisosearchuuid=%ARCHISO_UUID% {SAFE_PARAM} %KERNEL_PARAMS%
"""

SAFE_EFI_ENTRY = f"""title    Josh OS Live (Safe Graphics, UEFI)
sort-key 015
linux    /%INSTALL_DIR%/boot/%ARCH%/vmlinuz-linux
initrd   /%INSTALL_DIR%/boot/%ARCH%/initramfs-linux.img
options  archisobasedir=%INSTALL_DIR% archisosearchuuid=%ARCHISO_UUID% {SAFE_PARAM} %KERNEL_PARAMS%
"""


def _require_file(path: Path) -> None:
    if not path.is_file():
        raise ValueError(f"Missing required boot configuration: {path}")


def _replace_timeout(profile: Path, filename: str, old: str, new: str) -> None:
    path = profile / filename
    _require_file(path)
    data = path.read_text()
    if old in data:
        data = data.replace(old, new)
    elif new not in data:
        raise ValueError(f"Unrecognised boot menu timeout in {filename}")
    path.write_text(data)


def _rewrite_syslinux(profile: Path) -> None:
    path = profile / "syslinux/archiso_sys-linux.cfg"
    _require_file(path)
    data = path.read_text().replace("Arch Linux install medium", "Josh OS Live")
    if f"LABEL {SAFE_SYSLINUX_LABEL}" not in data:
        safe_entry = SAFE_SYSLINUX_ENTRY
        for marker in ("# Accessibility boot option", "LABEL archspeech"):
            if marker in data:
                data = data.replace(marker, safe_entry + "\n" + marker, 1)
                break
        else:
            data = data.rstrip("\n") + "\n\n" + safe_entry
    path.write_text(data)


def _rewrite_efi(profile: Path) -> None:
    entries = profile / "efiboot/loader/entries"
    if not entries.is_dir():
        raise ValueError("Missing required EFI boot entry directory")
    linux_entries = sorted(entries.glob("*linux*.conf"))
    if not linux_entries:
        raise ValueError("Missing required EFI Linux boot entry")
    for path in linux_entries:
        data = path.read_text().replace("Arch Linux install medium", "Josh OS Live")
        path.write_text(data)
    safe_path = entries / SAFE_EFI_FILENAME
    if not safe_path.exists():
        safe_path.write_text(SAFE_EFI_ENTRY)


def _add_console_params(profile: Path) -> None:
    entries = profile / "efiboot/loader/entries"
    paths = [profile / "syslinux/archiso_sys-linux.cfg", *sorted(entries.glob("*linux*.conf"))]
    for path in paths:
        data = path.read_text()
        marker = f"%KERNEL_PARAMS% {CONSOLE_PARAMS}"
        if marker not in data:
            data = data.replace("%KERNEL_PARAMS%", marker)
        path.write_text(data)


def configure(profile: Path) -> None:
    """Rewrite the ArchISO boot menu in an already generated profile."""
    for filename, old, new in (
        ("syslinux/archiso_sys.cfg", "TIMEOUT 150", "TIMEOUT 20"),
        ("efiboot/loader/loader.conf", "timeout 15", "timeout 2"),
    ):
        _replace_timeout(profile, filename, old, new)
    _rewrite_syslinux(profile)
    _rewrite_efi(profile)
    _add_console_params(profile)
