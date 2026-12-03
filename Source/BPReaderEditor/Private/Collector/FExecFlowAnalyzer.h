#pragma once

#include "CoreMinimal.h"
#include "Snapshot/FBPGraphSnapshot.h"

class UBlueprint;
class UEdGraph;
class UEdGraphPin;
class UEdGraphNode;

class BPREADEREDITOR_API FExecFlowAnalyzer
{
public:
    static void Analyze(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot);

private:
    static void TraverseStep(UEdGraphPin* InPinFromParent, UEdGraphNode* Node, TSet<UEdGraphNode*>& ExpandedNodes, TSet<UEdGraphNode*>& PathNodes, FBPReaderExecStep& OutStep);
    static UEdGraphPin* GetFirstExecOutputPin(UEdGraphNode* Node);
    static bool IsExecPin(UEdGraphPin* Pin);
};