# U45.0.1 Decompiler Stock-Gate Parity Certification (2026-12-11)

- **Date:** 2026-12-11
- **Client Build:** Update 45.0.1: Tau (`2026.12.09.13.55`)
- **Executable SHA-256:** `8a0623402d2d4c2c6d363510ec295c80558cdb2b32e963f239c1af256f8fadcd`
- **Stock Corpus:** `shared/corpus/de-luau-stock` (`5,752` `.lua_B` modules, container `0e 03`, FNV seed `0xAED008B8`)
- **Toolchain Repo:** `repos/toolchains/de-luau-toolchain` (`main`, parent `19b8821`)
- **Certified Binary:** `bin/derecomp.exe` (SHA-256 `09B4AAA0C763571B58448424DF3A6AA7E35E3BA4A9AC0CF2610EA47C148FF4C1`, `0` warnings / `0` errors, `8/8` built-in selftests PASS)
- **Evidence Artifact:** `work/diagnostics/u45-01-gate-final.tsv` (`u44-gate-rs --u45 --dataflow --jobs 12`, `694.0 s`)

## 1. Hypotheses, Root Causes, and Results

1. **Hypothesis A (`u44_raw_cmd.h` selector bypass on U45):**
   - *Claim:* ~420+ U45 modules failed `identity-all --u45` because `sc_fold_score` and candidate child spawns in `src/u44_raw_cmd.h` hardcoded `recompile-u44`, `decompile-mod-u44`, and `--u44`, silently disabling `fold`/`narrow`/`mix`/`inverse` candidate selection whenever the input container was U45 (`0e 03`), and `CODE_DIFF` decoded raw U45 opcodes with the U44 decoder instead of `canonical_opcode_for_profile`.
   - *Result:* **TRUE.** Routing `sc_fold_score` and child renders through `g_input_profile_u45 ? "recompile-u45 " : "recompile-u44 "` (and `--u45` / `decompile-mod-u45`) plus profile-aware `CODE_DIFF` decoding closed **`+422` modules** (`~5,306 -> 5,728 / 5,752` CFG-ID).
2. **Hypothesis B (missing canonical `0x52` NOP):**
   - *Claim:* All 8 `MODEL_ERROR register effects unknown` / `LABEL OP_52` U45 failures came from U45 opcode `0x1c` lowering to canonical `0x52` (`NOP`), which was unhandled in `cfg_identity_cmd.h`, `liveness.h`, `expr.h`, and `main.cpp` `opinfo`.
   - *Result:* **TRUE.** Marking canonical `0x52` as `node.epsilon = true`, no-effect in `lv::register_effects`, `Disp::Skip` in `expr.h`, and `NOP` in `opinfo` closed **`8 / 8` modules** (`5,728 -> 5,736 / 5,752` CFG-ID).
3. **Hypothesis C (compound `and`/`or`/DNF `if`-expressions inside table constructors):**
   - *Claim:* All 10 `LABEL SETLIST -> NEWTABLE` failures (plus `ContextAction`) were caused by Luau's `compileExprIfElse` emitting compound `and`/`or`/DNF conditions inside table-constructor expressions (`if <cond> then <x> else <y>`), where `CtorExpr::branch` let `split_left` consume `JUMPIF`/`JUMPIFNOT` `or`-chains before `try_compound_ifelse`, and DNF Case 2 required `then_pc - 1 >= L` for single-instruction final `or`-clauses (`ThemedSquadPanel`).
   - *Result:* **TRUE.** Adding general compound `and`/`or`/DNF support in `CtorExpr::branch` (`try_compound_ifelse` placed ahead of `split_left`, with `then_pc - 1 >= L`) closed **`11 / 11` modules** (`5,736 -> 5,747 / 5,752` CFG-ID).

## 2. Implementation Summary

- `src/u44_raw_cmd.h`: Profile-aware `recompile-u45`/`decompile-mod-u45`/`--u45` routing in `sc_fold_score` and child spawns; `canonical_opcode_for_profile` decoding in `CODE_DIFF`.
- `src/cfg_identity_cmd.h`, `src/liveness.h`, `src/expr.h`, `src/main.cpp`: Added canonical `0x52` (`NOP`) support across CFG normalization, liveness register effects, expression lowering, and `opinfo`.
- `src/expr.h`: Added general compound `and` / `or` / DNF `try_compound_ifelse` handling inside `CtorExpr::branch`.
- `tools/u44-gate-rs/src/main.rs`: Added `--u45`, `--out-tsv`, and single-process `identity-all` parsing (`cargo build --release`, `0` warnings).

## 3. Measured Full-Corpus Gate Results (`5,752` U45.0.1 Stock Modules)

Command:
```powershell
tools\u44-gate-rs\target\release\u44-gate-rs.exe --u45 --dataflow --jobs 12 --out-tsv work\diagnostics\u45-01-gate-final.tsv
```

| Gate | Pass / Total | Rate | Delta vs pre-fix U45 | Regressions |
| --- | --- | --- | --- | --- |
| Decompile | `5,752 / 5,752` | `100.00%` | `0` | `0` |
| Recompile (`recompile-u45`) | `5,752 / 5,752` | `100.00%` | `0` | `0` |
| `CONST-ID` (against stock) | `5,752 / 5,752` | `100.00%` | `0` | `0` |
| `CFG-ID` (against stock) | `5,747 / 5,752` | `99.91%` | `+441` | `0` |
| `DATAFLOW-ID` (against stock) | `5,748 / 5,752` | `99.93%` | — | `0` |

## 4. Exact Remaining Failing Modules (`5 / 5,752`)

