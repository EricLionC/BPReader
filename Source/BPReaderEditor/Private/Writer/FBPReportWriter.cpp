#include "Writer/FBPReportWriter.h"
#include "Utils/FBPReaderUtils.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

namespace
{
    TSharedPtr<FJsonValue> StepToJson(const FBPReaderExecStep& Step)
    {
        TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
        Obj->SetStringField(TEXT("NodeId"), Step.NodeId);
        Obj->SetStringField(TEXT("NodeTitle"), Step.NodeTitle);
        Obj->SetStringField(TEXT("NodeClass"), Step.NodeClass);
        Obj->SetStringField(TEXT("EntryPinName"), Step.EntryPinName);

        if (Step.bIsReference)
        {
            Obj->SetBoolField(TEXT("bIsReference"), true);
            if (Step.bIsCycleRef) Obj->SetBoolField(TEXT("bIsCycleRef"), true);
            if (Step.bIsMergeRef) Obj->SetBoolField(TEXT("bIsMergeRef"), true);
        }
        else if (Step.bIsExecTerminal) Obj->SetBoolField(TEXT("bIsExecTerminal"), true);
        else if (Step.Children.Num() > 0)
        {
            TArray<TSharedPtr<FJsonValue>> ChildrenJson;
            for (const FBPReaderExecStep& Child : Step.Children) ChildrenJson.Add(StepToJson(Child));
            Obj->SetArrayField(TEXT("Children"), ChildrenJson);
        }
        return MakeShared<FJsonValueObject>(Obj);
    }

