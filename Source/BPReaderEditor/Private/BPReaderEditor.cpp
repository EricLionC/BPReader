#include "BPReaderEditor.h"

#define LOCTEXT_NAMESPACE "FBPReaderEditorModule"

void FBPReaderEditorModule::StartupModule()
{
    UE_LOG(LogTemp, Warning, TEXT("BPReaderEditor module started"));
}

void FBPReaderEditorModule::ShutdownModule()
{
    UE_LOG(LogTemp, Warning, TEXT("BPReaderEditor module shut down"));
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FBPReaderEditorModule, BPReaderEditor)