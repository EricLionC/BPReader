# Changelog

All notable changes to the BPReader project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-02

### Added
- **Blueprint Export**: Full support for exporting Blueprint assets into Markdown and JSON formats designed for LLM analysis.
- **Material Export**: Full support for exporting Materials and Material Instances, including settings, parameter overrides, and expression graphs.
- **Exec Flow Analysis**: Imperative execution order trees that show exactly how nodes connect via execution pins.
- **Pure Data Flow**: Dedicated trees for pure data chains, highlighting impure nodes as terminals (`*(exec)*`) so LLMs understand value boundaries.
- **Enum Context**: Extracts all enums used in an asset and outputs both the `EntryName` (e.g., `NewEnumerator0`) and `DisplayName` (e.g., `Forward`) so AI can interpret switch/branch nodes correctly.
- **Composite Graphs (FIX #2)**: Recursive export of collapsed graphs (`K2Node_Composite`) as separate graphs with `GraphType = "Composite"`.
- **Cycle & Merge Detection (FIX #3)**: Explicit marking of back-edges (`*(cycle)*`) versus merge points (`*(ref)*`) to help LLMs understand loop and execution flow.
- **Context Menu Integration**: Added "Entire file" and "As parts" actions to the Content Browser via `UAssetActionUtility`.
- **Split Export Mode**: Option to export large Blueprints as an index file plus one file per graph, saving AI context window limits.
- **Smart Formatting (FIX #6)**: Markdown uses compact type strings (`Actor[]` instead of `array<object<Actor>>`), while JSON retains canonical, full types.

### Changed & Optimized
- **Output-Only Pin Links (FIX #4)**: Connections (`LinkedTo`) are now stored only on output pins, reducing Markdown file size by 40–50% without losing information.
- **Trivial Default Omission**: Engine default values (0, 0.0, false) on unconnected input pins are hidden from Markdown to reduce noise.
- **UTF-8 Encoding**: All generated files are strictly saved as UTF-8 without BOM with invalid surrogate sanitization to prevent mojibake.
- **Silent Cancel**: Canceling the folder selection dialog now cleanly aborts the export without showing an error dialog.

### Known Issues (Planned for v1.1.0)
- **Service-Node Desync**: Disabled nodes or latent nodes may occasionally appear in the Exec Flow tree but are missing from the Graphs list, causing dangling ShortId references.
- **Silent JSON Failure**: If the JSON file fails to save (e.g., due to file permissions), the export function may still report success if the Markdown saved correctly.
- **Unstable Material IDs**: Material expression ShortIds are generated using pointer hashes and may change across editor restarts, breaking diffing.
- **Deprecated API Warning**: `GetInputsView()` is deprecated in UE 5.8, resulting in a C4996 compiler warning (safe to ignore).