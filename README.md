# BPReader

![Unreal Engine](https://img.shields.io/badge/Unreal%20Engine-5.8-blueviolet)
![License](https://img.shields.io/badge/License-MIT-green)

**BPReader** is an Editor-only Unreal Engine plugin that exports Blueprint and Material graphs into clean, structured Markdown and JSON reports. 

Designed specifically for LLM consumption, it translates complex visual node graphs into text that ChatGPT, Claude, or Gemini can read, understand, and refactor. Instead of trying to take dozens of blurry screenshots, just export the graph and paste the text into your AI assistant.

## Features

- **Blueprint Export**: Variable tables, full node graphs (pins, literals, connections), and the complete **Exec Flow** tree (imperative execution order).
- **Pure Data Flow**: Isolates pure data chains and marks impure terminals, making it easy for an LLM to trace math or variable logic.
- **Enum Context**: Exports the actual names and display values of enums used in the graph, so the LLM knows that `NewEnumerator0` actually means `Forward`.
- **Material Export**: Dumps material settings, parameter overrides, and the full expression network.
- **Smart Formatting**: Types are compacted in Markdown for human readability (`Actor[]` instead of `array<object<Actor>>`), while JSON retains canonical, full types for machine parsing.
- **Two Export Modes**: "Entire file" (one `.md` per asset) or "As parts" (index `.md` + one file per graph). Recommended for massive Blueprints to save AI context window limits.

## Example Output

Here is a small snippet of what a Blueprint exported by BPReader looks like:

```markdown
# Blueprint: BP_TestPawn (Pawn)

## Enums
- `eSelector`: Forward (NewEnumerator0), ToRight (NewEnumerator1), ToLeft (NewEnumerator2), Bsckward (NewEnumerator3)

## Exec Flow
### Flow: Event BeginPlay
- TestOne [054665AB]
  - Branch [8051C136]
    - [then] PrintString [AD48F880]
    - [else] Set Timer by Event [C81C8020]

## Graphs
### EventGraph
#### **Branch** [8051C136] (Branch)
  - in Exec execute
  - in bool Condition
  - out Exec then → AD48F880.execute
  - out Exec else → C81C8020.execute
`````

## Installation
Requirements: Unreal Engine 5.8 or newer.

- **Option A: Precompiled (No C++ toolchain required)
Go to the Releases page.**

  1. Download the .zip archive for your engine version (e.g., BPReader-v1.0.0-UE5.8.zip).

  2. Extract the BPReader folder into your project's Plugins/ directory:
MyProject/Plugins/BPReader/

  3. Launch your project.

- **Option B: From Source (C++ Project)
Clone this repository or download the source code.**

  1. Place the BPReader folder into your project's Plugins/ directory.

  2. Right-click your .uproject file and select Generate Visual Studio project files.

  3. Build the project from Visual Studio (Development Editor | Win64).

## Activation & Usage
*Because BPReader is a C++ class inheriting from UAssetActionUtility, Unreal Engine requires you to create a Blueprint wrapper to set which asset types it supports.*

- **Step 1: Enable the Plugin**

  1.1 Open your project. Go to Edit -> Plugins.

  1.2 Search for BPReader and check the box next to it.

  1.3 Restart the editor when prompted.

- **Step 2: Create the Utility Blueprint**

  2.1 In the Content Browser, right-click and select Blueprint Class.

  2.2 Expand All Classes and search for BPReaderLibrary. Select it and name the blueprint (e.g., BP_ReaderUtility).

  2.3 Open BP_ReaderUtility.

  2.4 In the Details panel on the right, find the Supported Classes array.

  2.5 Add the asset types you want to export: Blueprint, Material, and Material Instance.

- **Step 3: Export**

  3.1 Select any Blueprint or Material in your Content Browser.

  3.2 Right-click it, and at the bottom of the menu under Scripted Asset Actions, you will see:

  #### Entire file: 
  Exports one .md and one .json.
  #### As parts: 
  Exports an index .md + a subfolder containing one .md per graph.

  3.3 Choose a destination folder and let the export run.

## JSON vs Markdown (The Asymmetry)
Blueprint JSON is an index only. It contains variables, node lists, flow trees, and enums. It does not contain pins or links (this keeps the JSON small; use the Markdown for full details).

Material JSON is full. It contains the entire expression graph, links, and literals.

Markdown always contains the full graph with pins and links.

## Known Issues (v1.0.0)
- **Service nodes (comments, disabled nodes) may occasionally appear in the Exec Flow tree even if they are hidden from the Graphs list. (Fix planned for v1.1.0).**

- **Material ShortIds are generated using pointer hashes and may change across editor restarts. (Stable GUID migration planned).**

- **GetInputsView() is deprecated in UE 5.8 and will throw a C4996 warning during compilation. This is safe to ignore for now.**

## License
This project is licensed under the MIT License - see the [LICENSE](https://github.com/EricLionC/BPReader/edit/main/LICENSE) file for details.

  - in Exec execute
  - in bool Condition
  - out Exec then → AD48F880.execute
  - out Exec else → C81C8020.execute
