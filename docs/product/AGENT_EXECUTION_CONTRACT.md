# Agent execution contract — JoshOS
2026-12-20. Applies to external authorised engineering workers, not the restricted in-OS Developer Mode agent (its own sandbox rules remain binding).

## Goal and sources
Ship a reliable, beautiful, understandable, playful OS while advancing the independent full stack. Read only relevant sections of:
- [Full-stack checklist](../FULL_STACK_PROGRAMMING_PLAN.md): native/system progress and evidence.
- [Distinctive OS backlog](DISTINCTIVE_OS_BACKLOG.md): product, physical-hardware release gates and signature UX.
- [Stage0 experiments](https://github.com/Parris-Tech-Services/JoshOS-Stage0/blob/main/docs/DISTINCTIVE_DESKTOP_EXPERIMENTS.md): prototype queue, not duplicate canonical implementation.

New work supplements existing work; do not abandon or reset phases. JoshBIOS owns firmware/bootloader; JoshOS owns canonical native/product; Stage0 owns prototypes. Keep current open PRs and completed work.

## Parallel work queues
Coordinator claims exact IDs in existing JoshMemory/ForgeGrid task register if accessible, with owner, dependencies, branch and evidence; otherwise use visible GitHub issue/PR claims. Never claim unavailable tools or spawn fictitious workers. One owner per change surface; coordinate shared files. Allocate actual available workers:
- Native: follow the [runnable-outcome delivery order](../FULL_STACK_PROGRAMMING_PLAN.md#native-delivery-order--runnable-outcomes-first). Advance the one critical path (process isolation/authority/scheduler, multi-segment ELF/init/shell, then two windows); preserve current verified work. Peripheral tasks only when needed for that slice or a demonstrated hardware defect. No new broad workstreams to chase checked boxes.
- Hardware/recovery: HW-01–04 first (T61 graphics, safe rendering, secure local recovery, USB evidence); physical-device access only authorised, read-only by default.
- Product: HW-05–11, UX-01–08 by dependency; preserve existing installer/browser PRs.
- Design: prototype independent signature features in Stage0, Explain/recovery then Spaces then Workshop; upstream only proven contracts.
- Verification/release: independent AgentWitness where available; check integration, CI, artifacts, checklist and hardware evidence. No unverified completion.

## Throughput rules
1. Resume current state: inspect main SHA, open PRs, latest relevant CI and claims before changing anything. Reconcile completed work once, then select smallest unblocked cohesive batch. Do not scan unrelated repos or re-read the entire roadmap each iteration.
2. Use cheap targeted reads (git diff, rg, compact repo map, exact task IDs, current failing log excerpt); expand context only when needed. Cache tool/build outputs by SHA and dependencies; never include secrets in prompts/logs.
3. Use parallelism for independent work, not duplicate implementations. Reuse mature code and tests; fast unit checks first, then targeted smoke, then full integration/ISO build once per compatible batch. Do not skip required gates, rerun stale jobs or weaken tests.
4. Prefer durable patches over reports. Test, commit, merge when authorised and checks pass, verify final main/artifact; then claim next task. Follow branch protection, sandbox, permissions and physical safety constraints; no physical disk writes, firmware flashing or credential changes without explicit authorisation. Never bypass restrictions to increase speed.
5. Compact handoff per batch: runnable outcome | SHA/PR | result/evidence | next/blocker. Record stable task IDs once in the master evidence index; derive phase flags and counts with `python3 tools/plan_counts.py --write` and do not mirror checkbox state in other roadmaps. No repeated roadmap, prose or speculative status. Distinguish build/test/integration/physical verification. Report token usage and verified tasks/hour if actually observable, otherwise say unavailable; no fabricated efficiency.
6. If blocked on physical hardware, permissions, quota or CI, record precise blocker and continue independent tasks. Do not poll in a tight loop or restart finished work. Stop only when work is exhausted, genuine execution limit reached or user requests stop. No promises of background execution where runtime cannot do it.

## Acceptance
Native application-facing ABI growth requires validated copy-in/out, explicit handle rights/lifetime and error contract; cooperative scheduling and polling input do not constitute general scheduler/desktop acceptance. Prove bounded user preemption and blocking/wake before expanding drivers or desktop. Repeat named physical read-only boot checks at vertical milestones where the owner makes the target available; mark hardware acceptance blocked otherwise. Never promote QEMU to physical evidence. Keep experimental boot wire stable where possible; use internal discovery/adapter data rather than forcing coordinated firmware PRs for kernel-internal changes.

P0 hardware/recovery gates precede product release claims, not independent native work. T61 graphics root cause is unknown; direct USB success is not proof of hub software defect. Keep physical test evidence separate from VM results. Do not add product backlog items to the 465 native phase-subtask denominator or mark prototypes as shipped. The objective is maximum verified useful progress per token and wall-clock time, not maximum token output or checkbox count.

## Portfolio-first reuse gate (2026-12-20)
Read [PORTFOLIO_INTEGRATION.md](PORTFOLIO_INTEGRATION.md) once and consult its exact task mapping before implementing. Use canonical JoshHub Estate/JoshMemory register and existing TR/RT claims; do not create a second portfolio register. A 262-record census is not a completed source audit. Assign a bounded portfolio-review lane to PORT-01–07 alongside P0/native work; inspect only matching source files, licence/tests and exact SHA; record reuse/adapt/reference/defer. Cache per-repo evidence by SHA and reuse prior verified results. Never import private overlay data, work/client materials, credentials or unlicensed assets into public artefacts. Existing task priorities and native checklist remain unchanged. Prefer FedoraCrashDoctor diagnostics, ForgeGrid workers, AgentWitness evidence and the existing signed app-store contract over duplicate implementations, after verifying compatibility. The registry-linked llm repo is not an inference backend. Report source audit coverage separately from implementation progress.
