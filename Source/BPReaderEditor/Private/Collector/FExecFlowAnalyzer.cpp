#include "Collector/FExecFlowAnalyzer.h"
#include "Utils/FBPReaderUtils.h"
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

    for (UEdGraph* Graph : AllGraphs)
    {
        if (!Graph) continue;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (!Node || (!Node->IsA<UK2Node_Event>() && !Node->IsA<UK2Node_FunctionEntry>())) continue;

            UEdGraphPin* ExecOutPin = GetFirstExecOutputPin(Node);
            if (!ExecOutPin || ExecOutPin->LinkedTo.Num() == 0) continue;

            FBPReaderExecFlow NewFlow;
            NewFlow.StartNodeId = GetNodeId(Node);
            NewFlow.FlowName = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();

            TSet<UEdGraphNode*> PathNodes; PathNodes.Add(Node);
            TSet<UEdGraphNode*> ExpandedNodes;
            TArray<UEdGraphPin*> FirstTargets;
            TSet<UEdGraphPin*> Visited;

            FBPReaderUtils::ResolveLinkedPins(ExecOutPin, FirstTargets, Visited);

            for (UEdGraphPin* TargetInPin : FirstTargets)
            {
                if (TargetInPin && TargetInPin->GetOwningNode())
                {
                    FBPReaderExecStep Root;
                    TraverseStep(ExecOutPin, TargetInPin->GetOwningNode(), ExpandedNodes, PathNodes, Root);
                    if (!Root.NodeId.IsEmpty()) NewFlow.Steps.Add(MoveTemp(Root));
                }
            }

            if (NewFlow.Steps.Num() > 0) OutSnapshot.ExecFlows.Add(MoveTemp(NewFlow));
        }
    }
}

void FExecFlowAnalyzer::TraverseStep(UEdGraphPin* InPinFromParent, UEdGraphNode* Node, TSet<UEdGraphNode*>& ExpandedNodes, TSet<UEdGraphNode*>& PathNodes, FBPReaderExecStep& OutStep)
{
    if (!Node) return;

    // P1 FIX: Пропускаем служебные ноды (комментарии, выключенные, латентные), проходя сквозь них
    if (FBPReaderUtils::IsServiceNode(Node))
    {
        UEdGraphPin* ExecOut = GetFirstExecOutputPin(Node);
        if (ExecOut)
        {
            TArray<UEdGraphPin*> Resolved;
            TSet<UEdGraphPin*> Visited;
            FBPReaderUtils::ResolveLinkedPins(ExecOut, Resolved, Visited);
            for (UEdGraphPin* TargetInPin : Resolved)
            {
                if (TargetInPin && TargetInPin->GetOwningNode())
                {
                    TraverseStep(ExecOut, TargetInPin->GetOwningNode(), ExpandedNodes, PathNodes, OutStep);
                    return;
                }
            }
        }
        return;
    }

    OutStep.NodeId = GetNodeId(Node);
    OutStep.NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
    OutStep.NodeClass = Node->GetClass()->GetName();
    OutStep.EntryPinName = InPinFromParent ? InPinFromParent->PinName.ToString() : FString();

    if (PathNodes.Contains(Node))
    {
        OutStep.bIsReference = true; OutStep.bIsCycleRef = true; return;
    }
    if (ExpandedNodes.Contains(Node))
    {
        OutStep.bIsReference = true; OutStep.bIsMergeRef = true; return;
    }

    ExpandedNodes.Add(Node);
    PathNodes.Add(Node);

    for (UEdGraphPin* OutPin : Node->Pins)
    {
        if (!OutPin || OutPin->Direction != EGPD_Output || !IsExecPin(OutPin) || OutPin->LinkedTo.Num() == 0) continue;

        TArray<UEdGraphPin*> Resolved;
        TSet<UEdGraphPin*> Visited;
        FBPReaderUtils::ResolveLinkedPins(OutPin, Resolved, Visited);

        for (UEdGraphPin* TargetInPin : Resolved)
        {
            if (!TargetInPin) continue;
            UEdGraphNode* TargetNode = TargetInPin->GetOwningNode();
            if (!TargetNode) continue;

            FBPReaderExecStep Child;
            TraverseStep(OutPin, TargetNode, ExpandedNodes, PathNodes, Child);
            if (!Child.NodeId.IsEmpty()) OutStep.Children.Add(MoveTemp(Child));
        }
    }
    PathNodes.Remove(Node);
}

UEdGraphPin* FExecFlowAnalyzer::GetFirstExecOutputPin(UEdGraphNode* Node)
{
    if (!Node) return nullptr;
    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin && Pin->Direction == EGPD_Output && IsExecPin(Pin)) return Pin;
    }
    return nullptr;
}

bool FExecFlowAnalyzer::IsExecPin(UEdGraphPin* Pin)
{
    return Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec;
}