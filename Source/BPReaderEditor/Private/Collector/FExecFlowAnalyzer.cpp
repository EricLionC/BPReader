// Copyright (c) 2025. All Rights Reserved.
// BPReader — Editor-only plugin for exporting Blueprint graphs.
//
// FIX #3: ref теперь различает цикл (back-edge, bIsCycleRef) и merge-точку
// (bIsMergeRef). bIsReference сохраняется как обобщённый маркер для совместимости.
//
// FIX encoding: файл пересохранён в UTF-8 — комментарии были в Windows-1251
// и в некоторых редакторах превращались в «кракозябры».

#include "Collector/FExecFlowAnalyzer.h"

#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_Knot.h"

namespace
{
    FString GetNodeId(const UEdGraphNode* Node)
    {
        if (!Node) return TEXT("null");
        return Node->NodeGuid.IsValid() ? Node->NodeGuid.ToString() : FString::Printf(TEXT("Node_%p"), Node);
    }
}

void FExecFlowAnalyzer::Analyze(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot)
{
    if (!Blueprint) return;

    TArray<UEdGraph*> AllGraphs;
    AllGraphs.Append(Blueprint->UbergraphPages);
    AllGraphs.Append(Blueprint->FunctionGraphs);
    AllGraphs.Append(Blueprint->MacroGraphs);

    // Примечание: BoundGraph'и Composite-нод в этот список не входят —
    // их экспортирует FBPGraphCollector как отдельные графы с типом "Composite".
    // Exec Flow через коллапс-ноду представляется самой нодой Composite.

    for (UEdGraph* Graph : AllGraphs)
    {
        if (!Graph) continue;

        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (!Node) continue;

            // Точки входа: Event / FunctionEntry. Tunnel/Macro/Math — НЕ entry.
            const bool bIsEntry =
                Node->IsA<UK2Node_Event>() ||
                Node->IsA<UK2Node_FunctionEntry>();

            if (!bIsEntry) continue;

            UEdGraphPin* ExecOutPin = GetFirstExecOutputPin(Node);
            if (!ExecOutPin || ExecOutPin->LinkedTo.Num() == 0) continue;

            FBPReaderExecFlow NewFlow;
            NewFlow.StartNodeId = GetNodeId(Node);
            NewFlow.FlowName = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();

            // Entry-нода кладётся в PathNodes, чтобы поймать цикл «назад ко входу».
            TSet<UEdGraphNode*> PathNodes;
            PathNodes.Add(Node);

            TSet<UEdGraphNode*> ExpandedNodes;

            TArray<UEdGraphPin*> FirstTargets;
            TSet<UEdGraphPin*> Visited;
            ResolveLinkedPins(ExecOutPin, FirstTargets, Visited);

            for (UEdGraphPin* TargetInPin : FirstTargets)
            {
                if (!TargetInPin) continue;
                UEdGraphNode* TargetNode = TargetInPin->GetOwningNode();
                if (!TargetNode) continue;

                FBPReaderExecStep Root;
                TraverseStep(ExecOutPin, TargetNode, ExpandedNodes, PathNodes, Root);
                NewFlow.Steps.Add(MoveTemp(Root));
            }

            if (NewFlow.Steps.Num() > 0)
            {
                OutSnapshot.ExecFlows.Add(MoveTemp(NewFlow));
            }
        }
    }
}

