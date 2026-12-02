# Decompiler 99.5% Integration onto `main` — 2026-12-02

Date: 2026-12-02
Repository: `repos/toolchains/de-luau-toolchain`
Integration branch / worktree: `integrate/decompiler-994-2026-12-02` (`repos/toolchains/de-luau-toolchain-integrate`)
Base commit: `4f5a319` (`fix/multi-exit-loops-2026-11-02`, fast-forward descendant of `main` `087d250` and `campaign/cfg-u441-2026-10-09` `591e4e7`)
Import commit: `272af36`

## Hypothesis

H: Importing the `decompiler-86-v1` source tree from `repos/toolchains/human-readable-lua/RESEARCH/tools/decompiler-86-v1` onto `4f5a319` and promoting its measured opt-in `RENOVICE_*` flags to process-entry defaults reproduces the full-corpus first-pass stock-identity results with zero external environment variables and zero regressions against the reference run.

Result: **TRUE** for the 27-flag profile (`5,455 / 5,481`, 99.53%, zero regressions). **FALSE (REJECTED)** for the intermediate 21-flag profile (`5,447 / 5,481`, 1 regression on `Lotus_Scripts_Stalker.lua_B`).

## Source of import and binary provenance

- Imported from untracked research copy `repos/toolchains/human-readable-lua/RESEARCH/tools/decompiler-86-v1/` (`src/`, `inverse/`, `compiler/`, `cert/`, existing files in `data/`, `build.bat`) into commit `272af36`.
- Normalized diff vs `4f5a319`: 10 files changed (`data/namebase.tsv`, `inverse/inline_match.h`, `inverse/inverse_emit.h`, `src/emit.h`, `src/expr.h`, `src/m6e_cmd.h`, `src/main.cpp`, `src/scoped_captures.h`, `src/transcode.h`, `src/u44_raw_cmd.h`), +982 / -133 lines. `compiler/` had 0 diff after `.gitattributes` LF normalization.
- **Exact source identity proof:** Building commit `272af36` as-is with `build.bat` (0 warnings, all selftests PASS) produced `bin/derecomp.exe` with SHA-256 `e9110aec21e89ee0acf4f9967df6f5872beebc99724ee36c86b724cee461c858` (8,329,111 B), which is byte-identical to `bin/derecomp.tail-value-ownership.exe` recorded in `repos/toolchains/human-readable-lua/RESEARCH/artifacts/decompiler-1028-baseline-v1/tail-value-ownership-full/run-inputs.json` (`5,455 / 5,481`).
- `data/namebase.tsv` SHA-256: `07afcfbd2748b60ad365ff3cf74761cc9632e017415186ce4dabd62d96126865` (matches `decompiler-1028-baseline-v1/inputs.json`).

## Promoted 27-flag default table and marker design

At the top of `main()` in `src/main.cpp` (before `install_certified_decompiler_defaults()`), `kPromotedDefaultFlags[]` enables the exact 27 flags from `tail-value-ownership-full/run-inputs.json`:

1. `RENOVICE_INLINE_CTOR`
2. `RENOVICE_INLINE_CTOR_COMPACT`
3. `RENOVICE_CTOR_COMPILER_RULES`
4. `RENOVICE_INVERSE_GUARD_PRELUDE`
5. `RENOVICE_INVERSE_LOOP_EXIT_RELAY`
6. `RENOVICE_TRY_RELAY_IF`
7. `RENOVICE_INVERSE_EXHAUSTION_BOOL`
8. `RENOVICE_INVERSE_COMPARE_TAIL`
9. `RENOVICE_INVERSE_RESPECT_ELSE_ENTRY`
10. `RENOVICE_INLINE_PROPER_BREAK_ARM`
11. `RENOVICE_CALL_FALSE_TAIL_LOCAL`
12. `RENOVICE_CALL_REGISTER_TAIL_LOCAL`
13. `RENOVICE_CTOR_WIDE_RHS`
14. `RENOVICE_CTOR_NESTED_JOIN`
15. `RENOVICE_INLINE_RENDERED_BINDING`
16. `RENOVICE_DIRECT_FASTCALL2K`
17. `RENOVICE_DYNAMIC_GLOBAL_ALIAS`
18. `RENOVICE_DYNAMIC_GLOBAL_UNWRITTEN`
19. `RENOVICE_KEEP_EMPTY_COMPARE_BRANCH`
20. `RENOVICE_TRY_INLINE_RETURN_GUARD`
21. `RENOVICE_CAPTURE_DIAMOND`
22. `RENOVICE_CFG_VALUE_CHAIN`
23. `RENOVICE_INVERSE_DEAD_TAIL_FALLTHROUGH`
24. `RENOVICE_INVERSE_KEEP_COMPARISON_VALUES`
25. `RENOVICE_INVERSE_SHARED_RETURN_GUARD`
26. `RENOVICE_SPLIT_REF_CAPTURE_DECL`
27. `RENOVICE_TRY_INVERSE_UNFOLD_BAD`

**Marker design (`RENOVICE_PROMOTED_DEFAULTS`):**