    void RenderStepTree(FString& Out, const FBPReaderExecStep& Step, int32 Depth, bool bShowPinName)
    {
        const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));
        FString PinStr = (bShowPinName && !Step.EntryPinName.IsEmpty()) ? FString::Printf(TEXT("[%s] "), *Step.EntryPinName) : TEXT("");

        FString RefMark;
        if (Step.bIsCycleRef) RefMark = TEXT(" *(cycle)*");
        else if (Step.bIsMergeRef) RefMark = TEXT(" *(ref)*");
        else if (Step.bIsReference) RefMark = TEXT(" *(ref)*");
        else if (Step.bIsExecTerminal) RefMark = (Step.NodeClass == TEXT("K2Node_Tunnel")) ? TEXT(" *(tunnel)*") : TEXT(" *(exec)*");

        Out += FString::Printf(TEXT("%s- %s%s [%s]%s\n"), *Indent, *PinStr, *Step.NodeTitle, *Step.NodeId.Left(8), *RefMark);

        const bool bChildShowPins = Step.Children.Num() > 1;
        for (const FBPReaderExecStep& Child : Step.Children) RenderStepTree(Out, Child, Depth + 1, bChildShowPins);
    }

    void RenderSignature(FString& Out, const FBPReaderGraphInfo& Graph)
    {
        if (Graph.Parameters.Num() == 0 && Graph.ReturnValues.Num() == 0 && Graph.LocalVariables.Num() == 0) return;
        Out += TEXT("**Signature:**\n");

        auto RenderList = [&Out](const TCHAR* Label, const TArray<FBPReaderGraphVariableInfo>& Vars)
            {
                if (Vars.Num() == 0) return;
                TArray<FString> Items;
                for (const FBPReaderGraphVariableInfo& V : Vars) Items.Add(FString::Printf(TEXT("%s (%s)"), *V.Name, *FBPReaderUtils::CompactType(V.Type)));
                Out += FString::Printf(TEXT("- %s: %s\n"), Label, *FString::Join(Items, TEXT(", ")));
            };

        RenderList(TEXT("params"), Graph.Parameters);
        RenderList(TEXT("returns"), Graph.ReturnValues);
        RenderList(TEXT("locals"), Graph.LocalVariables);
        Out += TEXT("\n");
    }

    void AppendGraphLegend(FString& Out)
    {
        Out += TEXT("_Legend: types are compact — `Actor` = object<Actor>, `Vector` = struct<Vector>, `eTeams` = enum<eTeams>, `class<T>` kept as is; `T[]` = array<T>, `T{}` = set<T>, `map<K,V>` = map<K,V>; `int` = Integer, `double` = Float (double-precision), `float` = Float (single-precision), `bool` = Boolean. Links use ShortId only: `Target@ShortId.Pin` — ShortId matches `[ShortId]` in node headers of this file. Trivial engine defaults (0 / 0.0 / false) on input pins are omitted._\n\n");
        Out += TEXT("_Pure Data Flow marks: `*(exec)*` — impure node (value consumer, not expanded); `*(tunnel)*` — out-tunnel (value returns to caller)._\n\n");
    }

    void AppendSplitLegend(FString& Out, const FString& AssetName)
    {
        Out += TEXT("_Split export: each graph has its own file in `") + AssetName + TEXT("/`. Links use ShortId only; ShortIds are (almost) unique per asset — to locate the graph containing a ShortId, use the node lists in the index file. Cross-graph links (e.g. to a Composite interface pin) point to nodes in another graph file._\n\n");
    }

    FString MakeBlueprintHeader(const FBPReaderSnapshot& Snapshot)
    {
        FString Header = FString::Printf(TEXT("# Blueprint: %s"), *Snapshot.AssetName);
        if (!Snapshot.ParentClassName.IsEmpty() && Snapshot.ParentClassName != TEXT("None")) Header += FString::Printf(TEXT(" (%s)"), *Snapshot.ParentClassName);
        return Header + TEXT("\n\n");
    }

    void RenderEnumsTable(FString& Out, const FBPReaderSnapshot& Snapshot)
    {
        if (Snapshot.Enums.Num() == 0) return;
        Out += TEXT("## Enums\n\n");
        for (const FBPReaderEnumInfo& E : Snapshot.Enums)
        {
            if (E.Values.Num() == 0) continue;
            TArray<FString> RealItems; int32 PlaceholderCount = 0;

            for (const FBPReaderEnumValue& V : E.Values)
            {
                if (FBPReaderUtils::IsEnumPlaceholder(V)) { ++PlaceholderCount; continue; }
                if (V.DisplayName == V.EntryName || V.DisplayName.IsEmpty()) RealItems.Add(V.EntryName);
                else RealItems.Add(FString::Printf(TEXT("%s (%s)"), *V.DisplayName, *V.EntryName));
            }

            if (RealItems.Num() == 0 && PlaceholderCount == 0) continue;
            FString Line = FString::Printf(TEXT("- `%s`: %s"), *E.Name, *FString::Join(RealItems, TEXT(", ")));
            if (PlaceholderCount > 5) Line += FString::Printf(TEXT(" [+%d default value(s) omitted]"), PlaceholderCount);
            Out += Line + TEXT("\n");
        }
        Out += TEXT("\n");
    }

    void RenderVariablesTable(FString& Out, const FBPReaderSnapshot& Snapshot)
    {
        Out += TEXT("## Variables\n\n");
        if (Snapshot.Variables.Num() == 0) { Out += TEXT("_(none)_\n\n"); return; }

        Out += TEXT("| Name | Type | Default | Category | Flags |\n|------|------|---------|----------|-------|\n");
        for (const FBPReaderVariableInfo& Var : Snapshot.Variables)
        {
            const FString DisplayName = (Var.FriendlyName.IsEmpty() || Var.FriendlyName == Var.Name) ? Var.Name : FString::Printf(TEXT("%s (%s)"), *Var.FriendlyName, *Var.Name);
            const FString DefaultStr = Var.DefaultValue.IsEmpty() ? TEXT("—") : Var.DefaultValue;
            const FString CatStr = Var.Category.IsEmpty() ? TEXT("Default") : Var.Category;
            const FString FlagsStr = Var.GetFlagsString().IsEmpty() ? TEXT("—") : Var.GetFlagsString();

            Out += FString::Printf(TEXT("| %s | `%s` | `%s` | %s | %s |\n"),
                *FBPReaderUtils::EscapeMdCell(DisplayName), *FBPReaderUtils::EscapeMdCell(FBPReaderUtils::CompactType(Var.Type)),
                *FBPReaderUtils::EscapeMdCell(DefaultStr), *FBPReaderUtils::EscapeMdCell(CatStr), *FBPReaderUtils::EscapeMdCell(FlagsStr));
        }
        Out += TEXT("\n");
    }

    void RenderGraphBody(FString& Out, const FBPReaderGraphInfo& Graph)
    {
        RenderSignature(Out, Graph);
        if (Graph.PureDataFlowRoots.Num() > 0)
        {
            Out += TEXT("**Pure Data Flow:**\n");
            for (const FBPReaderExecStep& Root : Graph.PureDataFlowRoots) RenderStepTree(Out, Root, 0, false);
            Out += TEXT("\n");
        }

        for (const FBPReaderNodeInfo& Node : Graph.Nodes)
        {
            const FString ShortId = Node.NodeId.Left(8);
            const FString CompactClass = FBPReaderUtils::CompactNodeClass(Node.NodeClass);
            const FString EntryMark = Node.bIsEntryPoint ? TEXT(" ★") : TEXT("");
            Out += FString::Printf(TEXT("#### **%s** [%s] (%s)%s\n"), *Node.NodeTitle, *ShortId, *CompactClass, *EntryMark);

            bool bHasPins = false;
            for (const FBPReaderPinInfo& Pin : Node.Pins)
            {
                if (Pin.bIsHidden) continue;
                bHasPins = true;
                const FString DirStr = (Pin.Direction == EBPReaderPinDirection::Input) ? TEXT("in") : TEXT("out");
                FString PinTypeStr = !Pin.PinTypeDisplay.IsEmpty() ? FBPReaderUtils::CompactType(Pin.PinTypeDisplay) : FBPReaderUtils::CompactType(Pin.PinTypeCategory);
                FString ValueStr = (Pin.Literal.IsSet() && !FBPReaderUtils::IsTrivialDefault(Pin)) ? FString::Printf(TEXT(" = %s"), *Pin.Literal.RawDisplayString) : TEXT("");

                FString LinkStr;
                if (Pin.LinkedTo.Num() > 0)
                {
                    TArray<FString> Links;
                    for (const FBPReaderPinRef& Ref : Pin.LinkedTo) Links.Add(FString::Printf(TEXT("%s.%s"), *Ref.NodeId.Left(8), *Ref.PinName));
                    LinkStr = FString::Printf(TEXT(" → %s"), *FString::Join(Links, TEXT(", ")));
                }
                Out += FString::Printf(TEXT("  - %s %s %s%s%s\n"), *DirStr, *PinTypeStr, *Pin.PinName, *ValueStr, *LinkStr);
            }
            if (!bHasPins) Out += TEXT("  - *(no visible pins)*\n");
            Out += TEXT("\n");
        }
    }
}