1. `Lotus_Interface_Credits.lua_B` — `CFG: {LABEL LOAD -> LOAD:1}`, `DF: {UNPAIRED table origin:1}`
2. `Lotus_Interface_LotusUtilities.lua_B` — `CFG: {LABEL RETURN -> IF TRUTHY:1}`, `DF: {LIVE CLOSURE +PARAM:1}`
3. `Lotus_Interface_ProfileRedux.lua_B` — `CFG: 171 GETTABLEN/GETUPVAL diffs`, `DF: {UNPAIRED lockstep:171}`
4. `Lotus_Interface_Test_ShawzinTest.lua_B` — `CFG: {LABEL LOAD -> LOAD:1}`, `DF: {UNPAIRED table origin:1}`
5. `Lotus_Scripts_1999_Arcade_CaliberChicks_CaliberChicksGlitch.lua_B` — `CFG: {LABEL LOAD -> LOAD:1}`, `DF: PASS`

## 5. Proof Boundaries & Limitations

- Results measure first-pass stock-bytecode identity (`CONST-ID`, `CFG-ID`, `DATAFLOW-ID`) on U45.0.1 (`2026.12.09.13.55`) stock `.lua_B` modules only.
- They do not claim original-container byte identity, multi-cycle fixed-point closure beyond first-pass, or live in-game gameplay proof for unmodified stock scripts.
- All 5 remaining modules compile cleanly and pass `CONST-ID`, leaving `0.09%` (`5 / 5,752`) for a follow-up tail pass (`LOAD -> LOAD` table-origin pairing, `LotusUtilities` closure-param return guard, and `ProfileRedux` upvalue/table-index lockstep).

---

## 6. Final-5 Closure Addendum — Certified `5,752 / 5,752` (`100.00%`) Parity (2026-12-11)

- **Certified Binary:** `bin/derecomp.exe` (SHA-256 `8CDC039D42B8E5A0B80930AD4D5958EAE3FB5E3ACC3BE0A1E9B7A35B6DBBD774`, `0` warnings / `0` errors, `8/8` built-in selftests PASS)
- **Evidence Artifact:** `work/diagnostics/u45-01-gate-100pct.tsv` (`u44-gate-rs --u45 --dataflow --no-cache --jobs 12`, cold wall-clock `364.12 s`)

### Hypotheses & General Fixes (`src/emit.h`)

1. **Multi-result `CALL` -> `SETUPVAL` upvalue-order fold (`emit_block`):**
   - *Root Cause:* `CaliberChicksGlitch` p8 (`v3, v2 = ImGuiBegin("Glitch Effects", v2)`) had `nres = 2` (`EK::Const` LHS), bypassing single-result `UPVALUE ORDER FOLD`, permuting `NEWCLOSURE` `CAPTURE` order in p15 (`LABEL LOAD -> LOAD`).
   - *Fix:* Extended `UPVALUE ORDER FOLD` to handle multi-result `CALL`/`Method` followed by `SETUPVAL`s, strictly gated on exact upvalue-order inversion, single-use exactness, deadness after `last_insn`, and evaluation-order preservation.
2. **`IfThenElse` expression diamond -> `SETUPVAL` upvalue-order fold (`try_prepare_setupval_if_expr`):**
   - *Root Cause:* `Credits` p1 (`v6 = if v8 then 0 else v0[v5]`) and `ShawzinTest` p71 (`v56 = if v47 then 0.5 else 1`) emitted statement-form `if/else` before `SETUPVAL`, mentioning the higher-numbered condition/arm upvalues before the target upvalue and permuting `NEWCLOSURE` `CAPTURE` order in p14 / p205.
   - *Fix:* Added `try_prepare_setupval_if_expr` on `Emitter` (hooked in both `emit_cfg` and `emit_region`), strictly gated on two-arm single-register diamond topology, dead destination register, upvalue-order inversion, single-use exactness, and evaluation order.
3. **Epsilon-only shared-return arm preservation (`canonicalize_shared_return_branches`):**
   - *Root Cause:* `LotusUtilities` p213 emitted `if v2 then v12 = v6 else v12 = v5 end; do return v12 end` (stock-faithful single shared `RETURN`), which `canonicalize_shared_return_branches` split into two `RETURN`s, breaking CFG-ID S3 folding and Dataflow-ID liveness (`LIVE CLOSURE +PARAM {P2}`).
   - *Fix:* Skip splitting a shared return when both arms consist exclusively of pure local-slot epsilon assignments (`vA = vB` / `vA = nil`).
4. **Luau `if`-expression awareness in `root_scope_extra_locals`:**
   - *Root Cause:* `ProfileRedux` p229 (`198` locals) contained 7 Luau `if`-expressions inside a table constructor (no `end`), causing `root_scope_extra_locals` to push `BLOCK` and return `-1`, needlessly spilling all 198 locals into a table (`171` CFG/DF diffs).
   - *Fix:* Track per-function `delim_stack` + `expr_prefix` and skip `function<...>` placeholders through `>` so `if`-expressions do not push `BLOCK`.

### Final Certified Gate Results (`5,752 / 5,752` = `100.00%`, Cold `--no-cache`)

| Gate | Pass / Total | Rate | Delta vs 99.91% | Regressions |
| --- | --- | --- | --- | --- |
| Decompile | `5,752 / 5,752` | `100.00%` | `0` | `0` |
| Recompile (`recompile-u45`) | `5,752 / 5,752` | `100.00%` | `0` | `0` |
| `CONST-ID` (against stock) | `5,752 / 5,752` | `100.00%` | `0` | `0` |
| `CFG-ID` (against stock) | `5,752 / 5,752` | `100.00%` | `+5` | `0` |
| `DATAFLOW-ID` (against stock) | `5,752 / 5,752` | `100.00%` | `+4` | `0` |
| Failing any gate | `0 / 5,752` | `0.00%` | `-5` | `0` |
