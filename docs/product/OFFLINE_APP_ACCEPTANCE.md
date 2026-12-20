# Bundled app offline acceptance (PORT-05/06)

2026-12-20. Automated software acceptance slice; no physical T61 verification.

## What runs

The product ISO boot-acceptance job (`scripts/smoke-wayland.sh`) already boots
the candidate twice against one persistent home disk: BIOS first, UEFI second.
`iso/wayland/usr/local/lib/josh-os/desktop-test` now adds an `offline-games`
stage that runs `offline-apps-acceptance` with Node and headless Firefox:

## Coverage

- The stage is after `offline-apps --probe`, so every pinned app file and CSP
  header is checked before browser launch.
- `offline-apps-acceptance` uses Firefox's WebDriver BiDi endpoint directly
  (no Playwright, driver binary, remote service or modified upstream files).
- First boot: start each game through its UI (New Run/New Campaign), perform one
  further interaction (map-node selection, modal confirmation, combat action),
  write the game's local save, and reject any non-local page resource listed by
  the Performance API.
- Second boot on the same disk: confirm the save survived, then use
  Continue/Load and confirm the game state resumes.
- LLM Gladiator Arena is included in the second batch and gets launch, sample
  fighter input, simulation output and no-external-resource checks. It has no
  save feature, so save/reboot is not applicable to it.

Markers emitted on the guest serial log:

- `JOSHOS_OFFLINE_APP_OK <registry-id> first|second`
- `JOSHOS_OFFLINE_APPS_PRIMED` (first boot) / `JOSHOS_OFFLINE_APPS_RESTORED` (second)
- failures emit `JOSHOS_OFFLINE_APPS_FAIL` and the existing `JOSHOS_FAIL` stage
  handler fails the boot-acceptance job without writing the primed marker.

## Physical and runtime gaps

- This is QEMU headless Firefox with software rendering, not a physical ThinkPad
  T61, low-spec USB or real GPU/audio/input acceptance.
- Interactive feel, audio, touch, accessibility beyond page loading, long-play
  balance, save migration across app versions and multi-user profiles remain
  open. Physical T61 evidence is separate and blocked under issue #61.
- The acceptance proves browser-side launch/input/save/reboot for the nominated
  apps; it does not prove every game's full content or cloud features.
