#include "Collector/FBPGraphCollector.h"
#include "Utils/FBPReaderUtils.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_Tunnel.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Variable.h"
#include "K2Node_Knot.h"
#include "K2Node_Composite.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace
{
    void AddReturnValueUnique(TArray<FBPReaderGraphVariableInfo>& OutReturns, TSet<FString>& SeenKeys, FBPReaderGraphVariableInfo&& Info)
    {
        const FString Key = Info.Name + TEXT("|") + Info.Type;
        if (SeenKeys.Contains(Key)) return;
        SeenKeys.Add(Key);
        OutReturns.Add(MoveTemp(Info));
    }

    void FillContainerFlags(const FEdGraphPinType& Type, FBPReaderGraphVariableInfo& Out)
    {
        Out.bIsArray = Type.IsArray(); Out.bIsSet = Type.IsSet(); Out.bIsMap = Type.IsMap();
    }

    void CollectCompositeGraphs(UEdGraph* Graph, TArray<UEdGraph*>& OutGraphs, TSet<UEdGraph*>& Seen)
    {
        if (!Graph) return;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (UK2Node_Composite* Composite = Cast<UK2Node_Composite>(Node))
            {
                if (Composite->BoundGraph && !Seen.Contains(Composite->BoundGraph))
                {
                    Seen.Add(Composite->BoundGraph); OutGraphs.Add(Composite->BoundGraph);
                    CollectCompositeGraphs(Composite->BoundGraph, OutGraphs, Seen);
                }
            }
        }
    }

    void CollectEnumsFromSnapshot(FBPReaderSnapshot& OutSnapshot)
    {
        TSet<FString> EnumNames;
        auto ExtractFromTypeString = [&EnumNames](const FString& Type)
            {
                if (Type.IsEmpty()) return;
                int32 SearchStart = 0;
                while (true)
                {
                    const int32 Found = Type.Find(TEXT("enum<"), ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStart);
                    if (Found == INDEX_NONE) break;
                    const int32 StartName = Found + 5;
                    int32 Depth = 1, i = StartName;
                    while (i < Type.Len() && Depth > 0)
                    {
                        if (Type[i] == TEXT('<')) ++Depth;
                        else if (Type[i] == TEXT('>')) --Depth;
                        if (Depth == 0) break;
                        ++i;
                    }
                    if (i > StartName && i <= Type.Len()) EnumNames.Add(Type.Mid(StartName, i - StartName));
                    SearchStart = i + 1;
                }
            };

        for (const FBPReaderVariableInfo& Var : OutSnapshot.Variables) ExtractFromTypeString(Var.Type);
        for (const FBPReaderGraphInfo& Graph : OutSnapshot.Graphs)
        {
            for (const FBPReaderGraphVariableInfo& V : Graph.Parameters) ExtractFromTypeString(V.Type);
            for (const FBPReaderGraphVariableInfo& V : Graph.LocalVariables) ExtractFromTypeString(V.Type);
            for (const FBPReaderGraphVariableInfo& V : Graph.ReturnValues) ExtractFromTypeString(V.Type);
            for (const FBPReaderNodeInfo& Node : Graph.Nodes)
                for (const FBPReaderPinInfo& Pin : Node.Pins) ExtractFromTypeString(Pin.PinTypeDisplay);
        }

        if (EnumNames.Num() == 0) return;

        TMap<FString, const UEnum*> FoundEnums;
        for (TObjectIterator<UEnum> It; It; ++It)
        {
            if (const UEnum* E = *It)
            {
                const FString Name = E->GetName();
                if (EnumNames.Contains(Name) && !FoundEnums.Contains(Name)) FoundEnums.Add(Name, E);
            }
        }

        TArray<FString> SortedNames = EnumNames.Array(); SortedNames.Sort();
        for (const FString& Name : SortedNames)
        {
            const UEnum* const* Found = FoundEnums.Find(Name);
            if (!Found || !*Found) continue;

            FBPReaderEnumInfo Info; Info.Name = Name;
            const UEnum* Enum = *Found;
            for (int32 i = 0; i < Enum->NumEnums(); ++i)
            {
                const FString ShortName = Enum->GetNameStringByIndex(i);
                if (ShortName.EndsWith(TEXT("_MAX"))) continue;
                FBPReaderEnumValue Val; Val.EntryName = ShortName;
                Val.DisplayName = Enum->GetDisplayNameTextByIndex(i).ToString();
                if (Val.DisplayName.IsEmpty()) Val.DisplayName = ShortName;
                Info.Values.Add(MoveTemp(Val));
            }
            if (Info.Values.Num() > 0) OutSnapshot.Enums.Add(MoveTemp(Info));
        }
    }
}

