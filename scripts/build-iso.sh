#!/usr/bin/env bash
# Canonical product. The pre-Wayland reference stays in build-prototype-iso.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export JOSH_ISO_EDITION="${JOSH_ISO_EDITION:-complete}"
case "$JOSH_ISO_EDITION" in lite|complete|personal) ;; *) echo "Unknown JoshOS edition" >&2; exit 2;; esac
export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct)}"
base="${ARCHISO_PROFILE:-/usr/share/archiso/configs/releng}"
profile="${GENERATED_PROFILE:-$PWD/work/josh-os-profile}"
out="${OUT_DIR:-$PWD/out}"
case "${1:-}" in --prepare-only|'') ;; *) echo 'usage: build-iso.sh [--prepare-only]' >&2; exit 2;; esac
[[ -d "$base/airootfs" ]] || { echo "Missing ArchISO releng at $base" >&2; exit 1; }
mkdir -p "$out" "$PWD/work"
# Only use a fresh or previously generated profile.
if [[ -e "$profile" ]]; then
  [[ -f "$profile/.josh-generated" && ! -L "$profile" ]] || exit 2
  rm -rf -- "$profile"
fi
mkdir -p "$profile"
cp -a "$base/." "$profile/"
touch "$profile/.josh-generated"
root="$profile/airootfs"
for pkg in $(cat iso/wayland.packages); do
  grep -qxF "$pkg" "$profile/packages.x86_64" || echo "$pkg" >> "$profile/packages.x86_64"
done
cp -a iso/overlay/. "$root/"
find "$root/usr/local" -type d -name __pycache__ -prune -exec rm -rf {} +
rm -rf "$root/etc/lightdm" "$root/etc/chromium" "$root/usr/share/xsessions"
rm -f "$root/etc/sudoers.d/10-josh-os-live" "$root/usr/share/applications/josh-os-browser.desktop" \
  "$root/usr/local/bin/"{josh-os-browser*,josh-youtube-acceptance} \
  "$root/usr/local/lib/josh-os/"{browser-*,network-control.py} \
  "$root/usr/lib/systemd/system/"{josh-os-browser-ready,josh-network-control}.service
cp -a iso/wayland/. "$root/"
units="$root/etc/systemd/system"
rm -f "$units/getty@tty1.service.d/autologin.conf" \
  "$units/multi-user.target.wants/"{sshd,iwd,systemd-networkd}.service \
  "$units/network-online.target.wants/systemd-networkd-wait-online.service" \
  "$units/sockets.target.wants/systemd-networkd.socket" "$units/dbus-org.freedesktop.network1.service"
mkdir -p "$units/multi-user.target.wants" "$units/network-online.target.wants" "$root/opt/josh-os/design"
for svc in josh-os-persistence NetworkManager systemd-resolved systemd-timesyncd seatd josh-proof josh-offline-apps; do
  ln -sfn "/usr/lib/systemd/system/$svc.service" "$units/multi-user.target.wants/$svc.service"
done
ln -sfn /usr/lib/systemd/system/NetworkManager-wait-online.service "$units/network-online.target.wants/NetworkManager-wait-online.service"
ln -sfn /usr/lib/systemd/system/graphical.target "$units/default.target"
ln -sfn /usr/lib/systemd/system/greetd.service "$units/display-manager.service"
ln -sfn /run/systemd/resolve/stub-resolv.conf "$root/etc/resolv.conf"
cp design/tokens.json "$root/opt/josh-os/design/"
scan=9ead665b6af989e9825a061f4c47b6ae13733045
file="$root/opt/josh-os/parrisscan.py"
if [[ -n "${PARRISSCAN_SOURCE:-}" ]]; then
  cp "$PARRISSCAN_SOURCE" "$file"
else
  curl --retry 3 -fsSL "https://raw.githubusercontent.com/Parris-Tech-Services/ParrisScan/$scan/linux/parrisscan.py" -o "$file"
fi
python3 scripts/test-bundle-apps.py
python3 scripts/bundle-apps.py "$root"
printf 'EDITION="%s"\n' "$JOSH_ISO_EDITION" > "$out/edition"
cp "$root/opt/josh-os/apps/installed.json" "$out/app-bundle.json"
python3 scripts/prepare-live.py "$profile" "$(git rev-parse HEAD)" "$scan"
python3 -m unittest discover -s tests -p test_boot_branding.py
python3 scripts/brand_boot.py "$profile"
compression="${JOSH_ISO_COMPRESSION:-fast}"
downloads="${JOSH_ISO_DOWNLOADS:-8}"
python3 scripts/iso_build_profile.py "$profile" --compression "$compression" --downloads "$downloads"
printf 'compression=%s\nparallel_downloads=%s\n' "$compression" "$downloads" > "$out/build-performance.env"
cp "$root/etc/josh-os-release" "$out/build-info"
cp "$profile/packages.x86_64" "$out/package-inputs"
if [[ "${1:-}" == --prepare-only ]]; then exit 0; fi
build="$(mktemp -d "$PWD/work/archiso.XXXXXX")"
started=$SECONDS
mkarchiso -v -r -w "$build" -o "$out" "$profile"
printf 'mkarchiso_seconds=%s\n' "$((SECONDS - started))" >> "$out/build-performance.env"
(cd "$out"; sha256sum josh-os-*.iso > SHA256SUMS; sha256sum -c SHA256SUMS)
printf 'iso_bytes=%s\n' "$(stat -c %s "$out"/josh-os-*.iso | awk '{sum += $1} END {printf "%.0f", sum}')" >> "$out/build-performance.env"
cat "$out/build-performance.env"
