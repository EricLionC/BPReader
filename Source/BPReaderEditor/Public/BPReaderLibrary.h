#pragma once

#include "CoreMinimal.h"
#include "AssetActionUtility.h"
#include "BPReaderLibrary.generated.h"

UCLASS(Blueprintable)
class BPREADEREDITOR_API UBPReaderLibrary : public UAssetActionUtility
{
    GENERATED_BODY()

public:
    UBPReaderLibrary(); // ƒобавлен конструктор дл€ авто-активации

    UFUNCTION(CallInEditor, BlueprintCallable, Category = "BPReader", meta = (DisplayName = "Entire file", ToolTip = "Export selected assets as a single .md file each."))
    void ExportSelectedBlueprints();

    UFUNCTION(CallInEditor, BlueprintCallable, Category = "BPReader", meta = (DisplayName = "As parts", ToolTip = "Export selected assets split into parts: an index .md plus per-graph files."))
    void ExportSelectedBlueprintsAsParts();

private:
    void RunExport(bool bAsParts);
    static bool ExportOneAsset(UObject* Asset, const FString& OutputDir, bool bAsParts);
    static bool ExportOneBlueprint(UBlueprint* Blueprint, const FString& OutputDir, bool bAsParts);
    static bool ExportOneMaterial(UMaterialInterface* Material, const FString& OutputDir, bool bAsParts);
};