- If `std::getenv("RENOVICE_PROMOTED_DEFAULTS")` is null, each flag in `kPromotedDefaultFlags[]` is set to `"1"` via `_putenv_s` only if currently unset, and then `RENOVICE_PROMOTED_DEFAULTS=1` is set.
- Child processes spawned by the candidate selector in `src/u44_raw_cmd.h` inherit `RENOVICE_PROMOTED_DEFAULTS=1` and skip the promotion block, preserving any flags the selector intentionally cleared via `_putenv("X=")`.
- **Measurement-only legacy switch:** Setting `RENOVICE_PROMOTED_DEFAULTS=0` before invoking `derecomp.exe` skips the promotion block and leaves all 27 flags off by default for A/B comparison measurements.

## Binary and input fingerprints

| Artifact | Size (bytes) | SHA-256 | Notes |
|---|---:|---|---|
| Imported as-is `bin/derecomp.exe` (`272af36`) | 8,329,111 | `e9110aec21e89ee0acf4f9967df6f5872beebc99724ee36c86b724cee461c858` | Byte-identical to `derecomp.tail-value-ownership.exe` |
| Rejected 21-flag intermediate `bin/derecomp.exe` | 8,329,674 | `9619d604ea75fff7f8da6aef77c44269fc809f2f32341ec1b383cb96c5573f1b` | REJECTED: `5,447/5,481` (`Lotus_Scripts_Stalker.lua_B` regressed) |
| **Promoted 27-flag `bin/derecomp.exe`** | 8,329,674 | `5973286280efc5a0ed9d19db07b7c9bf0fe4cb31616c713e3ca8a40446f38f5c` | Final promoted default build; 0 warnings |
| Gate verifier (`--gate-exe`) | 8,258,092 | `494781ef9b6a94cc3245b28fc306849beba763a40494972cbfe7bc64c4c6015c` | Pinned `de-luau-toolchain-multiexit/bin/derecomp.exe` |
| Stock corpus | 5,481 modules | `work/temp/update-check/stock-14f3d67d0e73d7ea` | Current U44 client corpus (13 stale U43 modules routed) |

## Rejected intermediate (21-flag profile)

- Binary: `9619d604ea75fff7f8da6aef77c44269fc809f2f32341ec1b383cb96c5573f1b`.
- Full run: `work/diagnostics/decompiler-integrate-2026-12-02/run/results-u44.json` (811.4 s, clean env).
- Partition: decompile/recompile/deterministic/CONST-ID 5,481/5,481; CFG-ID 5,447/5,481; dataflow 5,447/5,481.
- Comparison (`work/diagnostics/decompiler-integrate-2026-12-02/stock-comparison.json`) vs `capture-and-return-guard-full`: 1 regression (`Lotus_Scripts_Stalker.lua_B`), because the imported `e9110aec...` source already superseded `capture-diamond.exe` (`dbe5cdad...`) and Stalker passed under the full 27-flag `tail-value-ownership-full` configuration.

## Deterministic build selftests and fixture gates (27-flag build, clean env)

- `build.bat` (g++ `-O2 -std=c++17 -Wall -Werror -static`): 0 warnings, 0 errors; all 8 built-in selftests PASS (`TRANSCODE_GLOBAL`, `SHARED_CONSTANT_TEST` 0 failures, `U44_RAWHASH_SELFTEST` 15/15, `CLOSURE_INDEX` 7/7, `SEMANTIC_IR` 140/140, `SEMANTIC_IR_LOWERING` 22/22, `SEMANTIC_IR_READABLE` 13/13, `CLOSURE_MAP` 0 failures).
- `python cert/cfg_class_fixtures.py`: **206 / 206 PASS**
- `python cert/dataflow_identity_fixtures.py`: **177 / 177 PASS**
- `python cert/input_profile_fixtures.py`: **16 / 16 PASS**
- `python cert/proto_shape_fixtures.py`: **70 / 70 PASS**

## Full-corpus verification (`run27`, 27-flag default build, clean env)

Command:
```powershell
Get-ChildItem Env:RENOVICE_* | Remove-Item
python cert/u44_rawhash_roundtrip.py "C:\Users\Bartek\OneDrive\Dokumenter\Warframe RE PROJECT RENOVICE\work\temp\update-check\stock-14f3d67d0e73d7ea" "C:\Users\Bartek\OneDrive\Dokumenter\Warframe RE PROJECT RENOVICE\work\diagnostics\decompiler-integrate-2026-12-02\run27" --jobs 12 --first-pass-only --dataflow --keep --exe bin\derecomp.exe --gate-exe "C:\Users\Bartek\OneDrive\Dokumenter\Warframe RE PROJECT RENOVICE\repos\toolchains\de-luau-toolchain-multiexit\bin\derecomp.exe"
```

Artifacts:
- `work/diagnostics/decompiler-integrate-2026-12-02/run27/results-u44.json`
- `work/diagnostics/decompiler-integrate-2026-12-02/stock-comparison-27.json`

