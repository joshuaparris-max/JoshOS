# Product-track roadmap

Each stage should produce something testable rather than a pile of scaffolding.

## Stage 0 — shell prototype and live ISO

- [x] movable/resizable windows
- [x] focus, minimise and maximise
- [x] edge snapping with preview
- [x] dock, menu bar and clock
- [x] design token pipeline
- [x] light/dark themes, accent colours and wallpapers
- [x] notifications
- [x] About, Files, Terminal, Editor and Settings prototypes
- [x] ArchISO build pipeline
- [ ] **UN-20261024-155-0016** keyboard-driven window management
- [ ] **UN-20261024-155-0017** global launcher / command palette
- [ ] **UN-20261024-155-0018** tiling beyond halves
- [ ] **UN-20261024-155-0019** manual VirtualBox smoke test of the generated ISO

## Stage 1 — Josh OS 1.x: real desktop, Linux underneath

- [x] choose a Linux-backed compatibility path for the first usable product
- [ ] **UN-20261024-155-0024** spike both Smithay and wlroots before choosing
- [ ] **UN-20261024-155-0025** implement a Wayland compositor
- [ ] **UN-20261024-155-0026** port the shared window model
- [ ] **UN-20261024-155-0027** real panel, dock, launcher and notification surfaces
- [ ] **UN-20261024-155-0028** Settings backed by real system services
- [ ] **UN-20261024-155-0029** installer
- [ ] **UN-20261024-155-0030** signed app repository and Flatpak application packaging/update story
- [ ] **UN-20261024-155-0031** Wine-managed Windows application compatibility layer
- [ ] **UN-20261024-155-0032** accessibility and keyboard-navigation pass

## Stage 2 — own more userland where it helps

- [ ] **UN-20261024-155-0036** Josh file-service/API model
- [ ] **UN-20261024-155-0037** Josh session/device concepts
- [ ] **UN-20261024-155-0038** Josh application manifest/capability model
- [ ] **UN-20261024-155-0039** stable app-facing APIs insulated from Linux implementation details

## Stage 3 — converge with the native Josh kernel

The independent kernel already boots and produces its own ISO. The long-term
goal is to make Josh applications, window concepts and system APIs portable
enough to run there as the kernel gains processes, filesystems, drivers and
services.

The kernel track is real engineering, but the usable desktop does not wait for
it to reinvent every modern PC driver.

## Cross-stage portfolio integration (2026-12-20)
[Portfolio integration and remaining audit](PORTFOLIO_INTEGRATION.md) defines PORT-01–07 and maps existing capabilities to HW/UX/SIG tasks. Stage 0 prototypes reuse tested interaction patterns; Stage 1 consumes JoshHub/JoshMemory registry IDs and signed install manifests, adapts existing diagnostics and verifies approved app launch; Stage 2 promotes stable portable service contracts and opt-in adapters; Stage 3 ports those contracts to the native kernel, not Linux-specific binaries. Do not rebuild JoshHub, JoshMemory, ForgeGrid, AgentWitness, ParrisScan or the app catalogue inside JoshOS. These are proposed dependencies and separate product gates, not completed native phases.

## Josh Collection — default preinstalled home-built software and games (PORT-05/06)

Every future Linux-backed product ISO must ship the maximum safe, useful, locally runnable subset of the existing JoshHub/JoshMemory portfolio, accessible from the ordinary desktop launcher on first boot without internet or a JoshHub login. Grow this collection incrementally; do not create another estate registry. Use stable public registry IDs and pinned, reviewed, explicit release-file allowlists. The native ISO remains a separate target: port these apps when the runtime, storage, graphics, audio and permissions support them, not by claiming Linux compatibility on the native kernel.

