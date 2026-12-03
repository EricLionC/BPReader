#pragma once

#include "CoreMinimal.h"
#include "Snapshot/FBPGraphSnapshot.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphNode.h"

class BPREADEREDITOR_API FBPReaderUtils
{
public:
    static FString SanitizeForUtf8(const FString& In);
    static int32 CountLinesLocal(const FString& In);
    static FString EscapeMdCell(const FString& In);
    static bool SaveText(const FString& Content, const FString& FilePath);
    static FString TrimPinGuidSuffix(const FString& PinName);
    static FString TypeToDisplay(const FEdGraphPinType& Type);
    static bool IsServiceNode(UEdGraphNode* Node);
    static bool HasAnyExecPin(UEdGraphNode* Node);
    static void ResolveLinkedPins(UEdGraphPin* Pin, TArray<UEdGraphPin*>& OutResolved, TSet<UEdGraphPin*>& Visited);
    static FString CompactNodeClass(const FString& In);
    static FString CompactType(const FString& In);
    static bool IsTrivialDefault(const FBPReaderPinInfo& Pin);
    static bool IsEnumPlaceholder(const FBPReaderEnumValue& V);
};