# Historical documentation and evidence

The active README, roadmap and progress are maintained as current references.
All previous full text, dated decisions, commands, measurements and exact
checklists before the documentation refresh are preserved in Git commit
`9280afa2a7e7dd1c2314f2e05b3f4983c329ca15` (local repository, not a claim that the commit is already pushed).

Retrieve the original text from the repository root:

```sh
git show 9280afa2a7e7dd1c2314f2e05b3f4983c329ca15:PROGRESS.md
git show 9280afa2a7e7dd1c2314f2e05b3f4983c329ca15:ROADMAP.md
git show 9280afa2a7e7dd1c2314f2e05b3f4983c329ca15:examples/veinbash/PROGRESS.md
git show 9280afa2a7e7dd1c2314f2e05b3f4983c329ca15:examples/veinbash/ROADMAP.md
git show 9280afa2a7e7dd1c2314f2e05b3f4983c329ca15:docs/validation.md
```

The older module guides and READMEs are likewise available via
`git show 9280afa2a7e7dd1c2314f2e05b3f4983c329ca15:<path>`. This avoids keeping multiple copies of the
same technical data. Current measurements belong to [PROGRESS.md](../PROGRESS.md)
and [validation](validation.md); historical results must retain their dates,
conditions and limitations.

## Audit reports (historical, unchanged)

- [22 December review](code-review-2026-12-22.md), [round 2](code-review-2026-12-22-round2.md), [round 3](code-review-2026-12-22-round3.md), [round 4](code-review-2026-12-22-round4.md)
- [23 December review](code-review-2026-12-23.md) and [architecture audit](architecture-audit-2026-12-23.md)
- [24 December portability audit](portability-audit-2026-12-24.md)

The independent local Astra review `docs/codex-code-review-2026-12-23.md`
is user-owned, intentionally not rewritten or added by this documentation change.
Open findings must be revalidated against current code; a historical audit is
neither current exploitability proof nor a blanket sign-off.