- [ ] COL-01 Add reproducible ISO packaging from an approved subset of the existing public registry, preserving source revision, integrity, attribution and package version; include a machine-readable installed inventory in each ISO. Never clone entire private or unreviewed repositories into a distributable image.
- [ ] COL-02 First offline batch: Breach Command, LLM Gladiator Arena, JoshCoach; preserve actual app code, remove remote analytics/portal scripts in the offline edition, provide normal launcher entries and verify real offline browser interactions. Preserve existing ParrisScan and existing online JoshHub/JoshSuite launchers.
- [ ] COL-03 Expand original games: Buckland Blocks, Whispering Wilds, Midnight Line, Wastes Courier, Lantern Road, JoshChess (recover playable canonical build), Energy Quest (export), JoshRS original demo only; reuse existing reviewed build outputs, never third-party game assets or private campaign saves without rights and approval.
- [ ] COL-04 Expand creativity and education: SylvieApp/Block Builder (clean public-safe export only; no child data), ParrisPiano (local MIDI dependencies), JoshBooksOnline/JoshReading (no unlicensed books), JoshCards (blank local database, no personal catalogue or built-in sync credentials), FieldNotes and other eligible registry tools.
- [ ] COL-05 Expand wellbeing, faith, development and diagnostics: Gentle Movement, HeartCalm, Sleepy, FaithHub, AppFactory, ForgeGrid, AntiSlop, AutoPatch, DoctorSuite, and other eligible personal projects. Cloud-only apps get clearly labelled opt-in launchers; no embedded tokens, health records, household topology, employer data, background remote services or privileged repair actions. Exclude private source unless a separately reviewed redistributable export is explicitly authorised.
- [ ] COL-06 Keep a small non-duplicated OS packaging allowlist keyed by canonical registry IDs, not a new portfolio inventory. Each release reports offline-installed, online-link-only, deferred/blocked and evidence. Review changed source pins, dependency licences, privacy and integrity before promotion; fail closed on missing required packages. No automatic installation from an arbitrary catalogue URL.
- [ ] COL-07 Test real app launch, interaction, offline operation, saves across restart/persistence, low-spec resource budget and installed-mode survival. Validate BIOS/UEFI ISO, checksum and actual artifact; record native-port gaps and physical T61 evidence separately. No counting link-only apps as installed. Preserve lightweight/recovery profiles and avoid background services unless a user launches the app.

### Live USB application bundle — PORT-05 / PORT-06

- [ ] Pilot: build approved pinned offline Sigil Delve, Grey March, Breach Command and Lantern Road payloads, launcher entries, separate loopback origins and VM file/integrity smoke. No network at app launch. Preserve upstream MIT licences; no private overlay.
- [ ] Browser gameplay, input, save/reboot and offline acceptance for each title; physical low-spec USB test. Only mark verified after evidence.
- [ ] Next: Voxelvale (canonical BucklandBlocks static client build, voice/assets and performance gates); FieldNotes, Echo Vault, JoshCoach, JoshCards, JoshNFCAudio, GentleMovement, FaithHub and other public-safe local-first apps after per-app rights, dependency, privacy and functional checks. Private apps including family, finance and health need authorised clean builds and owner-scoped access, never private datasets in public ISO.
- [ ] Build-time allowlist expands using existing registry IDs, exact source commit/file hashes and upstream release manifests; do not duplicate catalogue or include forks/archives. Browser/cloud/Android/Windows-only projects must be labelled and adapted or offered via the canonical JoshHub catalogue, never presented as preinstalled offline binaries.
- [ ] Add reproducible signed app-pack provenance, per-app functional tests, storage isolation, persistence/export, ISO size/RAM budgets and updates/rollback; preserve the separate native-kernel roadmap.

- [ ] Edition selection: `JOSH_ISO_EDITION=lite|complete|personal` on the existing build command. Complete is default, Lite retains core desktop/ParrisScan and omits extra games; Personal uses the same public payload plus existing authenticated JoshHub Estate access, no personal files or automatic sign-in. Distinct release naming, private opt-in local app packages and physical edition matrix remain open. Each build emits an edition and exact installed-file manifest; the catalogue is not copied.
