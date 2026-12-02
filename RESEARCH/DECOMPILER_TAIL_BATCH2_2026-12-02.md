# Decompiler Tail Batch 2 (`5,463 -> 5,466 / 5,481`) — 2026-12-02

Date: 2026-12-02
Repository: `repos/toolchains/de-luau-toolchain`
Branch / worktree: `fix/tail18-four-fixes-2026-12-02` (`repos/toolchains/de-luau-toolchain-integrate`)
Base commit: `96dbae1` (`5,463 / 5,481`, 18 remaining)

## Hypotheses and results

Imported `src/emit.h` from `repos/toolchains/human-readable-lua/RESEARCH/tools/decompiler-tail18-v1/src/emit.h` (+148 / -44 lines) containing four general emitter rules, and tested promotion to `kPromotedDefaultFlags[]` in `src/main.cpp`:

1. **`RENOVICE_PROPER_VALUE_CHAIN` (PROMOTED):** Admits value-producing short-circuit OR chains with a first-state effect prefix in the Proper renderer (`Lotus_Interface_TouchControlsInterface.lua_B` p46).
2. **`RENOVICE_CFG_INTERIOR_ENDLESS_WHILE` (PROMOTED):** Admits strictly contained interior endless `while` loops (one unconditional backedge, no CFG exit) in the CFG renderer (`Lotus_Scripts_Nemesis_NemesisMission.lua_B` p25).
3. **`RENOVICE_SETUPVAL_FASTCALL_IMPORT_ORDER` (PROMOTED):** Preserves `SETUPVAL` / fastcall / import capture ordering (`Lotus_Types_Scripts_Tau_CoH_CoHMission.lua_B` p12/p89).
4. **`RENOVICE_CFG_GUARD_KEEP_DIRECT_LATCH` (KEPT OPT-IN / REJECTED AS DEFAULT):** Recovered `Lotus_Scripts_Quests_SacrificeQuestChaseUmbra.lua_B` in `owned-latch-screen`, but enabling it by default (`bin/derecomp.exe` `949b7ad4…`) failed 6 legacy negative-control checks in `cert/cfg_class_fixtures.py` (`COMPOUND_IF_HEAD_FOR_LEGACY_*`, `NESTED_FOR_LATCH_WHILE_LEGACY_*`, `SELECTOR_RESIDUE_LEGACY_*`, 205/211). Kept in `src/emit.h` behind its opt-in env flag until narrowed.

Result: **TRUE** for the 30-flag promoted default profile (`5,466 / 5,481`, 99.73%, 0 regressions, 478/478 fixtures PASS).

## Binary and verification fingerprints

- Final 30-flag `bin/derecomp.exe` SHA-256: `d04bd666e7882f6d5ea6b5b44ae8e133f08104d4c142516e7a04b5d6f35fdf1e` (8,348,856 B; 0 warnings, all built-in selftests PASS).
- Rejected 31-flag intermediate `bin/derecomp.exe` SHA-256: `949b7ad480a100ce9e9293d0a6f781050faa649aae3c6c14b447473741f3014c` (205/211 CFG fixtures).
- Gate exe (`--gate-exe`): `494781ef9b6a94cc3245b28fc306849beba763a40494972cbfe7bc64c4c6015c`.
- Stock corpus: `work/temp/update-check/stock-14f3d67d0e73d7ea` (5,481 modules).
- Deterministic fixtures (clean env):
  - `cert/cfg_class_fixtures.py`: **211 / 211 PASS**
  - `cert/dataflow_identity_fixtures.py`: **181 / 181 PASS**
  - `cert/input_profile_fixtures.py`: **16 / 16 PASS**
  - `cert/proto_shape_fixtures.py`: **70 / 70 PASS**

## Full-corpus verification (`run-tail18-3fix-full`, clean env, zero `--reuse`, 990.7 s)

Artifacts:
- `work/diagnostics/decompiler-integrate-2026-12-02/run-tail18-3fix-full/results-u44.json`
- `work/diagnostics/decompiler-integrate-2026-12-02/stock-comparison-tail18-3fix.json`

| Metric | PASS | FAIL | Denominator |
|---|---:|---:|---:|
| Decompile / Recompile / Deterministic / CONST-ID | 5,481 | 0 | 5,481 |
| CFG-ID (first pass) | **5,466** (99.73%) | 15 | 5,481 |
| Dataflow-ID (first pass) | **5,466** (99.73%) | 15 | 5,481 |
| Prototypes CFG-equal | **83,645** (99.975%) | 21 | 83,666 |
| Fixed vs `96dbae1` | **3** | — | 5,481 |
| Regressed vs `96dbae1` | **0** | — | 5,481 |

**3 newly-passing modules:** `Lotus_Interface_TouchControlsInterface.lua_B`, `Lotus_Scripts_Nemesis_NemesisMission.lua_B`, `Lotus_Types_Scripts_Tau_CoH_CoHMission.lua_B`.

**15 remaining failing modules (21 prototypes):**
`Lotus_Interface_ChatRedux.lua_B` (3p), `Lotus_Interface_LoadOutRedux.lua_B` (2p), `Lotus_Interface_PostCameraUpdateHud.lua_B` (3p), `Lotus_Interface_StoreItemUtilities.lua_B` (1p), `Lotus_Powersuits_Excalibur_Abilities_SlashDashNew.lua_B` (1p), `Lotus_Powersuits_Necro_Abilities_SearchTheDead.lua_B` (1p), `Lotus_Scripts_Eidolon_EidolonMP.lua_B` (2p), `Lotus_Scripts_Events_EventVendor.lua_B` (1p), `Lotus_Scripts_ExtractionTimer.lua_B` (1p), `Lotus_Scripts_Gameplay_Complications_VolatileAtmosphere.lua_B` (1p), `Lotus_Scripts_KuvaPath_KuvaPath.lua_B` (1p), `Lotus_Scripts_Modes_TerritoryMission.lua_B` (1p), `Lotus_Scripts_ProceduralLevel.lua_B` (1p), `Lotus_Scripts_Quests_SacrificeQuestChaseUmbra.lua_B` (1p), `Lotus_Scripts_Restoratives_LibraryScanner.lua_B` (1p).

## Limitations

First-pass stock-identity only (`--first-pass-only --dataflow`, zero `--reuse`); does not establish original-container byte identity, compiler-closed multi-cycle fixed point, or live in-game behavior.
