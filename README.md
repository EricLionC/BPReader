# BPReader

![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-5.8-blueviolet)
![License](https://img.shields.io/badge/License-MIT-green)

**BPReader** is an Editor-only Unreal Engine plugin that exports Blueprint and Material graphs into clean, structured Markdown and JSON reports.

Designed specifically for LLM consumption, it translates complex visual node graphs into text that ChatGPT, Claude, DeepSeek, or Gemini can read, understand, and refactor. Instead of trying to take dozens of blurry screenshots, just export the graph and paste the text into your AI assistant.

## Features

- **Blueprint Export**: variable tables, full node graphs (pins, literals, defaults, connections), and the complete **Exec Flow** tree (imperative execution order) with loop and merge markers.
- **Pure Data Flow**: isolates pure data chains from tunnel nodes and pure function entries, marking impure terminals — makes it easy for an LLM to trace math or variable logic.
- **Enum Context**: exports actual entry/display name pairs of every enum used in the graph, so the LLM knows that `NewEnumerator0` actually means `Forward`.
- **Material Export**: settings, parameters, and the full expression network. For Material Instances, the parent chain is resolved root-first and inherited vs overridden parameters are shown in one table (`Override = yes`).
- **Composite Graphs**: collapsed subgraphs (Composite, Macro graphs) are exported as separate full graph entries instead of opaque placeholders.
- **Cross-Format Consistency**: ShortIds in Markdown reports are the first 8 hex characters of `NodeId` in the JSON index — an LLM can jump between formats without guessing.
- **Smart Formatting**: types are compacted in Markdown for human readability (`Actor[]` instead of `array<object<Actor>>`), while JSON retains canonical, full types for machine parsing. Trivial defaults and enum placeholders are suppressed to keep reports small.
- **Two Export Modes**: "Entire file" (one `.md` per asset) or "As parts" (index `.md` + one file per graph). Recommended for massive Blueprints to save AI context window limits.
- **Progress & Filtering**: a slow-task progress bar shows export state per asset; the context menu appears only for supported asset types (Blueprints, Materials and their instances).

## Example Output

Here is a small snippet of what a Blueprint exported by BPReader looks like:

````markdown
# Blueprint: BP_TestPawn (Pawn)

## Enums

- `eSelector`: Forward (NewEnumerator0), ToRight (NewEnumerator1),
  ToLeft (NewEnumerator2), Bsckward (NewEnumerator3)

## Exec Flow

_Marks: `*(cycle)*` — back-edge (loop returns here); `*(ref)*` — merge (subtree expanded above)._

### Flow: Event BeginPlay

- TestOne [054665AB]
  - Branch [8051C136]
    - [then] PrintString [AD48F880]
    - [else] Set Timer by Event [C81C8020]
````

## How to Use

### Installation

**Option A — precompiled (no toolchain required):**
Download the latest Release archive, extract it into `YourProject/Plugins/BPReader/`, and rebuild/reopen the project.

**Option B — build from source:**
Clone or copy this repository into `YourProject/Plugins/BPReader/`. The module compiles automatically the next time you open the project (make sure you have Visual Studio or another toolchain installed, then generate project files).

The plugin is editor-only and requires no runtime components.

### Activation & Usage

1. **Create the utility Blueprint (one-time setup).**
   In the Content Browser: right-click → Blueprints → Blueprint Class → **Editor Utility** → **BPReader Library**.
   Name it anything you like, e.g. `BP_ReaderUtility`.
   On creation, the constructor automatically registers all supported asset classes — Blueprints, Materials and Material Instances — so you do **not** need to edit the Supported Classes array.
   This asset is required because Unreal Engine shows Scripted Asset Actions in the context menu only when an Editor Utility Blueprint based on the action class exists in the project.

2. **Export.**
   Right-click any supported asset (or a multi-selection) in the Content Browser → **Scripted Asset Actions → BPReader** → choose:
   - **Entire file** — writes one `.md` report per asset (plus an index `.json`);
   - **As parts** — writes an index `.md` plus one file per graph (Blueprints) or `Expressions.md` (Materials). Recommended for large assets.

   Pick an output folder in the system dialog and wait for the progress bar to finish. Reports land next to the folder you selected, one `.md`/`.json` pair per asset.

## What the Reports Contain

| Section | Markdown report | JSON export |
|---|---|---|
| Asset header | name, parent class, engine/plugin version, generation timestamp | same, plus a `FormatNote` |
| Enums | entry ↔ display name pairs | same |
| Variables / Parameters | compacted types, defaults, flags; Material Instances show inherited vs overridden (`Override = yes`) | canonical full types, override flags |
| Node graphs | full nodes with pins, literals, defaults and connections (ShortIds) | node lists (name / class / full NodeId) |
| Exec Flow | imperative tree with `[pin]` labels, `*(cycle)*` / `*(ref)*` markers | flow trees as nested steps |
| Pure Data Flow | pure chains from tunnels / pure function entries | omitted (present in the `.md`) |
| Materials | settings, parameter tables, full expression network with links | settings, parameters, expression list with connections |

JSON for Blueprints is an **index-only** format (variables, node lists, flow trees, enums); pins, literals and links live in the Markdown report. JSON for Materials is a **full** graph export. ShortIds in Markdown are the first 8 hex characters of the corresponding `NodeId` in JSON.

## Limitations

- **Composite graphs** are exported as full, separate graph sections, but the Exec Flow traversal does not descend *into* composites — the composite appears as a single step; open its graph section for details.
- **Pure Data Flow** sections are omitted when the graph contains no pure chains from tunnels or pure function entries — the data is still available via pin connections in the Graphs section.
- **Disabled, comment and latent nodes** are traversed through (not expanded), keeping flow trees focused on executable logic.
- Nodes without a valid `NodeGuid` fall back to pointer-based ids; such ids are not stable across editor restarts (Blueprint nodes almost always have a valid guid).

## Roadmap

- **v1.2.0** — error context instead of boolean results, unified default-value handling, richer export settings (output path presets, report options).
- **v1.3.0** — golden-file test suite against reference assets, exporter registry for new asset types (e.g. Anim Blueprints, Widgets).

## License

This project is licensed under the MIT License — see the [LICENSE](https://github.com/EricLionC/BPReader/blob/main/LICENSE) file.
