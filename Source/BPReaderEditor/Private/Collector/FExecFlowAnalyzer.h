// Copyright (c) 2025. All Rights Reserved.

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
    // –екурсивный обход exec-flow одного узла.
    //   InPinFromParent Ч exec-пин родител€, через который мы вошли (nullptr дл€ root).
    //   ExpandedNodes   Ч глобально раскрытые ноды (дл€ ref-маркеров).
    //   PathNodes       Ч ноды на текущем пути (дл€ детекта циклов).
    static void TraverseStep(
        UEdGraphPin* InPinFromParent,
        UEdGraphNode* Node,
        TSet<UEdGraphNode*>& ExpandedNodes,
        TSet<UEdGraphNode*>& PathNodes,
        FBPReaderExecStep& OutStep);

    // –азворачивает цепочки Knot'ов: возвращает конечные пины, к которым идЄт св€зь.
    static void ResolveLinkedPins(
        UEdGraphPin* Pin,
        TArray<UEdGraphPin*>& OutResolved,
        TSet<UEdGraphPin*>& Visited);

    static UEdGraphPin* GetFirstExecOutputPin(UEdGraphNode* Node);
    static bool IsExecPin(UEdGraphPin* Pin);
};