bool FBPReportWriter::WriteToJson(const FBPReaderSnapshot& Snapshot, const FString& OutputFilePath)
{
    TSharedRef<FJsonObject> RootObject = MakeShared<FJsonObject>();
    RootObject->SetStringField(TEXT("AssetName"), Snapshot.AssetName);
    if (!Snapshot.ParentClassName.IsEmpty() && Snapshot.ParentClassName != TEXT("None")) RootObject->SetStringField(TEXT("ParentClassName"), Snapshot.ParentClassName);

    RootObject->SetStringField(TEXT("FormatNote"), TEXT("Index-only JSON: variables, node lists (name/class/id), flow trees and enum values (entry/display name pairs) only. Pins, literals, links and defaults are in the .md export: a single file (Entire file) or per-graph files listed in the index .md (As parts). Type strings here are canonical (full), not compact."));

    // P2 #5 FIX: Автоматическая сериализация Enum'ов через FJsonObjectConverter
    if (Snapshot.Enums.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> EnumsArr;
        for (const FBPReaderEnumInfo& E : Snapshot.Enums)
            EnumsArr.Add(MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(E)));
        RootObject->SetArrayField(TEXT("Enums"), EnumsArr);
    }

    // P2 #5 FIX: Автоматическая сериализация переменных
    TArray<TSharedPtr<FJsonValue>> VarsArray;
    for (const FBPReaderVariableInfo& Var : Snapshot.Variables)
        VarsArray.Add(MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(Var)));
    RootObject->SetArrayField(TEXT("Variables"), VarsArray);

    TArray<TSharedPtr<FJsonValue>> GraphsArray;
    for (const FBPReaderGraphInfo& Graph : Snapshot.Graphs)
    {
        TSharedRef<FJsonObject> GraphObj = MakeShared<FJsonObject>();
        GraphObj->SetStringField(TEXT("GraphName"), Graph.GraphName);
        GraphObj->SetStringField(TEXT("GraphType"), Graph.GraphType);

        if (Graph.Parameters.Num() > 0) {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& V : Graph.Parameters) Arr.Add(MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(V)));
            GraphObj->SetArrayField(TEXT("Parameters"), Arr);
        }
        if (Graph.ReturnValues.Num() > 0) {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& V : Graph.ReturnValues) Arr.Add(MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(V)));
            GraphObj->SetArrayField(TEXT("ReturnValues"), Arr);
        }
        if (Graph.LocalVariables.Num() > 0) {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& V : Graph.LocalVariables) Arr.Add(MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(V)));
            GraphObj->SetArrayField(TEXT("LocalVariables"), Arr);
        }
        if (Graph.PureDataFlowRoots.Num() > 0) {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& Root : Graph.PureDataFlowRoots) Arr.Add(StepToJson(Root));
            GraphObj->SetArrayField(TEXT("PureDataFlow"), Arr);
        }

        TArray<TSharedPtr<FJsonValue>> NodesArray;
        for (const FBPReaderNodeInfo& Node : Graph.Nodes) {
            TSharedRef<FJsonObject> NodeObj = MakeShared<FJsonObject>();
            NodeObj->SetStringField(TEXT("NodeName"), Node.NodeTitle);
            NodeObj->SetStringField(TEXT("NodeClass"), Node.NodeClass);
            NodeObj->SetStringField(TEXT("NodeId"), Node.NodeId);
            NodesArray.Add(MakeShared<FJsonValueObject>(NodeObj));
        }
        GraphObj->SetArrayField(TEXT("Nodes"), NodesArray);
        GraphsArray.Add(MakeShared<FJsonValueObject>(GraphObj));
    }
    RootObject->SetArrayField(TEXT("Graphs"), GraphsArray);

    TArray<TSharedPtr<FJsonValue>> ExecArray;
    for (const FBPReaderExecFlow& Flow : Snapshot.ExecFlows)
    {
        TSharedRef<FJsonObject> FlowObj = MakeShared<FJsonObject>();
        FlowObj->SetStringField(TEXT("FlowName"), Flow.FlowName);
        FlowObj->SetStringField(TEXT("StartNodeId"), Flow.StartNodeId);
        TArray<TSharedPtr<FJsonValue>> StepsJson;
        for (const FBPReaderExecStep& Root : Flow.Steps) StepsJson.Add(StepToJson(Root));
        FlowObj->SetArrayField(TEXT("Steps"), StepsJson);
        ExecArray.Add(MakeShared<FJsonValueObject>(FlowObj));
    }
    RootObject->SetArrayField(TEXT("ExecFlows"), ExecArray);

    FString OutputString;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
    FJsonSerializer::Serialize(RootObject, Writer);
    return FBPReaderUtils::SaveText(OutputString, OutputFilePath);
}

