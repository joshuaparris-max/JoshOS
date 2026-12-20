"""Tune generated ArchISO profiles without changing packages or trust policy."""
import argparse
from pathlib import Path
import re


def configure(profile: Path, compression: str, downloads: int) -> None:
    if compression not in ("fast", "compact") or not 1 <= downloads <= 16:
        raise ValueError("Invalid ISO build settings")

    definition = profile / "profiledef.sh"
    pacman = profile / "pacman.conf"
    initramfs = profile / "airootfs/etc/mkinitcpio.conf.d/archiso.conf"
    init_options = initramfs.read_text()
    original = definition.read_text()
    options = pacman.read_text()

    if not re.search(r"""(?m)^airootfs_image_type=["']?squashfs["']?\s*$""", original):
        raise ValueError("Expected ArchISO SquashFS profile")
    if compression == "fast":
        original, count = re.subn(
            r"(?m)^airootfs_image_tool_options=.*$",
            "airootfs_image_tool_options=('-comp' 'zstd' '-Xcompression-level' '3' '-b' '1M')",
            original,
        )
        if count != 1:
            raise ValueError("Unrecognised ArchISO compression options")
        init_options, count = re.subn(
            r'(?m)^COMPRESSION=.*
    options, count = re.subn(
        r"(?m)^[ \t]*#?[ \t]*ParallelDownloads[ \t]*=.*$",
        f"ParallelDownloads = {downloads}",
        options,
    )
    if count == 0:
        options, count = re.subn(r"(?m)^\[options\][ \t]*$", f"[options]\nParallelDownloads = {downloads}", options)
    if count != 1:
        raise ValueError("Unrecognised pacman download configuration")

    definition.write_text(original)
    pacman.write_text(options)
    initramfs.write_text(init_options)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", type=Path)
    parser.add_argument("--compression", choices=("fast", "compact"), default="fast")
    parser.add_argument("--downloads", type=int, default=8)
    args = parser.parse_args()
    configure(args.profile, args.compression, args.downloads)
, 'COMPRESSION="zstd"', init_options
        )
        if count != 1:
            raise ValueError("Unrecognised initramfs compression setting")
        init_options, count = re.subn(
            r'(?m)^COMPRESSION_OPTIONS=.*
    options, count = re.subn(
        r"(?m)^[ \t]*#?[ \t]*ParallelDownloads[ \t]*=.*$",
        f"ParallelDownloads = {downloads}",
        options,
    )
    if count == 0:
        options, count = re.subn(r"(?m)^\[options\][ \t]*$", f"[options]\nParallelDownloads = {downloads}", options)
    if count != 1:
        raise ValueError("Unrecognised pacman download configuration")

    definition.write_text(original)
    pacman.write_text(options)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", type=Path)
    parser.add_argument("--compression", choices=("fast", "compact"), default="fast")
    parser.add_argument("--downloads", type=int, default=8)
    args = parser.parse_args()
    configure(args.profile, args.compression, args.downloads)
, 'COMPRESSION_OPTIONS=(-3 -T0)', init_options
        )
        if count != 1:
            raise ValueError("Unrecognised initramfs compression options")
    options, count = re.subn(
        r"(?m)^[ \t]*#?[ \t]*ParallelDownloads[ \t]*=.*$",
        f"ParallelDownloads = {downloads}",
        options,
    )
    if count == 0:
        options, count = re.subn(r"(?m)^\[options\][ \t]*$", f"[options]\nParallelDownloads = {downloads}", options)
    if count != 1:
        raise ValueError("Unrecognised pacman download configuration")

    definition.write_text(original)
    pacman.write_text(options)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", type=Path)
    parser.add_argument("--compression", choices=("fast", "compact"), default="fast")
    parser.add_argument("--downloads", type=int, default=8)
    args = parser.parse_args()
    configure(args.profile, args.compression, args.downloads)
