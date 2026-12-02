# Decompiler Tail Batch 4 — 100.00% U44 Corpus Certification (`5,481 / 5,481`)

Date: 2026-12-02  
Branch: `fix/final-10-2026-12-02` (fast-forwarded to `main` from `27161df`; not pushed)  
Stock corpus: `work/temp/update-check/stock-14f3d67d0e73d7ea` (5,481 modules; 13 stale U43 routed; 83,666 prototypes)  
Certified binary: `bin/derecomp.exe` SHA-256 `a976a79db835dac1cb73cee73ffede083994cb47a03eda2ec2760dbee266add3`  
Pinned gate verifier: `de-luau-toolchain-multiexit/bin/derecomp.exe` SHA-256 `494781ef9b6a94cc3245b28fc306849beba763a40494972cbfe7bc64c4c6015c`

## Summary

Batch 4 closed all **10 remaining failing modules** from Batch 3 (`27161df`, 5,471 / 5,481), reaching **5,481 / 5,481 (100.00%)** across all three first-pass original-stock identity gates (`CONST-ID`, `CFG-ID`, and `Dataflow-ID`) and **83,666 / 83,666 (100.00%)** prototypes equal with **0 regressions** and **478 / 478** deterministic fixtures passing.

## General Fixes Implemented

1. **Proper break-arm any-join inlining** (`fd1468b`, `src/emit.h`): widened `RENOVICE_INLINE_PROPER_BREAK_ARM` to inline private break arms jumping to any join inside `Proper` `for`-loops (recording their join target in `dispatch_exits`; opt-out `RENOVICE_NO_PROPER_BREAK_ARM_ANY_JOIN`, wired into the two-exit legacy controls in `cert/dataflow_identity_fixtures.py`). Cleared `Lotus_Scripts_KuvaPath_KuvaPath.lua_B` (79/79).
2. **Indentation-dominance `loop_carried_read` in `dead_boolean_lifetime`** (`5ee9593`, `src/emit.h`): tracked dominated overwrites inside loop bodies so genuinely dead boolean lifetimes are dropped without breaking loop-carried reads (`BasicRailJackPatrol`, `LotusUtilities` preserved). Cleared `EidolonMP` p103.
3. **Merged-node leading setup attachment in `cond_value_stmt`** (`c07cff4`, `inverse/inverse_emit.h`): attached `[f0, first_test - 1]` to `first_test` (minimum `test_insn` in `c.chain`/`c.branch_predicate`) instead of `c.last`, preventing dropped setup loads when `cond_value_stmt` folds a merged condition node. Cleared `Lotus_Scripts_Events_EventVendor.lua_B` (42/42).
4. **Short-circuit outer-skip guard and `ELSE_ENTRY` dispatch** (`49d0821`, `1946e5d`, `inverse/inverse_emit.h`):
   - Lowered multi-statement / materialized-boolean `or`-RHS preludes `[S, T)` whose failure exits jump past `T` to `skip` (`T < skip <= end`) via a dispatch-only `__renovice_state_*` local inside `repeat ... until true`, preserving single evaluation of calls.
   - Added a post-`chain_if` `ELSE_ENTRY` dispatch fallback (`allow_else_dispatch`) with `sub.exit = Ee` so failed guards inside `[S, T)` jump to the `else` block at `T` while direct exits to `Ee` skip `else`.
   - Cleared `SlashDashNew`, `SearchTheDead`, `ProceduralLevel`, `EidolonMP` p129, and `PostCameraUpdateHud` p45/p68.
