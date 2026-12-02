#pragma once

#include "CoreMinimal.h"
#include "Snapshot/FMaterialSnapshot.h"

class BPREADEREDITOR_API FMaterialReportWriter
{
public:
    // "Entire file": one .md — settings, parameters, full expression graph.
    static bool WriteToMarkdown(const FMaterialSnapshot& Snapshot, const FString& OutputFilePath);

    // "As parts": index .md (settings + parameters + expression list) plus
    // <AssetName>/Expressions.md with the full graph.
    static bool WriteToMarkdownSplit(const FMaterialSnapshot& Snapshot, const FString& IndexFilePath);

    // JSON index: settings, parameters (with override flags), expression list
    // with class/id/literals/connections.
    static bool WriteToJson(const FMaterialSnapshot& Snapshot, const FString& OutputFilePath);
};