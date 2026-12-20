# JoshOS boot artwork

Owner-approved generated Stage 0 Live artwork, prepared as a baseline 640×480 JPEG for legacy VESA boot menus. The canonical product build automatically installs it into the generated ArchISO BIOS menu (including lite, complete and personal editions) via `scripts/brand_boot.py`. The `splash.png` destination is required by ArchISO; Syslinux recognises the JPEG signature.

The existing default entry, timeout, kernel parameters, serial logging, accessibility and any Safe Graphics/recovery entries are unchanged. UEFI systemd-boot remains text-only. This is a bootloader background, not a Linux kernel/Plymouth splash, nor a change to the independent native kernel. No additional graphics dependencies are introduced.

Artwork SHA-256: `aac3af9a2f70d619c0738aa26001bfa693b4a12c456d327a696944eb3b0a094d`.

Update the asset and its checksum together. Run `python3 -m unittest discover -s tests -p test_boot_branding.py -v` and the product ISO acceptance workflow. Verify legibility at 640×480 before changing the menu layout.