bool FBPReportWriter::WriteToMarkdown(const FBPReaderSnapshot& Snapshot, const FString& OutputFilePath)
{
    FString Markdown = MakeBlueprintHeader(Snapshot);
    RenderEnumsTable(Markdown, Snapshot);
    RenderVariablesTable(Markdown, Snapshot);

    Markdown += TEXT("## Exec Flow\n\n");
    if (Snapshot.ExecFlows.Num() == 0) Markdown += TEXT("_(no exec flows detected)_\n\n");
    else
    {
        Markdown += TEXT("_Marks: `*(cycle)*` — back-edge (loop returns here); `*(ref)*` — merge (subtree expanded above)._\n\n");
        for (const FBPReaderExecFlow& Flow : Snapshot.ExecFlows)
        {
            Markdown += FString::Printf(TEXT("### Flow: %s\n\n"), *Flow.FlowName);
            for (const FBPReaderExecStep& Root : Flow.Steps) RenderStepTree(Markdown, Root, 0, false);
            Markdown += TEXT("\n");
        }
    }

    Markdown += TEXT("## Graphs\n\n");
    AppendGraphLegend(Markdown);

    for (const FBPReaderGraphInfo& Graph : Snapshot.Graphs)
    {
        const FString TypeSuffix = (Graph.GraphType == TEXT("Composite")) ? TEXT(" *(Composite)*") : FString();
        Markdown += FString::Printf(TEXT("### %s%s\n"), *Graph.GraphName, *TypeSuffix);
        RenderGraphBody(Markdown, Graph);
    }
    return FBPReaderUtils::SaveText(Markdown, OutputFilePath);
}