void FExecFlowAnalyzer::TraverseStep(
    UEdGraphPin* InPinFromParent,
    UEdGraphNode* Node,
    TSet<UEdGraphNode*>& ExpandedNodes,
    TSet<UEdGraphNode*>& PathNodes,
    FBPReaderExecStep& OutStep)
{
    if (!Node) return;

    OutStep.NodeId = GetNodeId(Node);
    OutStep.NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
    OutStep.NodeClass = Node->GetClass()->GetName();
    OutStep.EntryPinName = InPinFromParent ? InPinFromParent->PinName.ToString() : FString();

    // 1) Цикл на текущем пути — back-edge.
    //    Нода уже лежит на пути от входа до сюда: это LOOP, а не merge.
    //    Смысл для читателя: «исполнение возвращается к этой ноде».
    if (PathNodes.Contains(Node))
    {
        OutStep.bIsReference = true;
        OutStep.bIsCycleRef = true;
        return;
    }

    // 2) Уже раскрыта в другой ветке — merge-точка.
    //    Полное поддерево уже выведено выше по файлу; повторный вывод был бы
    //    дубликатом. Смысл для читателя: «сюда сходится управление из другой
    //    ветки, детали выше».
    if (ExpandedNodes.Contains(Node))
    {
        OutStep.bIsReference = true;
        OutStep.bIsMergeRef = true;
        return;
    }

    ExpandedNodes.Add(Node);
    PathNodes.Add(Node);

    // Собираем список выходных exec-связей ноды, попутно разворачивая Knot'ы.
    struct FExecOut
    {
        UEdGraphPin* SourcePin = nullptr;
        TArray<UEdGraphPin*> Targets;
    };
    TArray<FExecOut> Outputs;

    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (!Pin) continue;
        if (Pin->Direction != EGPD_Output) continue;
        if (!IsExecPin(Pin)) continue;

        TArray<UEdGraphPin*> Resolved;
        TSet<UEdGraphPin*> Visited;
        ResolveLinkedPins(Pin, Resolved, Visited);

        if (Resolved.Num() > 0)
        {
            FExecOut Out;
            Out.SourcePin = Pin;
            Out.Targets = MoveTemp(Resolved);
            Outputs.Add(MoveTemp(Out));
        }
    }

    for (const FExecOut& Out : Outputs)
    {
        for (UEdGraphPin* TargetInPin : Out.Targets)
        {
            if (!TargetInPin) continue;
            UEdGraphNode* TargetNode = TargetInPin->GetOwningNode();
            if (!TargetNode) continue;

            FBPReaderExecStep Child;
            TraverseStep(Out.SourcePin, TargetNode, ExpandedNodes, PathNodes, Child);
            OutStep.Children.Add(MoveTemp(Child));
        }
    }

    PathNodes.Remove(Node);
    // ExpandedNodes НЕ удаляем — это гарантирует ref-маркер при повторном заходе
    // из другой ветки (merge), а не из цикла.
}

void FExecFlowAnalyzer::ResolveLinkedPins(
    UEdGraphPin* Pin,
    TArray<UEdGraphPin*>& OutResolved,
    TSet<UEdGraphPin*>& Visited)
{
    if (!Pin || Visited.Contains(Pin)) return;
    Visited.Add(Pin);

    for (UEdGraphPin* Linked : Pin->LinkedTo)
    {
        if (!Linked) continue;
        UEdGraphNode* LinkedNode = Linked->GetOwningNode();
        if (!LinkedNode) continue;

        if (UK2Node_Knot* Knot = Cast<UK2Node_Knot>(LinkedNode))
        {
            // Разворачиваем все выходные exec-пины Knot'а
            for (UEdGraphPin* KnotPin : Knot->Pins)
            {
                if (!KnotPin) continue;
                if (KnotPin->Direction != EGPD_Output) continue;
                if (!IsExecPin(KnotPin)) continue;
                ResolveLinkedPins(KnotPin, OutResolved, Visited);
            }
        }
        else
        {
            OutResolved.Add(Linked);
        }
    }
}

UEdGraphPin* FExecFlowAnalyzer::GetFirstExecOutputPin(UEdGraphNode* Node)
{
    if (!Node) return nullptr;

    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin && Pin->Direction == EGPD_Output && IsExecPin(Pin))
        {
            return Pin;
        }
    }
    return nullptr;
}

bool FExecFlowAnalyzer::IsExecPin(UEdGraphPin* Pin)
{
    return Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec;
}
