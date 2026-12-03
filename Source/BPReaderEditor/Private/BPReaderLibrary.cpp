#include "BPReaderLibrary.h"
#include "Engine/Blueprint.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Collector/FBPGraphCollector.h"
#include "Collector/FExecFlowAnalyzer.h"
#include "Collector/FMaterialCollector.h"
#include "Writer/FBPReportWriter.h"
#include "Writer/FMaterialReportWriter.h"
#include "Misc/Paths.h"
#include "EditorUtilityLibrary.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"

UBPReaderLibrary::UBPReaderLibrary()
{
    // Автоматическая активация для классов ассетов
    SupportedClasses.Add(UBlueprint::StaticClass());
    SupportedClasses.Add(UMaterial::StaticClass());
    SupportedClasses.Add(UMaterialInstance::StaticClass());
}

bool UBPReaderLibrary::ExportOneBlueprint(UBlueprint* Blueprint, const FString& OutputDir, bool bAsParts)
{
    if (!Blueprint) return false;
    FBPReaderSnapshot Snapshot;
    if (!FBPGraphCollector::Collect(Blueprint, Snapshot)) return false;
    FExecFlowAnalyzer::Analyze(Blueprint, Snapshot);

    const FString Base = OutputDir / Blueprint->GetName();
    bool bMdOk = bAsParts ? FBPReportWriter::WriteToMarkdownSplit(Snapshot, Base + TEXT(".md")) : FBPReportWriter::WriteToMarkdown(Snapshot, Base + TEXT(".md"));

    // P1 FIX: проверяем возврат JSON
    const bool bJsonOk = FBPReportWriter::WriteToJson(Snapshot, Base + TEXT(".json"));
    return bMdOk && bJsonOk;
}

bool UBPReaderLibrary::ExportOneMaterial(UMaterialInterface* Material, const FString& OutputDir, bool bAsParts)
{
    if (!Material) return false;
    FMaterialSnapshot Snapshot;
    if (!FMaterialCollector::Collect(Material, Snapshot)) return false;

    const FString Base = OutputDir / Material->GetName();
    bool bMdOk = bAsParts ? FMaterialReportWriter::WriteToMarkdownSplit(Snapshot, Base + TEXT(".md")) : FMaterialReportWriter::WriteToMarkdown(Snapshot, Base + TEXT(".md"));

    // P1 FIX: проверяем возврат JSON
    const bool bJsonOk = FMaterialReportWriter::WriteToJson(Snapshot, Base + TEXT(".json"));
    return bMdOk && bJsonOk;
}

bool UBPReaderLibrary::ExportOneAsset(UObject* Asset, const FString& OutputDir, bool bAsParts)
{
    if (!Asset) return false;
    if (UBlueprint* BP = Cast<UBlueprint>(Asset)) return ExportOneBlueprint(BP, OutputDir, bAsParts);
    if (UMaterialInterface* Material = Cast<UMaterialInterface>(Asset)) return ExportOneMaterial(Material, OutputDir, bAsParts);
    return false;
}

void UBPReaderLibrary::RunExport(bool bAsParts)
{
    TArray<UObject*> SelectedAssets = UEditorUtilityLibrary::GetSelectedAssets();
    if (SelectedAssets.Num() == 0)
    {
        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("Nothing selected. Select at least one Blueprint or Material.")));
        return;
    }

    FString OutputDir;
    {
        const void* ParentWindowHandle = FSlateApplication::IsInitialized() ? FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr) : nullptr;
        IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
        if (!DesktopPlatform)
        {
            FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("DesktopPlatform is unavailable.")));
            return;
        }
        const FString DefaultPath = FPaths::ProjectSavedDir() / TEXT("BPReader");
        if (!DesktopPlatform->OpenDirectoryDialog(ParentWindowHandle, TEXT("Where to save the BPReader export?"), DefaultPath, OutputDir) || OutputDir.IsEmpty())
        {
            UE_LOG(LogTemp, Log, TEXT("BPReader: export cancelled."));
            return;
        }
    }

    // UX FIX: прогресс-бар для массового экспорта
    FScopedSlowTask SlowTask(SelectedAssets.Num(), FText::FromString(TEXT("Exporting BPReader reports...")));
    SlowTask.MakeDialog();

    int32 ExportedCount = 0;
    int32 UnsupportedCount = 0;

    for (UObject* Asset : SelectedAssets)
    {
        SlowTask.EnterProgressFrame(1.0f, FText::FromString(FString::Printf(TEXT("Exporting %s"), *Asset->GetName())));

        if (ExportOneAsset(Asset, OutputDir, bAsParts))
        {
            ExportedCount++;
            UE_LOG(LogTemp, Log, TEXT("BPReader: Exported %s -> %s"), *Asset->GetName(), *OutputDir);
        }
        else
        {
            UnsupportedCount++;
            UE_LOG(LogTemp, Warning, TEXT("BPReader: Skipped %s"), *Asset->GetName());
        }
    }

    UE_LOG(LogTemp, Log, TEXT("BPReader: Exported %d of %d selected assets (%d skipped)."), ExportedCount, SelectedAssets.Num(), UnsupportedCount);
}

void UBPReaderLibrary::ExportSelectedBlueprints() { RunExport(false); }
void UBPReaderLibrary::ExportSelectedBlueprintsAsParts() { RunExport(true); }