5. **Safe 1-instruction constant exhaustion hoist for `JUMPXEQKB` dead flags** (`57729df`, `1946e5d`, `810e276`, `inverse/inverse_emit.h`): hoisted a single pure constant load into a register `R` before the `for`-loop (emitting plain `break` with no selector local) only when `cand_esc` is a `JUMPXEQKB` on `R` with `R` dead on both successors, dead at loop entry, never read in the loop, and only written immediately before an escape `JUMP`. Cleared `LibraryScanner` p13 while preserving `PostCameraUpdateHud` p50, `SlashDashNew`, `SearchTheDead`, and `SlashDashNewReplicantAbility`.
6. **Large-module targeted plain-inverse candidate and 4 MB cap** (`afcb652`, `src/u44_raw_cmd.h`): retained `{chosen_env, true}` alongside `RENOVICE_INLINE_LOCAL_DECL` for large failing modules (`>= 400 KB`) and raised `big_reinline` cap from `1.5 MB` to `4 MB`. Cleared `LoadOutRedux` (587/587) and `ChatRedux` p536.
7. **Loop/block-scoped capture declarations, split-`CLOSEUPVALS` wrapper, and threaded-relay loop exits** (`725ef0d`, `inverse/inverse_emit.h`):
   - Deferred loop-scoped ref-captured `local` declarations inside `while true do` past leading loop-exit guards to their first definition.
   - Added `emit_block_scoped_captures(S, T, depth)` for `if`/`else` blocks ending in non-return `CLOSEUPVALS`, and wrapped `IF_ELSE_THEN` blocks whose trailing `JUMP` reaches `ctx.latch`/`ctx.cont` in `repeat ... until true; continue` so inner and outer `CLOSEUPVALS` stay distinct.
   - Added private threaded-relay loop-exit handling (`I(S).name == "JUMP"` to a `leaves_loop` target) before `NO_FALLTHROUGH`.
   - Cleared `ChatRedux` p182 and p194 (594/594).

## Verification & Evidence

- **Build (`cmd /c build.bat`, clean env):** 0 warnings, 0 errors; all 8 built-in selftests PASS.
- **Deterministic fixture suites (clean env):**
  - `cert/cfg_class_fixtures.py`: **211 / 211 PASS**
  - `cert/dataflow_identity_fixtures.py`: **181 / 181 PASS**
  - `cert/input_profile_fixtures.py`: **16 / 16 PASS**
  - `cert/proto_shape_fixtures.py`: **70 / 70 PASS**
  - Total: **478 / 478 PASS**
- **Full U44 corpus (`work/diagnostics/decompiler-integrate-2026-12-02/run-batch4-final-100pct`, `--jobs 12 --first-pass-only --dataflow --keep`, clean env, zero `--reuse`, 866.4 s):**
  - `modules`: **5,481** (`reused: 0`, `inputProfileRouted: 13`)
  - `decompile`: **5,481 / 5,481 (100.00%)**
  - `recompile`: **5,481 / 5,481 (100.00%)**
  - `deterministic`: **5,481 / 5,481 (100.00%)**
  - `constIdentityFirstPass`: **5,481 / 5,481 (100.00%)** (`modulesWithClassSwapsFirstPass: 0`, `hashClassOk: 5,481`)
  - `cfgIdentityFirstPass`: **5,481 / 5,481 (100.00%)** (`cfgProtosCompared: 83,666`, `cfgProtosEqual: 83,666`, `cfgFailureClassesByProto: {}`)
  - `dataflowIdentityFirstPass`: **5,481 / 5,481 (100.00%)** (`dataflowFailAmongCfgPass: 0`, `dataflowClassesByModule: {}`)
  - **+10 modules fixed vs Batch 3 (`27161df`), 0 regressions.**

## Claim Boundaries

This run proves first-pass decompile, recompile, determinism, `CONST-ID`, `CFG-ID`, and `Dataflow-ID` against original U44 stock bytecode across all 5,481 modules (83,666 prototypes) under the default profile (clean environment). It does **not** claim original-container byte identity (`byteIdenticalFirstPass: 0`), compiler-closed multi-cycle fixed point (`--first-pass-only`), semantic readability acceptance, or live in-game runtime execution.

## Rejected / Superseded Intermediate Attempts

- Unconditional exhaustion-const hoisting (`57729df`) regressed `PostCameraUpdateHud` p50 (hoisting a live result register `R7` ahead of `FORGPREP_INEXT`).
- Hoisting on `JUMPIF`/`JUMPIFNOT` dead flags (`1946e5d`) achieved 5,478 / 5,481 on the full corpus (`run-batch4-100pct-full`) with 3 failures (`SlashDashNew`, `SearchTheDead`, `SlashDashNewReplicantAbility`) due to hoisting `LOADB` ahead of `FORGPREP_INEXT`; superseded by restricting `dead_flag_test` to `JUMPXEQKB` (`810e276`), which cleared all 3 and achieved 5,481 / 5,481.