| Metric | PASS | FAIL | Denominator |
|---|---:|---:|---:|
| Decompile | 5,481 | 0 | 5,481 |
| Recompile | 5,481 | 0 | 5,481 |
| Deterministic | 5,481 | 0 | 5,481 |
| CONST-ID (first pass) | 5,481 | 0 | 5,481 |
| CFG-ID (first pass) | **5,455** (99.53%) | 26 | 5,481 |
| Dataflow-ID (first pass) | **5,455** (99.53%) | 26 | 5,481 |
| All three gates together | **5,455** (99.53%) | 26 | 5,481 |
| Prototypes CFG-equal | **83,632** (99.96%) | 34 | 83,666 |
| Proto count mismatches | 0 | — | 5,481 |
| Class swaps (first pass) | 0 | — | 5,481 |
| Regressions vs `tail-value-ownership-full` | 0 | — | 5,481 |

Runtime: 834.3 s (`inputProfileRouted=13`, `dataflowFailAmongCfgPass=0`, `errors=0`).

### Remaining 26 failing modules (first CFG failure class)

1. `Lotus_Interface_ChatRedux.lua_B` — `LABEL CLOSEUPVALS -> GETIMPORT`
2. `Lotus_Interface_DiegeticFoundry.lua_B` — `LABEL GETFIELD -> GETUPVAL`
3. `Lotus_Interface_LoadOutRedux.lua_B` — `LABEL GETIMPORT -> IF EQK`
4. `Lotus_Interface_PostCameraUpdateHud.lua_B` — `LABEL FORGPREP -> NAMECALL`
5. `Lotus_Interface_StoreItemUtilities.lua_B` — `LABEL IF TRUTHY -> GETUPVAL`
6. `Lotus_Interface_ThemedSquadOverlay.lua_B` — `LABEL IF TRUTHY -> NOT`
7. `Lotus_Interface_TouchControlsInterface.lua_B` — `LABEL IF TRUTHY -> GETUPVAL`
8. `Lotus_Powersuits_Excalibur_Abilities_SlashDashNew.lua_B` — `LABEL NAMECALL -> FORGPREP`
9. `Lotus_Powersuits_IronFrame_Abilities_IronFrameEruption.lua_B` — `LABEL FORGPREP -> ADDK`
10. `Lotus_Powersuits_Necro_Abilities_SearchTheDead.lua_B` — `LABEL FORGPREP -> NAMECALL`
11. `Lotus_Powersuits_Ninja_Abilities_NinjaStormNew.lua_B` — `LABEL GETFIELD -> GETUPVAL`
12. `Lotus_Powersuits_Runner_Abilities_RunnerRush.lua_B` — `LABEL LOAD -> LOAD`
13. `Lotus_Scripts_ChallengeRooms_WaveChallenge.lua_B` — `LABEL GETIMPORT -> GETIMPORT`
14. `Lotus_Scripts_Eidolon_EidolonMP.lua_B` — `LABEL FORGPREP -> NAMECALL`
15. `Lotus_Scripts_Events_EventVendor.lua_B` — `LABEL LOAD -> GETUPVAL`
16. `Lotus_Scripts_ExtractionTimer.lua_B` — `LABEL GETIMPORT -> GETTABLE`
17. `Lotus_Scripts_Gameplay_Complications_VolatileAtmosphere.lua_B` — `LABEL FORGPREP -> GETUPVAL`
18. `Lotus_Scripts_Gameplay_VoidTear.lua_B` — `LABEL GETIMPORT -> IF TRUTHY`
19. `Lotus_Scripts_KuvaPath_KuvaPath.lua_B` — `LABEL FORGPREP -> IF EQ`
20. `Lotus_Scripts_Modes_PveDeathMatch.lua_B` — `LABEL GETUPVAL -> IF TRUTHY`
21. `Lotus_Scripts_Modes_TerritoryMission.lua_B` — `LABEL FORGPREP -> GETUPVAL`
22. `Lotus_Scripts_Nemesis_NemesisMission.lua_B` — `LABEL FORGPREP -> NAMECALL`
23. `Lotus_Scripts_ProceduralLevel.lua_B` — `LABEL GETIMPORT -> LOAD`
24. `Lotus_Scripts_Quests_SacrificeQuestChaseUmbra.lua_B` — `LABEL FORGPREP -> IF EQK`
25. `Lotus_Scripts_Restoratives_LibraryScanner.lua_B` — `LABEL GETTABLE -> LOAD`
26. `Lotus_Types_Scripts_Tau_CoH_CoHMission.lua_B` — `LABEL LOAD -> NEWTABLE`

## Limitations and claim boundaries

- Full-corpus run used `--first-pass-only`: it certifies first-pass decompile, recompile, determinism, CONST-ID, CFG-ID, and dataflow-ID against original stock bytecode.
- It does **not** establish original-container byte identity, compiler-closed multi-cycle fixed point across all 5,481 modules, semantic readability acceptance, or live in-game runtime behavior.
- The `RENOVICE_PROMOTED_DEFAULTS=0` switch is for measurement comparison only.
