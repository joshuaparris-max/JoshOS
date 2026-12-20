#!/usr/bin/env bash
set -euo pipefail
iso="${1:?pass live ISO}"
tmp="$(mktemp -d)"
pid=
stop() {
  if [[ -n "$pid" ]]; then kill "$pid" 2>/dev/null || :; wait "$pid" || :; pid=; fi
}
trap 'stop; rm -rf "$tmp"' EXIT
truncate -s 1G "$tmp/home"
mkfs.ext4 -q -L JOSH-DATA "$tmp/home"
accel=(-accel tcg -cpu max)
if [[ -r /dev/kvm && -w /dev/kvm ]]; then accel=(-accel kvm -cpu host); fi
for mode in bios uefi; do
  firmware=()
  expected=FRESH
  if [[ "$mode" == uefi ]]; then
    expected=RESTORED
    cp /usr/share/OVMF/OVMF_VARS_4M.fd "$tmp/vars"
    firmware=(-drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive "if=pflash,format=raw,file=$tmp/vars")
  fi
  log="out/boot-$mode.log"
  : >"$log"
  qemu-system-x86_64 -machine q35 "${accel[@]}" "${firmware[@]}" -smp 2 -m 3072 \
    -smbios type=1,manufacturer=QEMU,product=JoshOS-Acceptance \
    -boot order=d -cdrom "$iso" -drive "file=$tmp/home,format=raw,if=virtio" \
    -nic user,model=e1000 -vga virtio -display none -serial "file:$log" \
    -audiodev none,id=silent -device intel-hda -device hda-duplex,audiodev=silent \
    -monitor none -no-reboot 2>"out/qemu-$mode.log" &
  pid=$!
  for n in {1..600}; do
    if grep -Fq JOSHOS_FAIL "$log" || ! kill -0 "$pid" 2>/dev/null; then break; fi
    if grep -Fq "JOSHOS_FIREFOX_$expected" "$log"; then break; fi
    if (( n % 45 == 0 )); then tail -c 800 "$log"; fi
    sleep 1
  done
  stop
  tail -c 3500 "$log"
  cat "out/qemu-$mode.log"
  if grep -Fq JOSHOS_FAIL "$log"; then
    echo "Desktop acceptance reported failure on $mode" >&2
    exit 1
  fi
  for marker in JOSHOS_WAYLAND_TERMINAL_READY JOSHOS_HTTPS_READY "JOSHOS_FIREFOX_$expected"; do
    grep -Fxq "$marker" <(tr -d '\r' < "$log") || { echo "missing $marker on $mode"; exit 1; }
  done
done
