# Memory validation

17 November 2026. The common
[Engine validation record](../../gyldan-engine/dev-docs/VALIDATION.md) contains
the combined test matrix and GCI snapshot. The current
[testing checkpoint](../../gyldan-engine/dev-docs/TESTING_CHECKPOINT.md) requires
no power-off recovery rebuild. Its corrected local Release suite passes
52/52 tests and all four source/install consumers; final platform results
for the post-alpha transaction-policy correction are pending.

Memory-specific focused tests pass on MSVC and WSL GCC:

- All 16 current Core provider conformance cases, including the random oracle,
  reopen, independent writers, child refusal and bootstrap numbering.
- Public capture/replay across overlay/COW views, actual recorded bootstrap,
  preserved histories/query snapshots, explicit writable continuation and
  recapture. Historical reads do not consume the supplied UUID source.
- Session destruction, retained result guards, writer release, ordinary journal
  refusal and retry without a skipped change number.
- Default/custom UUID services, segment validation and independent heap units.
- Actual POSIX child and grandchild use/destruction of inherited sessions,
  handles, fixed/query/history views and an active transaction. Journal/source
  counters remain unchanged in the child, and the parent keeps its writer and
  commits normally. Windows also tests a substituted process-token change.

The target links no Files, Catalog, native Journal or Mapped library. It uses
small platform-selected entropy/process adapters and the unchanged Engine.
These checks establish no native persistence or power-loss guarantee, and no
GitHub Actions were run or checked.
