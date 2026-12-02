#include "BPReaderLibrary.h"
#include "Engine/Blueprint.h"
#include "Collector/FBPGraphCollector.h"
#include "Collector/FExecFlowAnalyzer.h"
#include "Collector/FMaterialCollector.h"
#include "Writer/FBPReportWriter.h"
#include "Writer/FMaterialReportWriter.h"
#include "Misc/Paths.h"
#include "EditorUtilityLibrary.h"
#include "Misc/MessageDialog.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"

bool UBPReaderLibrary::ExportOneBlueprint(UBlueprint* Blueprint, const FString& OutputDir, bool bAsParts)
{
    if (!Blueprint) return false;

    FBPReaderSnapshot Snapshot;
    if (!FBPGraphCollector::Collect(Blueprint, Snapshot)) return false;

    FExecFlowAnalyzer::Analyze(Blueprint, Snapshot);

    const FString Base = OutputDir / Blueprint->GetName();

    bool bMdOk = false;
    if (bAsParts)
    {
        bMdOk = FBPReportWriter::WriteToMarkdownSplit(Snapshot, Base + TEXT(".md"));
    }
    else
    {
        bMdOk = FBPReportWriter::WriteToMarkdown(Snapshot, Base + TEXT(".md"));
    }

    FBPReportWriter::WriteToJson(Snapshot, Base + TEXT(".json"));
    return bMdOk;
}

bool UBPReaderLibrary::ExportOneMaterial(UMaterialInterface* Material, const FString& OutputDir, bool bAsParts)
{
    if (!Material) return false;

    FMaterialSnapshot Snapshot;
    if (!FMaterialCollector::Collect(Material, Snapshot)) return false;

    const FString Base = OutputDir / Material->GetName();

    bool bMdOk = false;
    if (bAsParts)
    {
        bMdOk = FMaterialReportWriter::WriteToMarkdownSplit(Snapshot, Base + TEXT(".md"));
    }
    else
    {
        bMdOk = FMaterialReportWriter::WriteToMarkdown(Snapshot, Base + TEXT(".md"));
    }

    FMaterialReportWriter::WriteToJson(Snapshot, Base + TEXT(".json"));
    return bMdOk;
}

bool UBPReaderLibrary::ExportOneAsset(UObject* Asset, const FString& OutputDir, bool bAsParts)
{
    if (!Asset) return false;

    if (UBlueprint* BP = Cast<UBlueprint>(Asset))
    {
        return ExportOneBlueprint(BP, OutputDir, bAsParts);
    }
    if (UMaterialInterface* Material = Cast<UMaterialInterface>(Asset))
    {
        return ExportOneMaterial(Material, OutputDir, bAsParts);
    }
    return false;
}

void UBPReaderLibrary::RunExport(bool bAsParts)
{
    TArray<UObject*> SelectedAssets = UEditorUtilityLibrary::GetSelectedAssets();
    if (SelectedAssets.Num() == 0)
    {
        FMessageDialog::Open(EAppMsgType::Ok,
            FText::FromString(TEXT("Nothing selected. Select at least one Blueprint or Material in the Content Browser.")));
        return;
    }

    FString OutputDir;
    {
        const void* ParentWindowHandle = nullptr;
        if (FSlateApplication::IsInitialized())
        {
            ParentWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
        }

        IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
        if (!DesktopPlatform)
        {
            FMessageDialog::Open(EAppMsgType::Ok,
                FText::FromString(TEXT("DesktopPlatform is unavailable — cannot pick a folder.")));
            return;
        }

        const FString DefaultPath = FPaths::ProjectSavedDir() / TEXT("BPReader");
        const bool bPicked = DesktopPlatform->OpenDirectoryDialog(
            ParentWindowHandle,
            TEXT("Where to save the BPReader export?"),
            DefaultPath,
            OutputDir);

        if (!bPicked || OutputDir.IsEmpty())
        {
            UE_LOG(LogTemp, Log, TEXT("BPReader: export cancelled (no folder picked)."));
            return;
        }
    }

    int32 ExportedCount = 0;
    int32 UnsupportedCount = 0;
    for (UObject* Asset : SelectedAssets)
    {
        if (ExportOneAsset(Asset, OutputDir, bAsParts))
        {
            ExportedCount++;
            UE_LOG(LogTemp, Warning, TEXT("BPReader: Exported %s -> %s"),
                *Asset->GetName(), *OutputDir);
        }
        else
        {
            UnsupportedCount++;
            UE_LOG(LogTemp, Warning, TEXT("BPReader: Skipped %s (unsupported type: %s)"),
                *Asset->GetName(), *Asset->GetClass()->GetName());
        }
    }

    UE_LOG(LogTemp, Warning,
        TEXT("BPReader: Exported %d of %d selected assets (%d skipped as unsupported) [%s]."),
        ExportedCount, SelectedAssets.Num(), UnsupportedCount,
        bAsParts ? TEXT("As parts") : TEXT("Entire file"));
}

void UBPReaderLibrary::ExportSelectedBlueprints()
{
    RunExport(false);
}

void UBPReaderLibrary::ExportSelectedBlueprintsAsParts()
{
    RunExport(true);
}
