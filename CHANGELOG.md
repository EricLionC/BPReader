# Changelog

All notable changes to the BPReader project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Planned
- Error context instead of boolean results (per-asset/per-file failure messages).
- Unified default-value handling (explicit `0` vs "not set" distinction).
- `FBPReaderExportSettings` — output path presets and report options.
- Golden-file test suite against reference assets.
- Exporter registry for new asset types (Anim Blueprints, Widgets).
- Unified Exec Flow renderer shared between Entire-file and Split modes.

## [1.0.0] - 2026-12-02

### Added
- **Blueprint Export**: Full support for exporting Blueprint assets into Markdown and JSON formats designed for LLM analysis.
- **Material Export**: Full support for exporting Materials and Material Instances, including settings, parameter overrides, and expression graphs.
- **Exec Flow Analysis**: Imperative execution order trees that show exactly how nodes connect via execution pins.
- **Pure Data Flow**: Dedicated trees for pure data chains, highlighting impure nodes as terminals (`*(exec)*`) so LLMs understand value boundaries.
- **Enum Context**: Extracts all enums used in an asset and outputs both the `EntryName` (e.g., `NewEnumerator0`) and `DisplayName` (e.g., `Forward`) so AI can interpret switch/branch nodes correctly.
- **Composite Graphs (FIX #2)**: Recursive export of collapsed graphs (`K2Node_Composite`) as separate graphs with `GraphType = "Composite"`.
- **Cycle & Merge Detection (FIX #3)**: Explicit marking of back-edges (`*(cycle)*`) versus merge points (`*(ref)*`).
- **Context Menu Integration**: Added "Entire file" and "As parts" actions to the Content Browser via `UAssetActionUtility`.
- **Split Export Mode**: Option to export large Blueprints as an index file plus one file per graph.
- **Smart Formatting (FIX #6)**: Markdown uses compact type strings, JSON retains canonical, full types.

### Changed & Optimized
- **Output-Only Pin Links (FIX #4)**: Connections (`LinkedTo`) stored only on output pins, reducing file size by 40–50%.
- **Trivial Default Omission**: Engine default values (0, 0.0, false) on unconnected input pins are hidden from Markdown.
- **Silent Cancel**: Canceling the folder selection dialog cleanly aborts the export.

### Fixed
- **UTF-8 Encoding**: Generated files are saved as UTF-8 without BOM with invalid surrogate sanitization.

## [1.1.0] - 2026-12-03

### Added
- **Blueprint Export**: Full support for exporting Blueprint assets into Markdown and JSON formats designed for LLM analysis.
- **Material Export**: Full support for exporting Materials and Material Instances, including settings, parameter overrides, and expression graphs.
- **Exec Flow Analysis**: Imperative execution order trees that show exactly how nodes connect via execution pins.
- **Pure Data Flow**: Dedicated trees for pure data chains rooted at out-tunnel nodes and pure function entries (function entries without exec outputs), highlighting impure nodes as terminals (`*(exec)*`) so LLMs understand value boundaries.
- **Enum Context**: Extracts all enums used in an asset (variables, graph signatures, pins) and outputs both the `EntryName` (e.g., `NewEnumerator0`) and `DisplayName` (e.g., `Forward`) so AI can interpret switch/branch nodes correctly.
- **Composite Graphs (FIX #2)**: Recursive export of collapsed graphs (`K2Node_Composite`) as separate graphs with `GraphType = "Composite"`, with cycle-safe traversal.
- **Cycle & Merge Detection (FIX #3)**: Explicit marking of back-edges (`*(cycle)*`) versus merge points (`*(ref)*`) to help LLMs understand loop and execution flow.
- **Context Menu Integration**: Added "Entire file" and "As parts" actions to the Content Browser via `UAssetActionUtility`.
- **Automatic Class Registration**: The `UBPReaderLibrary` constructor registers all supported asset classes (`UBlueprint`, `UMaterialInterface`) on creation — no manual array editing required.
- **Split Export Mode**: Option to export large Blueprints as an index file plus one file per graph, saving AI context window limits.
- **Smart Formatting (FIX #6)**: Markdown uses compact type strings (`Actor[]` instead of `array<object<Actor>>`), while JSON retains canonical, full types.
- **Stable Material IDs**: ShortIds are now CRC32 hashes of expression names instead of `PointerHash`, keeping them stable across editor restarts.
- **Material Parent Chain**: For Material Instances the parent chain is resolved root-first; inherited vs overridden parameters are shown in one table (`Override = yes`).
- **Macro Tunnel Interface**: Macro output tunnels are exported as `Parameters`, input tunnels as `ReturnValues` (deduplicated by `Name|Type`).
- **Progress Bar**: `FScopedSlowTask` with per-asset progress frames and asset names.

### Changed & Optimized
- **Layered Architecture**: Plugin restructured into `Utils/`, `Snapshot/`, `Collector/`, `Writer/` layers; writers no longer depend on collectors and consume pure snapshot data only.
- **Shared Utils Layer**: Common helpers (`EscapeMdCell`, `CompactType`, `SaveText`, `IsServiceNode`, `ResolveLinkedPins`, `CompactNodeClass`) moved to `FBPReaderUtils`; the duplicate `ResolveLinkedPins` in the analyzer was removed.
- **Unified Service-Node Filter (FIX #1)**: Comment nodes, disabled nodes and latent-pinned nodes are filtered by a single predicate; latent detection is per-pin (`FLatentActionInfo`) rather than per-node.
- **Output-Only Pin Links (FIX #4)**: Connections (`LinkedTo`) are now stored only on output pins, reducing Markdown file size by 40–50% without losing information.
- **Split Result Honesty**: Split export returns `bIndexOk && bAllGraphFilesOk` — a failed per-graph file no longer masquerades as success.
- **JSON Result Check (P1 FIX)**: `ExportOne*` now verifies the `WriteToJson` return value; the report result reflects both Markdown and JSON writes.
- **Log Category**: Dedicated `LogBPReader` category replaces `LogTemp` warnings; declared as extern so library and modules share it.
- **Build.cs Split**: Module dependencies divided into public (`Core`, `CoreUObject`, `Engine`, `UnrealEd`) and private (`BlueprintGraph`, `Json`, `JsonUtilities`, `Blutility`, `DesktopPlatform`, `Slate`, `SlateCore`).
- **Resilient Material Reflection**: Collector helpers fall back between engine-version property names (`EditorOnlyData`/`EditorOnly`, `TwoSided`/`bTwoSided`, `MemberName`/`ParameterName`).
- **Root-First Material Settings**: Instance settings are read from the root material so inherited values are always populated.
- **Trivial Default Omission**: Engine default values (0, 0.0, false) on unconnected input pins are hidden from Markdown to reduce noise.
- **Silent Cancel**: Canceling the folder selection dialog now cleanly aborts the export without error dialogs.

### Fixed
- **Deprecated `Inputs` Array (C4996)**: Replaced with `CountInputs()`/`GetInput(i)` for expression inputs — removes the deprecation warning on current engine versions.
- **UTF-8 Encoding**: All generated files are strictly saved as UTF-8 without BOM with invalid surrogate sanitization to prevent mojibake.
- **Source Encoding Safety**: Source files normalized to UTF-8 with BOM; mojibake from mixed-encoding edits eliminated.
