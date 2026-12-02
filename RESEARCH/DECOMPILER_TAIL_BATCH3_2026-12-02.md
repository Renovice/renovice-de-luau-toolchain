# Decompiler Tail Batch 3 (`5,466 -> 5,471 / 5,481`, 99.82%) — 2026-12-02

Date: 2026-12-02
Repository: `repos/toolchains/de-luau-toolchain`
Branch / worktree: `fix/tail15-fast-2026-12-02` (`repos/toolchains/de-luau-toolchain-integrate`)
Base commit: `c11c806` (`5,466 / 5,481`, 15 remaining)

## Hypotheses and results

1. **`RENOVICE_CFG_GUARD_KEEP_DIRECT_LATCH` promotion (`src/emit.h`, `src/main.cpp`, `cert/cfg_class_fixtures.py`):** Promoted direct-latch loop ownership with opt-out `RENOVICE_NO_CFG_GUARD_KEEP_DIRECT_LATCH` wired into the 3 legacy fallback controls (`compound_if_head_for`, `nested_for_latch_while`, `selector_residue`) now owned directly by the CFG renderer. Cleared `Lotus_Scripts_Quests_SacrificeQuestChaseUmbra.lua_B`. **TRUE.**
2. **`OfferNestedLoopChildren` descent into dissolved `NaturalLoop`/`While` (`src/emit.h:5708–5742`):** When a `NaturalLoop`/`While` is rejected under `RENOVICE_NO_PROPER_WHOLE_PROMOTION` and dissolved into SCC states, enqueueing its children lets nested `FORGPREP`/`FORNPREP` loops still be promoted instead of dropping their back-edges as `PDIAG_RAWLATCH`. Opt-out: `RENOVICE_NO_PROPER_DISSOLVED_LOOP_CHILDREN`. Cleared `Lotus_Scripts_Gameplay_Complications_VolatileAtmosphere.lua_B` and `Lotus_Scripts_Modes_TerritoryMission.lua_B`, and brought `Lotus_Scripts_KuvaPath_KuvaPath.lua_B` to 79/79 CFG-ID PASS. **TRUE.**
3. **Widened `RENOVICE_INVERSE_EXHAUSTION_BOOL` (`inverse/inverse_emit.h:216–270`):** Allowed `escape <= end`, any single-instruction constant exhaustion load (`LOADB`/`LOADN`/`LOADNIL`/`LOADK`), and short straight-line default blocks before the join. Cleared `Lotus_Scripts_ExtractionTimer.lua_B`. **TRUE.**
4. **Widened `RENOVICE_INVERSE_SHARED_RETURN_GUARD` (`inverse/inverse_emit.h:375–405`):** Allowed top-level (`ctx.latch < 0`) and 2-instruction constant returns (`LOADNIL`/`LOADB`/`LOADN`/`LOADK` + `RETURN B==2`). Cleared `Lotus_Interface_StoreItemUtilities.lua_B`. **TRUE.**
5. **`RENOVICE_PROPER_DERIVED_ENTRY` promotion (`src/main.cpp`):** Promoted the existing external-entry derivation for Proper regions (32 promoted default flags total); advanced `LoadOutRedux` p376 from `depth=0` to `depth=110` with 0 regressions. **TRUE.**
6. **Rejected intermediate (`37f28b2`, `c540ac7c…`):** An overly conservative `loop_carried_read` guard on `dead_boolean_lifetime` (`src/emit.h`) and early plain-inverse rotation (`src/u44_raw_cmd.h`) regressed `Lotus_Scripts_CrewShip_Encounters_BasicRailJackPatrol.lua_B` and `Lotus_Interface_LotusUtilities.lua_B` (`5,469/5,481`). Reverting both (`38bdde2`) restored both modules cleanly while keeping all 5 new fixes.

## Binary and verification fingerprints

- Final `bin/derecomp.exe` SHA-256: `39a4a315fbb4f4a272e8c2d47a7a5513deda8864832ed1322b4dc18a7fc5ada4` (8,351,416 B; 0 warnings, all 8 built-in selftests PASS).
- Rejected intermediate `bin/derecomp.exe` SHA-256: `c540ac7c10554760ba8e64f5a9030d3cc895e7fcda7263edfd5d52aa8b5c252e` (`5,469/5,481`, 2 regressions).
- Gate exe (`--gate-exe`): `494781ef9b6a94cc3245b28fc306849beba763a40494972cbfe7bc64c4c6015c`.
- Stock corpus: `work/temp/update-check/stock-14f3d67d0e73d7ea` (5,481 modules).
- Deterministic fixtures (clean env):
  - `cert/cfg_class_fixtures.py`: **211 / 211 PASS**
  - `cert/dataflow_identity_fixtures.py`: **181 / 181 PASS**
  - `cert/input_profile_fixtures.py`: **16 / 16 PASS**
  - `cert/proto_shape_fixtures.py`: **70 / 70 PASS**

## Full-corpus verification (`run-batch3-v2-full`, clean env, zero `--reuse`, 1,097.5 s)

Artifacts:
- `work/diagnostics/decompiler-integrate-2026-12-02/run-batch3-v2-full/results-u44.json`
- `work/diagnostics/decompiler-integrate-2026-12-02/stock-comparison-batch3-v2.json`

| Metric | PASS | FAIL | Denominator |
|---|---:|---:|---:|
| Decompile / Recompile / Deterministic / CONST-ID | 5,481 | 0 | 5,481 |
| CFG-ID (first pass) | **5,472** (99.84%) | 9 | 5,481 |
| Dataflow-ID (first pass) | **5,471** (99.82%) | 10 | 5,481 |
| All three gates together | **5,471** (99.82%) | 10 | 5,481 |
| Prototypes CFG-equal | **83,651** (99.982%) | 15 | 83,666 |
| Fixed vs `c11c806` | **5** all-gates (6 CFG) | — | 5,481 |
| Regressed vs `c11c806` | **0** | — | 5,481 |

**5 newly-passing modules:** `Lotus_Interface_StoreItemUtilities.lua_B`, `Lotus_Scripts_ExtractionTimer.lua_B`, `Lotus_Scripts_Gameplay_Complications_VolatileAtmosphere.lua_B`, `Lotus_Scripts_Modes_TerritoryMission.lua_B`, `Lotus_Scripts_Quests_SacrificeQuestChaseUmbra.lua_B`.

**10 remaining failing modules (15 CFG-failing prototypes + 1 DF-only):**
1. `Lotus_Scripts_KuvaPath_KuvaPath.lua_B` (0p CFG / 1p DF: p52)
2. `Lotus_Powersuits_Excalibur_Abilities_SlashDashNew.lua_B` (1p: p18)
3. `Lotus_Powersuits_Necro_Abilities_SearchTheDead.lua_B` (1p: p14)
4. `Lotus_Scripts_Events_EventVendor.lua_B` (1p: p20)
5. `Lotus_Scripts_ProceduralLevel.lua_B` (1p: p65)
6. `Lotus_Scripts_Restoratives_LibraryScanner.lua_B` (1p: p13)
7. `Lotus_Scripts_Eidolon_EidolonMP.lua_B` (2p: p103, p129)
8. `Lotus_Interface_LoadOutRedux.lua_B` (2p: p376, p457)
9. `Lotus_Interface_ChatRedux.lua_B` (3p: p182, p194, p536)
10. `Lotus_Interface_PostCameraUpdateHud.lua_B` (3p: p45, p50, p68)

## Limitations

First-pass stock-identity only (`--first-pass-only --dataflow`, zero `--reuse`); does not establish original-container byte identity, compiler-closed multi-cycle fixed point, or live in-game behavior.
