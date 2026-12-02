# Decompiler Tail Batch 1 (`5,455 -> 5,463 / 5,481`) — 2026-12-02

Date: 2026-12-02
Repository: `repos/toolchains/de-luau-toolchain`
Branch / worktree: `fix/remaining-26-2026-12-02` (`repos/toolchains/de-luau-toolchain-integrate`)
Base commit: `6a89a3d` (`5,455 / 5,481`, 26 remaining)

## Hypotheses and results

1. **H1 (`dead_not_before_branch` in `src/emit.h`):** All three `LABEL IF TRUTHY -> NOT` failures (`ThemedSquadOverlay` p167/p243, `EidolonMP` p45) arise from DE-inlined `return not expr` helpers leaving `NOT r_dst, r_src; JUMPIF r_dst` where `r_dst` is dead at block exit in stock liveness, but kept live by conservative `__renovice_state` dispatcher liveness so `cfg-identity` N5 cannot fold `NOT`. Folding a liveness-proven dead `NOT` directly into the immediately following single-test `JUMPIF`/`JUMPIFNOT` condition eliminates the spurious `NOT`.
   - Result: **TRUE.** Cleared `ThemedSquadOverlay` (p167 + p243) and `EidolonMP` p45 (all 3 `IF TRUTHY -> NOT` prototypes corpus-wide). Opt-out: `RENOVICE_NO_DEAD_NOT_BRANCH_FOLD=1`.

2. **H2 (`cmp_eval_rhs_first` in `src/emit.h` + minimal-mix tie-break in `src/u44_raw_cmd.h`):** In `chain_expr_setup`-folded two-register comparisons (`NinjaStormNew` p24, `DiegeticFoundry` p29, and related prototypes), always rendering `A < B` evaluates `A` before `B` even when stock evaluated `B` before `A` (`B > A` has identical VM comparison and NaN/metamethod semantics, differing only in operand evaluation order). Swapping to `B > A` / `B >= A` / `B == A` when `rhs` is defined strictly before `lhs` and `lhs` is non-constant preserves stock evaluation order.
   - Result: **TRUE** after resolving one intermediate regression (`ThemedDetailedPurchaseDialog` p187, `4c34704e...`, **REJECTED** at `5,462/5,481`): fixing a prototype in `wide` caused `wide` (258) to tie `mix` (258), and `m.cfg > best_cfg` dropped `mix` in favor of `wide`, disturbing `p187`. Preferring minimal per-prototype `mix` over `fold` on a CFG tie (`m.df >= f.df`) restored `ThemedDetailedPurchaseDialog` (259/259) while keeping all 8 fixes. Opt-out: `RENOVICE_NO_CMP_EVAL_ORDER=1`.

## Binary and verification fingerprints

- Final `bin/derecomp.exe` SHA-256: `a087c205176b2259cfc30b86d052c21c76ae98de81dddaaaf4910d9b20429a62` (0 warnings, all built-in selftests PASS).
- Gate exe (`--gate-exe`): `494781ef9b6a94cc3245b28fc306849beba763a40494972cbfe7bc64c4c6015c`.
- Stock corpus: `work/temp/update-check/stock-14f3d67d0e73d7ea` (5,481 modules).
- Deterministic fixtures (clean env):
  - `cert/cfg_class_fixtures.py`: **211 / 211 PASS** (added `cmp_eval_order.luau` with positive + `RENOVICE_NO_CMP_EVAL_ORDER=1` negative control, and `dead_not_branch.luau`).
  - `cert/dataflow_identity_fixtures.py`: **181 / 181 PASS**.
  - `cert/input_profile_fixtures.py`: **16 / 16 PASS**.
  - `cert/proto_shape_fixtures.py`: **70 / 70 PASS**.

## Full-corpus verification (`run-batch1-v2-full`, clean env, 829.1 s)

Artifacts:
- `work/diagnostics/decompiler-integrate-2026-12-02/run-batch1-v2-full/results-u44.json`
- `work/diagnostics/decompiler-integrate-2026-12-02/stock-comparison-batch1-v2.json`

| Metric | PASS | FAIL | Denominator |
|---|---:|---:|---:|
| Decompile / Recompile / Deterministic / CONST-ID | 5,481 | 0 | 5,481 |
| CFG-ID (first pass) | **5,463** (99.67%) | 18 | 5,481 |
| Dataflow-ID (first pass) | **5,463** (99.67%) | 18 | 5,481 |
| Prototypes CFG-equal | **83,642** (99.97%) | 24 | 83,666 |
| Fixed vs `run27` (`6a89a3d`) | **8** | — | 5,481 |
| Regressed vs `run27` (`6a89a3d`) | **0** | — | 5,481 |

**8 newly-passing modules:**
`Lotus_Interface_DiegeticFoundry.lua_B`, `Lotus_Interface_ThemedSquadOverlay.lua_B`, `Lotus_Powersuits_IronFrame_Abilities_IronFrameEruption.lua_B`, `Lotus_Powersuits_Ninja_Abilities_NinjaStormNew.lua_B`, `Lotus_Powersuits_Runner_Abilities_RunnerRush.lua_B`, `Lotus_Scripts_ChallengeRooms_WaveChallenge.lua_B`, `Lotus_Scripts_Gameplay_VoidTear.lua_B`, `Lotus_Scripts_Modes_PveDeathMatch.lua_B`.

**18 remaining failing modules (24 prototypes):**
`Lotus_Interface_ChatRedux.lua_B` (3p), `Lotus_Interface_LoadOutRedux.lua_B` (2p), `Lotus_Interface_PostCameraUpdateHud.lua_B` (3p), `Lotus_Interface_StoreItemUtilities.lua_B` (1p), `Lotus_Interface_TouchControlsInterface.lua_B` (1p), `Lotus_Powersuits_Excalibur_Abilities_SlashDashNew.lua_B` (1p), `Lotus_Powersuits_Necro_Abilities_SearchTheDead.lua_B` (1p), `Lotus_Scripts_Eidolon_EidolonMP.lua_B` (2p), `Lotus_Scripts_Events_EventVendor.lua_B` (1p), `Lotus_Scripts_ExtractionTimer.lua_B` (1p), `Lotus_Scripts_Gameplay_Complications_VolatileAtmosphere.lua_B` (1p), `Lotus_Scripts_KuvaPath_KuvaPath.lua_B` (1p), `Lotus_Scripts_Modes_TerritoryMission.lua_B` (1p), `Lotus_Scripts_Nemesis_NemesisMission.lua_B` (1p), `Lotus_Scripts_ProceduralLevel.lua_B` (1p), `Lotus_Scripts_Quests_SacrificeQuestChaseUmbra.lua_B` (1p), `Lotus_Scripts_Restoratives_LibraryScanner.lua_B` (1p), `Lotus_Types_Scripts_Tau_CoH_CoHMission.lua_B` (1p).

## Limitations

First-pass stock-identity only (`--first-pass-only --dataflow`); does not establish original-container byte identity, compiler-closed multi-cycle fixed point, or live in-game behavior.
