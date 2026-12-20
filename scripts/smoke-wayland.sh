#!/bin/bash
set -euo pipefail
iso="${1:?pass live ISO}"
[[ -f "$iso" ]] || { echo "ISO not found: $iso" >&2; exit 2; }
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
truncate -s 1G "$tmp/home"
mkfs.ext4 -q -L JOSH-DATA "$tmp/home"
accel=(-accel tcg -cpu max)
cpus=2
startup_timeout=240
stage_timeout=180
case "${JOSH_BOOT_ACCEL:-auto}" in auto|kvm|tcg) ;; *) echo 'Invalid boot accelerator' >&2; exit 2;; esac
if [[ "${JOSH_BOOT_ACCEL:-auto}" == kvm || ( "${JOSH_BOOT_ACCEL:-auto}" == auto && -r /dev/kvm && -w /dev/kvm ) ]]; then
  accel=(-accel kvm -cpu host)
  cpus=4
  startup_timeout=120
  stage_timeout=100
fi
# Overrides allow repeatable slow-host testing and small harness fixtures.
startup_timeout="${JOSH_BOOT_STARTUP_TIMEOUT:-$startup_timeout}"
stage_timeout="${JOSH_BOOT_STAGE_TIMEOUT:-$stage_timeout}"
max_timeout="${JOSH_BOOT_MAX_TIMEOUT:-720}"
for value in "$startup_timeout" "$stage_timeout" "$max_timeout"; do
  [[ "$value" =~ ^[1-9][0-9]*$ ]] || { echo 'Invalid boot timeout' >&2; exit 2; }
done
printf 'VM accelerator: %s; vCPUs: %s\n' "${accel[*]}" "$cpus"
for mode in bios uefi; do
  firmware=()
  expected=FRESH
  if [[ "$mode" == uefi ]]; then
    expected=RESTORED
    cp /usr/share/OVMF/OVMF_VARS_4M.fd "$tmp/vars"
    firmware=(-drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive "if=pflash,format=raw,file=$tmp/vars")
  fi
  log="out/boot-$mode.log"
  console="out/console-$mode.log"
  while :; do
  : >"$log"; : >"$console"
  qemu-system-x86_64 -machine q35 "${accel[@]}" "${firmware[@]}" -smp "$cpus" -m 4096 \
    -smbios type=1,manufacturer=QEMU,product=JoshOS-Acceptance \
    -boot order=d -cdrom "$iso" -drive "file=$tmp/home,format=raw,if=virtio" \
    -nic user,model=e1000 -vga virtio -display none -serial "file:$console" -serial "file:$log" \
    -audiodev none,id=silent -device intel-hda -device hda-duplex,audiodev=silent \
    -monitor none -no-reboot 2>"out/qemu-$mode.log" &
  pid=$!
  start=$SECONDS
  last_progress=$start
  progress=boot
  reason=timeout
  while (( SECONDS - start < max_timeout )); do
    if grep -Fq JOSHOS_FAIL "$log"; then reason=guest-failure; break; fi
    if ! kill -0 "$pid" 2>/dev/null; then reason=vm-exited; break; fi
    if grep -Fxq "JOSHOS_FIREFOX_$expected" <(tr -d '\r' < "$log"); then reason=complete; break; fi
    # Only meaningful, forward-moving stages reset the watchdog; repeated log
    # messages or a stuck login prompt do not prolong a broken boot.
    next=$(tr -d '\r' < "$log" | awk '
      /^JOSHOS_SESSION_STARTED$/ {if (rank < 1) {rank=1; stage="session"}}
      /^JOSHOS_STAGE wayland-output$/ {if (rank < 2) {rank=2; stage="wayland-output"}}
      /^JOSHOS_STAGE dock-audio$/ {if (rank < 3) {rank=3; stage="dock-audio"}}
      /^JOSHOS_STAGE terminal-capture$/ {if (rank < 4) {rank=4; stage="terminal-capture"}}
      /^JOSHOS_STAGE persistence$/ {if (rank < 5) {rank=5; stage="persistence"}}
      /^JOSHOS_STAGE offline-apps$/ {if (rank < 6) {rank=6; stage="offline-apps"}}
      /^JOSHOS_STAGE offline-games$/ {if (rank < 7) {rank=7; stage="offline-games"}}
      /^JOSHOS_STAGE https$/ {if (rank < 8) {rank=8; stage="https"}}
      /^JOSHOS_STAGE firefox$/ {if (rank < 9) {rank=9; stage="firefox"}}
      END {print stage}')
    if [[ -n "$next" && "$next" != "$progress" ]]; then
      progress=$next
      last_progress=$SECONDS
      printf '%s +%ss: %s\n' "$mode" "$((SECONDS-start))" "$progress"
    fi
    limit=$stage_timeout
    case "$progress" in
      boot) limit=$startup_timeout ;;
      offline-apps) (( limit >= 120 )) || limit=120 ;;
      offline-games) (( limit >= 340 )) || limit=340 ;;
      https) (( limit >= 150 )) || limit=150 ;;
      firefox) (( limit >= 230 )) || limit=230 ;;
    esac
    if (( SECONDS - last_progress >= limit )); then reason="stalled-$progress"; break; fi
    sleep 1
  done
  stop
  # KVM permission can disappear between the BIOS and UEFI launches on
  # hosted runners. Retry only a proven host accelerator-init failure,
  # before any guest serial evidence. Never retry a guest boot failure.
  if [[ "$reason" == vm-exited && "${accel[1]}" == kvm && ! -s "$log" && ! -s "$console" ]] &&
     grep -Eiq '(Could not access KVM kernel module|failed to initialize kvm|KVM acceleration not available)' "out/qemu-$mode.log"; then
    cp "out/qemu-$mode.log" "out/qemu-$mode-kvm.log"
    echo "$mode: KVM initialization failed; retrying with TCG on the same persistent disk"
    accel=(-accel tcg -cpu max)
    cpus=2
    startup_timeout="${JOSH_BOOT_STARTUP_TIMEOUT:-240}"
    stage_timeout="${JOSH_BOOT_STAGE_TIMEOUT:-180}"
    if [[ "$mode" == uefi ]]; then cp /usr/share/OVMF/OVMF_VARS_4M.fd "$tmp/vars"; fi
    continue
  fi
  break
  done
  printf '%s: %s in %ss\n' "$mode" "$reason" "$((SECONDS-start))"
  printf '%s_seconds=%s\n%s_result=%s\n' "$mode" "$((SECONDS-start))" "$mode" "$reason" >> out/boot-performance.env
  tail -c 8000 "$log"
  tail -c 3500 "$console"
  cat "out/qemu-$mode.log"
  [[ "$reason" == complete ]] || exit 1
  ! grep -Fq JOSHOS_FAIL "$log" || exit 1
  offline_marker=JOSHOS_OFFLINE_APPS_PRIMED
  [[ "$mode" == uefi ]] && offline_marker=JOSHOS_OFFLINE_APPS_RESTORED
  for marker in JOSHOS_WAYLAND_TERMINAL_READY JOSHOS_HTTPS_READY "JOSHOS_FIREFOX_$expected" "$offline_marker"; do
    grep -Fxq "$marker" <(tr -d '\r' < "$log") || { echo "missing $marker on $mode"; exit 1; }
  done
done
