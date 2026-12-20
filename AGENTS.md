# JoshOS agent entry point

Read [the execution contract](docs/product/AGENT_EXECUTION_CONTRACT.md) before changing code. This is the short entry point for all external coding agents, including DeepSeek, Codex and Claude. The restricted in-OS developer agent retains its own stricter sandbox rules.

- Inspect current HEAD, open PRs and existing task claims; do not duplicate active work.
- Use exact native phase IDs and the [product HW/UX/SIG backlog](docs/product/DISTINCTIVE_OS_BACKLOG.md). Keep the metrics separate.
- Consult the [portfolio reuse map](docs/product/PORTFOLIO_INTEGRATION.md) before implementing a new capability. Existing systems own their respective functions; do not make new competing backends.
- Use `node tools/portfolio-audit.mjs PUBLIC_REGISTRY.json [PUBLIC_OBSERVATIONS.json]` for incremental public review. Refresh observed HEADs before reuse. The [initial observations](docs/product/portfolio-source-observations.json) identify exact reviewed files, not whole-repo audits. Reuse only within their stated task scope. Keep private overlay and observations outside this public repository.
- P0 physical graphics/input/recovery work, native full-stack work and portfolio review can proceed in parallel. Do not pause native work for the portfolio census.
- Build, test and verify exact commits; use existing ForgeGrid/AgentWitness when authorised and available. No physical writes/flashing, secret collection, or private data disclosure. Only claim completed tasks with required evidence.
- Keep handoffs to task IDs, commit/PR, evidence and genuine blockers. No repeated roadmap summaries.

The repository is the durable instruction source. Re-read relevant changed files when resuming; do not repeat the whole portfolio scan on every task.