bool FBPGraphCollector::Collect(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot)
{
    if (!Blueprint) return false;
    OutSnapshot.AssetPath = Blueprint->GetPathName();
    OutSnapshot.AssetName = Blueprint->GetName();
    OutSnapshot.ParentClassName = Blueprint->ParentClass ? Blueprint->ParentClass->GetName() : TEXT("None");
    OutSnapshot.GeneratedAtIso = FDateTime::UtcNow().ToIso8601();
    OutSnapshot.EngineVersion = FEngineVersion::Current().ToString();
    OutSnapshot.PluginVersion = TEXT("1.0.0");

    CollectVariables(Blueprint, OutSnapshot);

    TArray<UEdGraph*> AllGraphs;
    for (UEdGraph* G : Blueprint->UbergraphPages) if (G) AllGraphs.Add(G);
    for (UEdGraph* G : Blueprint->FunctionGraphs) if (G) AllGraphs.Add(G);
    for (UEdGraph* G : Blueprint->MacroGraphs) if (G) AllGraphs.Add(G);

    TArray<UEdGraph*> CompositeGraphs;
    TSet<UEdGraph*> SeenCompositeGraphs;
    for (UEdGraph* G : AllGraphs) CollectCompositeGraphs(G, CompositeGraphs, SeenCompositeGraphs);

    for (UEdGraph* G : AllGraphs) { FBPReaderGraphInfo Info; CollectGraph(G, Info); OutSnapshot.Graphs.Add(MoveTemp(Info)); }
    for (UEdGraph* G : CompositeGraphs) { FBPReaderGraphInfo Info; CollectGraph(G, Info); OutSnapshot.Graphs.Add(MoveTemp(Info)); }

    CollectEnumsFromSnapshot(OutSnapshot);
    return true;
}

void FBPGraphCollector::CollectVariables(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot)
{
    for (const FBPVariableDescription& Var : Blueprint->NewVariables)
    {
        FBPReaderVariableInfo Info;
        Info.Name = Var.VarName.ToString(); Info.FriendlyName = Var.FriendlyName;
        Info.DefaultValue = Var.DefaultValue; Info.Category = Var.Category.ToString();
        Info.Type = FBPReaderUtils::TypeToDisplay(Var.VarType);
        Info.bIsArray = Var.VarType.IsArray(); Info.bIsSet = Var.VarType.IsSet(); Info.bIsMap = Var.VarType.IsMap();
        Info.bInstanceEditable = (Var.PropertyFlags & CPF_Edit) != 0;
        Info.bBlueprintReadOnly = (Var.PropertyFlags & CPF_BlueprintReadOnly) != 0;
        Info.bExposeOnSpawn = (Var.PropertyFlags & CPF_ExposeOnSpawn) != 0;
        Info.bPrivate = (Var.PropertyFlags & CPF_Protected) != 0;
        Info.bReplicated = (Var.PropertyFlags & CPF_Net) != 0;
        OutSnapshot.Variables.Add(MoveTemp(Info));
    }
}