bool FBPReportWriter::WriteToMarkdownSplit(const FBPReaderSnapshot& Snapshot, const FString& IndexFilePath)
{
    const FString IndexDir = FPaths::GetPath(IndexFilePath);
    const FString GraphsDir = IndexDir / Snapshot.AssetName;

    TArray<FString> GraphFileNames;
    {
        TSet<FString> Taken;
        for (const FBPReaderGraphInfo& Graph : Snapshot.Graphs)
        {
            const FString Base = FBPReaderUtils::CompactNodeClass(Graph.GraphName); // Используем утилиту
            FString Candidate = Base + TEXT(".md");
            int32 Suffix = 2;
            while (Taken.Contains(Candidate)) Candidate = FString::Printf(TEXT("%s_%d.md"), *Base, Suffix++);
            Taken.Add(Candidate);
            GraphFileNames.Add(Candidate);
        }
    }

    FString Index = MakeBlueprintHeader(Snapshot);
    Index += TEXT("This is the INDEX of a split export. Full pin/link details for each graph live in `") + Snapshot.AssetName + TEXT("/<GraphFile>.md`. Read this index first, then pull only the graph files you need.\n\n");
    RenderEnumsTable(Index, Snapshot);
    RenderVariablesTable(Index, Snapshot);

    Index += TEXT("## Exec Flow\n\n");
    if (Snapshot.ExecFlows.Num() == 0) Index += TEXT("_(no exec flows detected)_\n\n");
    else
    {
        Index += TEXT("_Marks: `*(cycle)*` — back-edge (loop returns here); `*(ref)*` — merge (subtree expanded above)._\n\n");
        for (const FBPReaderExecFlow& Flow : Snapshot.ExecFlows)
        {
            Index += FString::Printf(TEXT("### Flow: %s\n\n"), *Flow.FlowName);
            for (const FBPReaderExecStep& Root : Flow.Steps) RenderStepTree(Index, Root, 0, false);
            Index += TEXT("\n");
        }
    }

    Index += TEXT("## Graphs\n\n");
    Index += FString::Printf(TEXT("_%d graph file(s) in `%s/`. Each entry lists the file, its signature and its nodes (ShortIds) so any link target can be located._\n\n"), Snapshot.Graphs.Num(), *Snapshot.AssetName);

    bool bAllGraphFilesOk = true;
    for (int32 GraphIdx = 0; GraphIdx < Snapshot.Graphs.Num(); ++GraphIdx)
    {
        const FBPReaderGraphInfo& Graph = Snapshot.Graphs[GraphIdx];
        const FString& FileName = GraphFileNames[GraphIdx];
        const FString TypeSuffix = (Graph.GraphType == TEXT("Composite")) ? TEXT(" *(Composite)*") : FString();

        Index += FString::Printf(TEXT("### %s%s\nFile: `%s/%s`\n\n"), *Graph.GraphName, *TypeSuffix, *Snapshot.AssetName, *FileName);
        RenderSignature(Index, Graph);

        if (Graph.Nodes.Num() > 0)
        {
            TArray<FString> NodeItems;
            for (const FBPReaderNodeInfo& Node : Graph.Nodes) NodeItems.Add(FString::Printf(TEXT("%s [%s]"), *Node.NodeTitle, *Node.NodeId.Left(8)));
            Index += FString::Printf(TEXT("Nodes: %s\n\n"), *FString::Join(NodeItems, TEXT(", ")));
        }
        else Index += TEXT("Nodes: _(none)_\n\n");

        FString GraphMd = FString::Printf(TEXT("# %s — Graph: %s%s\n\nPart of split export. Index file: `../%s.md`.\n\n"), *Snapshot.AssetName, *Graph.GraphName, *TypeSuffix, *Snapshot.AssetName);
        AppendGraphLegend(GraphMd);
        AppendSplitLegend(GraphMd, Snapshot.AssetName);
        RenderGraphBody(GraphMd, Graph);

        if (!FBPReaderUtils::SaveText(GraphMd, GraphsDir / FileName)) bAllGraphFilesOk = false;
    }

    const bool bIndexOk = FBPReaderUtils::SaveText(Index, IndexFilePath);
    return bIndexOk && bAllGraphFilesOk;
}