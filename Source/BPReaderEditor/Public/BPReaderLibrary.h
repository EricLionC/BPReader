#pragma once

#include "CoreMinimal.h"
#include "AssetActionUtility.h"
#include "BPReaderLibrary.generated.h"

UCLASS(Blueprintable)
class BPREADEREDITOR_API UBPReaderLibrary : public UAssetActionUtility
{
    GENERATED_BODY()

public:
    // Context menu: "Entire file" — one .md per asset (Blueprint or Material).
    UFUNCTION(CallInEditor, BlueprintCallable, Category = "BPReader",
        meta = (DisplayName = "Entire file",
            ToolTip = "Export selected assets as a single .md file each (Blueprints and Materials; plus index .json)."))
    void ExportSelectedBlueprints();

    // Context menu: "As parts" — index file + one .md per graph (Blueprints)
    // or index + Expressions.md (Materials).
    UFUNCTION(CallInEditor, BlueprintCallable, Category = "BPReader",
        meta = (DisplayName = "As parts",
            ToolTip = "Export selected assets split into parts: an index .md plus per-graph files (Blueprints) or Expressions.md (Materials). Recommended for large assets."))
    void ExportSelectedBlueprintsAsParts();

private:
    // Shared pipeline: folder dialog, loop over selected assets, summary.
    void RunExport(bool bAsParts);

    // Dispatch by asset type.
    static bool ExportOneAsset(UObject* Asset, const FString& OutputDir, bool bAsParts);

    static bool ExportOneBlueprint(UBlueprint* Blueprint, const FString& OutputDir, bool bAsParts);
    static bool ExportOneMaterial(UMaterialInterface* Material, const FString& OutputDir, bool bAsParts);
};