void FBPGraphCollector::CollectGraph(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo)
{
    if (!Graph) return;
    OutGraphInfo.GraphId = Graph->GetName();
    OutGraphInfo.GraphGuid = Graph->GraphGuid.IsValid() ? Graph->GraphGuid.ToString() : TEXT("");
    OutGraphInfo.GraphName = Graph->GetName();
    OutGraphInfo.GraphClass = Graph->GetClass()->GetName();

    if (Graph->GetOuter() && Graph->GetOuter()->IsA<UK2Node_Composite>()) OutGraphInfo.GraphType = TEXT("Composite");
    else if (UBlueprint* OuterBP = Cast<UBlueprint>(Graph->GetOuter()))
    {
        if (OuterBP->UbergraphPages.Contains(Graph)) OutGraphInfo.GraphType = TEXT("Ubergraph");
        else if (OuterBP->FunctionGraphs.Contains(Graph)) OutGraphInfo.GraphType = TEXT("Function");
        else if (OuterBP->MacroGraphs.Contains(Graph)) OutGraphInfo.GraphType = TEXT("Macro");
    }
    if (OutGraphInfo.GraphType.IsEmpty()) OutGraphInfo.GraphType = TEXT("Unknown");

    CollectGraphVariables(Graph, OutGraphInfo);

    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (!Node || Node->IsA<UK2Node_Knot>() || FBPReaderUtils::IsServiceNode(Node)) continue;
        FBPReaderNodeInfo NodeInfo; CollectNode(Node, NodeInfo);
        OutGraphInfo.Nodes.Add(MoveTemp(NodeInfo));
    }

    BuildPureDataFlow(Graph, OutGraphInfo);
}

void FBPGraphCollector::CollectGraphVariables(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo)
{
    if (!Graph) return;
    TSet<FString> SeenReturnKeys;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (!Node || FBPReaderUtils::IsServiceNode(Node)) continue;

        if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            for (UEdGraphPin* Pin : Entry->Pins)
            {
                if (!Pin || Pin->Direction != EGPD_Output || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                FBPReaderGraphVariableInfo Info;
                Info.Name = Pin->PinName.ToString(); Info.Type = FBPReaderUtils::TypeToDisplay(Pin->PinType);
                FillContainerFlags(Pin->PinType, Info); OutGraphInfo.Parameters.Add(MoveTemp(Info));
            }
            for (const FBPVariableDescription& Var : Entry->LocalVariables)
            {
                FBPReaderGraphVariableInfo Info;
                Info.Name = Var.VarName.ToString(); Info.Type = FBPReaderUtils::TypeToDisplay(Var.VarType);
                Info.DefaultValue = Var.DefaultValue; Info.Category = Var.Category.ToString();
                FillContainerFlags(Var.VarType, Info); OutGraphInfo.LocalVariables.Add(MoveTemp(Info));
            }
        }
        else if (UK2Node_FunctionResult* Result = Cast<UK2Node_FunctionResult>(Node))
        {
            for (UEdGraphPin* Pin : Result->Pins)
            {
                if (!Pin || Pin->Direction != EGPD_Input || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                FBPReaderGraphVariableInfo Info;
                Info.Name = Pin->PinName.ToString(); Info.Type = FBPReaderUtils::TypeToDisplay(Pin->PinType);
                FillContainerFlags(Pin->PinType, Info); AddReturnValueUnique(OutGraphInfo.ReturnValues, SeenReturnKeys, MoveTemp(Info));
            }
        }
        else if (UK2Node_Tunnel* Tunnel = Cast<UK2Node_Tunnel>(Node))
        {
            if (!Tunnel->bCanHaveInputs && Tunnel->bCanHaveOutputs)
            {
                for (UEdGraphPin* Pin : Tunnel->Pins)
                {
                    if (!Pin || Pin->Direction != EGPD_Output || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                    FBPReaderGraphVariableInfo Info;
                    Info.Name = Pin->PinName.ToString(); Info.Type = FBPReaderUtils::TypeToDisplay(Pin->PinType);
                    FillContainerFlags(Pin->PinType, Info); OutGraphInfo.Parameters.Add(MoveTemp(Info));
                }
            }
            else if (Tunnel->bCanHaveInputs && !Tunnel->bCanHaveOutputs)
            {
                for (UEdGraphPin* Pin : Tunnel->Pins)
                {
                    if (!Pin || Pin->Direction != EGPD_Input || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                    FBPReaderGraphVariableInfo Info;
                    Info.Name = Pin->PinName.ToString(); Info.Type = FBPReaderUtils::TypeToDisplay(Pin->PinType);
                    FillContainerFlags(Pin->PinType, Info); AddReturnValueUnique(OutGraphInfo.ReturnValues, SeenReturnKeys, MoveTemp(Info));
                }
            }
        }
    }
}

void FBPGraphCollector::BuildPureDataFlow(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo)
{
    if (!Graph) return;
    TArray<UEdGraphNode*> EntryNodes;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (!Node) continue;
        if (UK2Node_Tunnel* Tunnel = Cast<UK2Node_Tunnel>(Node))
        {
            bool bHasOut = false, bHasIn = false;
            for (UEdGraphPin* Pin : Tunnel->Pins)
            {
                if (!Pin || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                if (Pin->Direction == EGPD_Output && Pin->LinkedTo.Num() > 0) bHasOut = true;
                if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() > 0) bHasIn = true;
            }
            if (bHasOut && !bHasIn) EntryNodes.Add(Tunnel);
        }
        else if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            bool bHasExecOut = false;
            for (UEdGraphPin* Pin : Entry->Pins)
            {
                if (Pin && Pin->Direction == EGPD_Output && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec && Pin->LinkedTo.Num() > 0) { bHasExecOut = true; break; }
            }
            if (!bHasExecOut) EntryNodes.Add(Entry);
        }
    }

    if (EntryNodes.Num() == 0) return;
    TSet<UEdGraphNode*> ExpandedNodes, PathNodes;

    for (UEdGraphNode* EntryNode : EntryNodes)
    {
        for (UEdGraphPin* OutPin : EntryNode->Pins)
        {
            if (!OutPin || OutPin->Direction != EGPD_Output || OutPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec || OutPin->LinkedTo.Num() == 0) continue;
            TArray<UEdGraphPin*> Resolved; TSet<UEdGraphPin*> Visited;
            FBPReaderUtils::ResolveLinkedPins(OutPin, Resolved, Visited);

            for (UEdGraphPin* TargetInPin : Resolved)
            {
                UEdGraphNode* TargetNode = TargetInPin ? TargetInPin->GetOwningNode() : nullptr;
                if (!TargetNode || TargetNode->IsA<UK2Node_Knot>()) continue;
                FBPReaderExecStep Root;
                TraversePureDataFlow(OutPin, TargetNode, ExpandedNodes, PathNodes, Root);
                if (!Root.NodeId.IsEmpty()) OutGraphInfo.PureDataFlowRoots.Add(MoveTemp(Root));
            }
        }
    }
}

