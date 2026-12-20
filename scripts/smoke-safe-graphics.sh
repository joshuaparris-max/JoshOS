#!/bin/bash
set -euo pipefail
iso="${1:?pass the product live ISO}"
[[ -f "$iso" ]] || { echo "ISO not found: $iso" >&2; exit 2; }
for tool in qemu-system-x86_64 7z mkfs.ext4; do
  command -v "$tool" >/dev/null || { echo "Required tool not found: $tool" >&2; exit 2; }
done

mkdir -p out
tmp="$(mktemp -d)"
pid=
stop() {
  if [[ -n "$pid" ]]; then
    kill "$pid" 2>/dev/null || :
    for _ in {1..20}; do
      kill -0 "$pid" 2>/dev/null || break
      sleep 0.1
    done
    kill -KILL "$pid" 2>/dev/null || :
    wait "$pid" || :
    pid=
  fi
}
trap 'stop; rm -rf "$tmp"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Direct kernel boot selects the safe-graphics kernel parameter without waiting
# for a boot-menu keypress. The generated BIOS/UEFI menu entries are covered by
# tests/test_prepare_live_boot_menu.py; this QEMU run proves the same parameter
# reaches a real software-rendered Wayland session.
#
# ArchISO's initramfs finds the live medium using archisosearchuuid. Current
# builds use a timestamp and place /boot/<timestamp>.uuid on the ISO. Use that
# marker so direct-kernel boot finds the same medium as the generated entries;
# the ISO volume label is not the search value.
7z x -y -o"$tmp/iso" "$iso" 'arch/boot/x86_64/*' 'boot/*.uuid' >/dev/null
kernel="$tmp/iso/arch/boot/x86_64/vmlinuz-linux"
initrd="$tmp/iso/arch/boot/x86_64/initramfs-linux.img"
[[ -s "$kernel" && -s "$initrd" ]] || {
  echo "ISO did not contain the expected archiso kernel/initramfs" >&2
  exit 1
}
shopt -s nullglob
uuid_files=("$tmp/iso"/boot/*.uuid)
shopt -u nullglob
[[ "${#uuid_files[@]}" -eq 1 ]] || {
  echo "ISO did not contain exactly one /boot/*.uuid search marker" >&2
  exit 1
}
archiso_uuid="$(basename "${uuid_files[0]}" .uuid)"
case "$archiso_uuid" in
  ''|*[!A-Za-z0-9_.-]*) echo "Unrecognised archiso search UUID: $archiso_uuid" >&2; exit 1 ;;
esac

accel=(-accel tcg -cpu max)
cpus=2
if [[ "${JOSH_BOOT_ACCEL:-auto}" == kvm || ( "${JOSH_BOOT_ACCEL:-auto}" == auto && -r /dev/kvm && -w /dev/kvm ) ]]; then
  accel=(-accel kvm -cpu host)
  cpus=4
fi
timeout_seconds="${JOSH_SAFE_GRAPHICS_TIMEOUT:-300}"
[[ "$timeout_seconds" =~ ^[1-9][0-9]*$ ]] || {
  echo 'Invalid JOSH_SAFE_GRAPHICS_TIMEOUT' >&2
  exit 2
}

# The acceptance desktop test checks persistent-home wiring after the Wayland
# terminal marker. Attach the same disposable JOSH-DATA disk as smoke-wayland
# so a missing test disk cannot turn a graphics pass into a harness failure.
truncate -s 1G "$tmp/home"
mkfs.ext4 -q -L JOSH-DATA "$tmp/home"

log="out/safe-graphics.log"
console="out/safe-graphics-console.log"
: >"$log"
: >"$console"
qemu-system-x86_64 -machine q35 "${accel[@]}" -smp "$cpus" -m 4096 \
  -kernel "$kernel" -initrd "$initrd" \
  -append "archisobasedir=arch archisosearchuuid=$archiso_uuid josh.safegraphics=1 console=ttyS0,115200 console=tty0" \
  -drive "file=$iso,media=cdrom,readonly=on" \
  -drive "file=$tmp/home,format=raw,if=virtio" \
  -smbios type=1,manufacturer=QEMU,product=JoshOS-Acceptance \
  -nic user,model=e1000 -vga virtio -display none \
  -serial "file:$console" -serial "file:$log" \
  -audiodev none,id=silent -device intel-hda -device hda-duplex,audiodev=silent \
  -monitor none -no-reboot 2>"out/qemu-safe-graphics.log" &
pid=$!
start=$SECONDS
reason=timeout
while (( SECONDS - start < timeout_seconds )); do
  if grep -Fq JOSHOS_FAIL "$log"; then reason=guest-failure; break; fi
  if ! kill -0 "$pid" 2>/dev/null; then reason=vm-exited; break; fi
  if grep -Fqx "JOSHOS_WAYLAND_TERMINAL_READY" <(tr -d '\r' < "$log") &&
     grep -Fqx "JOSHOS_GRAPHICS mode=software reason=safe-graphics" <(tr -d '\r' < "$log"); then
    reason=complete
    break
  fi
  sleep 1
done
stop
printf 'safe-graphics-boot: %s in %ss\n' "$reason" "$((SECONDS - start))"
printf 'safe_graphics_seconds=%s\nsafe_graphics_result=%s\n' "$((SECONDS - start))" "$reason" >> out/boot-performance.env
tail -c 6000 "$log"
tail -c 2500 "$console"
cat out/qemu-safe-graphics.log
[[ "$reason" == complete ]] || exit 1
grep -Fqx "JOSHOS_GRAPHICS mode=software reason=safe-graphics" <(tr -d '\r' < "$log")
grep -Fqx "JOSHOS_WAYLAND_TERMINAL_READY" <(tr -d '\r' < "$log")
! grep -Fq "JOSHOS_GRAPHICS_WARNING nomodeset=1" "$log"
