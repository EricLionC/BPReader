// Copyright (c) 2025. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Snapshot/FBPGraphSnapshot.h"

class UBlueprint;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;

class BPREADEREDITOR_API FBPGraphCollector
{
public:
    static bool Collect(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot);

private:
    static void CollectVariables(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot);
    static void CollectGraph(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo);
    static void CollectGraphVariables(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo);
    static void BuildPureDataFlow(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo);
    static void TraversePureDataFlow(
        UEdGraphPin* InPinFromParent,
        UEdGraphNode* Node,
        TSet<UEdGraphNode*>& ExpandedNodes,
        TSet<UEdGraphNode*>& PathNodes,
        FBPReaderExecStep& OutStep);
    static void CollectNode(UEdGraphNode* Node, FBPReaderNodeInfo& OutNodeInfo);
    static void CollectPin(UEdGraphPin* Pin, UEdGraphNode* OwnerNode, FBPReaderPinInfo& OutPinInfo);
    static void ExtractLiteral(UEdGraphPin* Pin, FBPReaderLiteral& OutLiteral);
    static FString GenerateNodeId(const UEdGraphNode* Node);
    static FString GeneratePinId(const UEdGraphPin* Pin);
};