void FBPGraphCollector::TraversePureDataFlow(UEdGraphPin* InPinFromParent, UEdGraphNode* Node, TSet<UEdGraphNode*>& ExpandedNodes, TSet<UEdGraphNode*>& PathNodes, FBPReaderExecStep& OutStep)
{
    if (!Node || Node->IsA<UK2Node_Knot>()) return;

    // P1 FIX: Пропускаем служебные ноды
    if (FBPReaderUtils::IsServiceNode(Node))
    {
        for (UEdGraphPin* OutPin : Node->Pins)
        {
            if (!OutPin || OutPin->Direction != EGPD_Output || OutPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
            TArray<UEdGraphPin*> Resolved; TSet<UEdGraphPin*> Visited;
            FBPReaderUtils::ResolveLinkedPins(OutPin, Resolved, Visited);
            for (UEdGraphPin* TargetInPin : Resolved)
            {
                if (TargetInPin && TargetInPin->GetOwningNode())
                {
                    TraversePureDataFlow(OutPin, TargetInPin->GetOwningNode(), ExpandedNodes, PathNodes, OutStep);
                    return;
                }
            }
        }
        return;
    }

    OutStep.NodeId = GenerateNodeId(Node);
    OutStep.NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
    OutStep.NodeClass = Node->GetClass()->GetName();
    OutStep.EntryPinName = InPinFromParent ? InPinFromParent->PinName.ToString() : FString();

    if (FBPReaderUtils::HasAnyExecPin(Node) && !Node->IsA<UK2Node_FunctionResult>())
    {
        OutStep.bIsExecTerminal = true; return;
    }

    if (PathNodes.Contains(Node)) { OutStep.bIsReference = true; OutStep.bIsCycleRef = true; return; }
    if (ExpandedNodes.Contains(Node)) { OutStep.bIsReference = true; OutStep.bIsMergeRef = true; return; }

    ExpandedNodes.Add(Node); PathNodes.Add(Node);

    for (UEdGraphPin* OutPin : Node->Pins)
    {
        if (!OutPin || OutPin->Direction != EGPD_Output || OutPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec || OutPin->LinkedTo.Num() == 0) continue;
        TArray<UEdGraphPin*> Resolved; TSet<UEdGraphPin*> Visited;
        FBPReaderUtils::ResolveLinkedPins(OutPin, Resolved, Visited);

        for (UEdGraphPin* TargetInPin : Resolved)
        {
            UEdGraphNode* TargetNode = TargetInPin ? TargetInPin->GetOwningNode() : nullptr;
            if (!TargetNode) continue;
            FBPReaderExecStep Child;
            TraversePureDataFlow(OutPin, TargetNode, ExpandedNodes, PathNodes, Child);
            if (!Child.NodeId.IsEmpty()) OutStep.Children.Add(MoveTemp(Child));
        }
    }
    PathNodes.Remove(Node);
}

void FBPGraphCollector::CollectNode(UEdGraphNode* Node, FBPReaderNodeInfo& OutNodeInfo)
{
    if (!Node) return;
    OutNodeInfo.NodeId = GenerateNodeId(Node);
    OutNodeInfo.NodeGuid = Node->NodeGuid.IsValid() ? Node->NodeGuid.ToString() : TEXT("");
    OutNodeInfo.NodeClass = Node->GetClass()->GetName();
    OutNodeInfo.NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
    OutNodeInfo.NodeComment = Node->NodeComment;
    OutNodeInfo.NodePosX = Node->NodePosX; OutNodeInfo.NodePosY = Node->NodePosY;
    OutNodeInfo.NodeWidth = Node->NodeWidth; OutNodeInfo.NodeHeight = Node->NodeHeight;
    OutNodeInfo.bIsEntryPoint = Node->IsA<UK2Node_Event>() || Node->IsA<UK2Node_FunctionEntry>();
    OutNodeInfo.bIsDisabled = Node->IsNodeEnabled() == false;

    if (UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node))
    {
        OutNodeInfo.FunctionReference = CallNode->FunctionReference.GetMemberName().ToString();
        OutNodeInfo.bIsPure = CallNode->IsNodePure();
        OutNodeInfo.bIsLatent = CallNode->IsLatentFunction();
    }
    else if (UK2Node_Event* EventNode = Cast<UK2Node_Event>(Node)) OutNodeInfo.EventReference = EventNode->GetFunctionName().ToString();
    else if (UK2Node_Variable* VarNode = Cast<UK2Node_Variable>(Node)) OutNodeInfo.VariableReference = VarNode->GetVarName().ToString();

    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin) { FBPReaderPinInfo PinInfo; CollectPin(Pin, Node, PinInfo); OutNodeInfo.Pins.Add(MoveTemp(PinInfo)); }
    }
}

void FBPGraphCollector::CollectPin(UEdGraphPin* Pin, UEdGraphNode* OwnerNode, FBPReaderPinInfo& OutPinInfo)
{
    if (!Pin || !OwnerNode) return;
    OutPinInfo.PinId = GeneratePinId(Pin);
    OutPinInfo.PinName = FBPReaderUtils::TrimPinGuidSuffix(Pin->PinName.ToString());
    OutPinInfo.PinFriendlyName = Pin->PinFriendlyName.ToString();
    OutPinInfo.Direction = (Pin->Direction == EGPD_Input) ? EBPReaderPinDirection::Input : EBPReaderPinDirection::Output;

    if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) OutPinInfo.Kind = EBPReaderPinKind::Exec;
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Delegate) OutPinInfo.Kind = EBPReaderPinKind::Delegate;
    else OutPinInfo.Kind = EBPReaderPinKind::Data;

    OutPinInfo.PinTypeCategory = Pin->PinType.PinCategory.ToString();
    OutPinInfo.PinTypeSubCategory = Pin->PinType.PinSubCategory.ToString();
    OutPinInfo.PinTypeObjectName = Pin->PinType.PinSubCategoryObject.IsValid() ? Pin->PinType.PinSubCategoryObject->GetName() : TEXT("");
    OutPinInfo.PinTypeDisplay = FBPReaderUtils::TypeToDisplay(Pin->PinType);
    OutPinInfo.bIsArray = Pin->PinType.IsArray(); OutPinInfo.bIsSet = Pin->PinType.IsSet(); OutPinInfo.bIsMap = Pin->PinType.IsMap();
    OutPinInfo.bIsReference = Pin->PinType.bIsReference; OutPinInfo.bIsConst = Pin->PinType.bIsConst;
    OutPinInfo.bIsHidden = Pin->bHidden; OutPinInfo.bIsLinked = Pin->LinkedTo.Num() > 0;

    if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0) ExtractLiteral(Pin, OutPinInfo.Literal);
    else { OutPinInfo.Literal.Kind = EBPReaderLiteralKind::None; OutPinInfo.Literal.RawDisplayString.Empty(); }

    if (Pin->Direction == EGPD_Output)
    {
        TArray<UEdGraphPin*> ResolvedPins; TSet<UEdGraphPin*> Visited;
        FBPReaderUtils::ResolveLinkedPins(Pin, ResolvedPins, Visited);

        for (UEdGraphPin* LinkedPin : ResolvedPins)
        {
            if (!LinkedPin || !LinkedPin->GetOwningNode()) continue;
            FBPReaderPinRef PinRef;
            PinRef.NodeId = GenerateNodeId(LinkedPin->GetOwningNode());
            PinRef.NodeTitle = LinkedPin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString();
            PinRef.PinId = GeneratePinId(LinkedPin);
            PinRef.PinName = FBPReaderUtils::TrimPinGuidSuffix(LinkedPin->PinName.ToString());
            OutPinInfo.LinkedTo.Add(MoveTemp(PinRef));
        }
    }
}

void FBPGraphCollector::ExtractLiteral(UEdGraphPin* Pin, FBPReaderLiteral& OutLiteral)
{
    if (!Pin) return;
    OutLiteral.RawDisplayString = Pin->DefaultValue;
    if (Pin->DefaultObject) OutLiteral.RawDisplayString = Pin->DefaultObject->GetPathName();
    if (OutLiteral.RawDisplayString.IsEmpty()) { OutLiteral.Kind = EBPReaderLiteralKind::None; return; }

    if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean) { OutLiteral.Kind = EBPReaderLiteralKind::Bool; OutLiteral.bBoolValue = Pin->DefaultValue.ToBool(); }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int) { OutLiteral.Kind = EBPReaderLiteralKind::Int; OutLiteral.IntValue = FCString::Atoi64(*Pin->DefaultValue); }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Real) { OutLiteral.Kind = EBPReaderLiteralKind::Float; OutLiteral.FloatValue = FCString::Atod(*Pin->DefaultValue); }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_String) { OutLiteral.Kind = EBPReaderLiteralKind::String; OutLiteral.StringValue = Pin->DefaultValue; }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Object || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Class)
    {
        OutLiteral.Kind = EBPReaderLiteralKind::Object;
        OutLiteral.TypeName = Pin->PinType.PinSubCategoryObject.IsValid() ? Pin->PinType.PinSubCategoryObject->GetName() : TEXT("");
    }
    else OutLiteral.Kind = EBPReaderLiteralKind::Other;
}

FString FBPGraphCollector::GenerateNodeId(const UEdGraphNode* Node) { return !Node ? TEXT("null") : (Node->NodeGuid.IsValid() ? Node->NodeGuid.ToString() : FString::Printf(TEXT("Node_%p"), Node)); }
FString FBPGraphCollector::GeneratePinId(const UEdGraphPin* Pin) { return !Pin ? TEXT("null") : (Pin->PinId.IsValid() ? Pin->PinId.ToString() : FString::Printf(TEXT("Pin_%p"), Pin)); }