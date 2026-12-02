// Copyright (c) 2025. All Rights Reserved.
// BPReader — Editor-only plugin for exporting Blueprint graphs.
//
// FIX #2 (Composite): BoundGraph'и коллапс-нод (K2Node_Composite) рекурсивно
// собираются как отдельные графы с GraphType = "Composite". Раньше они не
// экспортировались вовсе, и в Exec Flow оставались висячими ссылки вида
// "CollapseGraph [F51AF6DB]" — для LLM это был узел-заглушка без содержимого.
//
// FIX #3 (ref): TraversePureDataFlow различает цикл и merge (bIsCycleRef / bIsMergeRef).
//
// FIX #4 (LinkedTo): связи заполняются только для OUTPUT-пинов. Связь в графе
// симметрична, дублирование на обоих концах раздувало секцию Graphs примерно
// на 40–50% без прироста информации.
//
// FIX #5 (Pure Flow purity): импурные ноды (с exec-пинами) в Pure Data Flow
// становятся терминалами (bIsExecTerminal) и не раскрываются. Раньше «чистый»
// поток данных содержал Branch, For Each Loop, Add/Remove и exec-tunnel'ы —
// смешение семантик сбивало LLM. Теперь pure-flow — это чистая цепочка данных
// от входов до потребителей, а импурные потребители помечены на границе.
//
// FIX Enums: постпроход CollectEnumsFromSnapshot собирает все UEnum, встреченные
// в типах snapshot'а, и сохраняет пары (entry-name, display-name) для каждого
// значения. Даёт LLM контекст для Switch-нод (NewEnumerator0/1/2) и
// Equal (Enum), где иначе видны только имена-заглушки. Пара нужна, чтобы
// связать литерал в графе (TraceTypeQuery3) с осмысленным именем (SpawnUnit).

#include "Collector/FBPGraphCollector.h"

#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "EdGraphNode_Comment.h"
#include "Engine/LatentActionManager.h"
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
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

namespace
{
    // Рекурсивно разворачивает цепочки Knot'ов, собирая конечные пины
    void ResolveLinkedPins_Internal(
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
                for (UEdGraphPin* KnotPin : Knot->Pins)
                {
                    if (KnotPin && KnotPin->Direction == EGPD_Output && KnotPin != Linked)
                    {
                        ResolveLinkedPins_Internal(KnotPin, OutResolved, Visited);
                    }
                }
            }
            else
            {
                OutResolved.Add(Linked);
            }
        }
    }

    // Срезает у имени пина хвост вида _<32 hex символов>
    FString TrimPinGuidSuffix(const FString& PinName)
    {
        const int32 Len = PinName.Len();
        if (Len <= 33) return PinName;
        if (PinName[Len - 33] != TEXT('_')) return PinName;

        const FString Tail = PinName.Right(32);
        for (TCHAR C : Tail)
        {
            if (!FChar::IsHexDigit(C)) return PinName;
        }
        return PinName.Left(Len - 33);
    }

    // Человеко-читаемый тип из FEdGraphPinType.
    //   bool, int, real, FString
    //   object<Actor>, enum<eTeams>, struct<Vector>
    //   array<object<Actor>>, set<int>, map<FString, int>
    FString TypeToDisplay(const FEdGraphPinType& Type)
    {
        // Map — отдельная ветка. В FEdGraphPinType семантика полей такая:
        //   KEY   → PinCategory / PinSubCategory / PinSubCategoryObject
        //   VALUE → PinValueType.Terminal{Category,SubCategory,SubCategoryObject}
        //
        // FIX: раньше key брался только как PinSubCategory.ToString(), из-за
        // чего для object<Actor> (где key лежит в PinSubCategoryObject, а
        // PinSubCategory пустой) показывался "any" вместо "object<Actor>".
        // Теперь key собирается рекурсивно через тот же TypeToDisplay — так же,
        // как value.
        if (Type.IsMap())
        {
            // KEY — собираем из PinCategory/PinSubCategory/PinSubCategoryObject.
            // Обязательно сбрасываем ContainerType в None, иначе рекурсивный
            // TypeToDisplay снова зайдёт в map-ветку и зациклится.
            FEdGraphPinType KeyPinType;
            KeyPinType.PinCategory = Type.PinCategory;
            KeyPinType.PinSubCategory = Type.PinSubCategory;
            KeyPinType.PinSubCategoryObject = Type.PinSubCategoryObject;
            KeyPinType.ContainerType = EPinContainerType::None;

            const FString KeyStr = (KeyPinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
                ? FString(TEXT("any"))
                : TypeToDisplay(KeyPinType);

            // VALUE — из PinValueType (FEdGraphTerminalType → FEdGraphPinType).
            FEdGraphPinType ValuePinType;
            ValuePinType.PinCategory = Type.PinValueType.TerminalCategory;
            ValuePinType.PinSubCategory = Type.PinValueType.TerminalSubCategory;
            ValuePinType.PinSubCategoryObject = Type.PinValueType.TerminalSubCategoryObject;

            const FString ValueStr = (ValuePinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
                ? FString(TEXT("any"))
                : TypeToDisplay(ValuePinType);

            return FString::Printf(TEXT("map<%s, %s>"), *KeyStr, *ValueStr);
        }

        // FIX: TypeToText сам разворачивает контейнеры ("Array of Xs[]") —
        // сбрасываем ContainerType, чтобы имя базового типа собиралось здесь
        // и оборачивалось нашими array<>/set<> без дублирования.
        FEdGraphPinType BaseType = Type;
        BaseType.ContainerType = EPinContainerType::None;
        FString TypeStr = UEdGraphSchema_K2::TypeToText(BaseType).ToString();
        if (Type.PinSubCategoryObject.IsValid())
        {
            UObject* SubObj = Type.PinSubCategoryObject.Get();
            if (SubObj)
            {
                if (SubObj->IsA<UEnum>())
                {
                    TypeStr = FString::Printf(TEXT("enum<%s>"), *SubObj->GetName());
                }
                else if (SubObj->IsA<UScriptStruct>())
                {
                    TypeStr = FString::Printf(TEXT("struct<%s>"), *SubObj->GetName());
                }
                else
                {
                    TypeStr = FString::Printf(TEXT("%s<%s>"),
                        *Type.PinCategory.ToString(),
                        *SubObj->GetName());
                }
            }
        }

        // Контейнеры-обёртки над базовым типом.
        if (Type.IsArray())
        {
            TypeStr = FString::Printf(TEXT("array<%s>"), *TypeStr);
        }
        else if (Type.IsSet())
        {
            TypeStr = FString::Printf(TEXT("set<%s>"), *TypeStr);
        }

        return TypeStr;
    }

    // FIX #1: Дедуп возвратов. Несколько FunctionResult-нод или несколько
    // outputs-тоннелей в одном графе дают одинаковые пины. Ключ — Name|Type.
    void AddReturnValueUnique(
        TArray<FBPReaderGraphVariableInfo>& OutReturns,
        TSet<FString>& SeenKeys,
        FBPReaderGraphVariableInfo&& Info)
    {
        const FString Key = Info.Name + TEXT("|") + Info.Type;
        if (SeenKeys.Contains(Key)) return;
        SeenKeys.Add(Key);
        OutReturns.Add(MoveTemp(Info));
    }

    // Хелпер: заполнить bIsArray/bIsSet/bIsMap по FEdGraphPinType.
    void FillContainerFlags(const FEdGraphPinType& Type, FBPReaderGraphVariableInfo& Out)
    {
        Out.bIsArray = Type.IsArray();
        Out.bIsSet = Type.IsSet();
        Out.bIsMap = Type.IsMap();
    }

    // FIX #2: рекурсивно собирает BoundGraph'и всех Composite-нод данного графа,
    // включая вложенные коллапсы внутри коллапсов. Один BoundGraph добавляется
    // не более одного раза (Seen) — на случай общих подграфов.
    void CollectCompositeGraphs(
        UEdGraph* Graph,
        TArray<UEdGraph*>& OutGraphs,
        TSet<UEdGraph*>& Seen)
    {
        if (!Graph) return;

        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (!Node) continue;

            UK2Node_Composite* Composite = Cast<UK2Node_Composite>(Node);
            if (!Composite || !Composite->BoundGraph) continue;
            if (Seen.Contains(Composite->BoundGraph)) continue;

            Seen.Add(Composite->BoundGraph);
            OutGraphs.Add(Composite->BoundGraph);

            // Вложенные Composite внутри этого BoundGraph — тоже собираем.
            CollectCompositeGraphs(Composite->BoundGraph, OutGraphs, Seen);
        }
    }

    // FIX #5: импурная нода для pure-flow — имеет любой exec-пин (вход или выход).
    // В макро-графе любая нода с exec-пином исполняется по control flow, поэтому
    // в «чистом» потоке данных она может быть только потребителем значения.
    bool HasAnyExecPin(UEdGraphNode* Node)
    {
        if (!Node) return false;
        for (UEdGraphPin* Pin : Node->Pins)
        {
            if (Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
            {
                return true;
            }
        }
        return false;
    }

    // Служебные ноды: комментарии, выключенные, латентные — в экспорт не идут.
    bool IsServiceNode(UEdGraphNode* Node)
    {
        if (!Node) return true;

        // Comment bubbles логики не несут.
        if (Node->IsA<UEdGraphNode_Comment>()) return true;

        // Явно выключенные ноды (правый клик -> Disable).
        if (!Node->IsNodeEnabled()) return true;

        // Латентные ноды: несут пин типа FLatentActionInfo.
        for (UEdGraphPin* Pin : Node->Pins)
        {
            if (Pin &&
                Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Struct &&
                Pin->PinType.PinSubCategoryObject == FLatentActionInfo::StaticStruct())
            {
                return true;
            }
        }
        return false;
    }

    // ── FIX Enums: постпроход по snapshot ──────────────────────────────────
    // Ищем "enum<Name>" во всех строках типов (переменные BP, параметры/локальные/
    // возвраты графов, PinTypeDisplay пинов). Для каждого найденного имени
    // резолвим UEnum через TObjectIterator и сохраняем пары
    // (EntryName, DisplayName) для каждого значения. Пропускаем _MAX
    // (C++-служебная запись). Сортируем по имени для детерминизма.
    // Функция ничего не делает, если enum'ов нет.
    void CollectEnumsFromSnapshot(FBPReaderSnapshot& OutSnapshot)
    {
        TSet<FString> EnumNames;
        auto ExtractFromTypeString = [&EnumNames](const FString& Type)
            {
                if (Type.IsEmpty()) return;
                int32 SearchStart = 0;
                while (true)
                {
                    const int32 Found = Type.Find(TEXT("enum<"),
                        ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStart);
                    if (Found == INDEX_NONE) break;

                    const int32 StartName = Found + 5;
                    int32 Depth = 1;
                    int32 i = StartName;
                    while (i < Type.Len() && Depth > 0)
                    {
                        if (Type[i] == TEXT('<')) ++Depth;
                        else if (Type[i] == TEXT('>')) --Depth;
                        if (Depth == 0) break;
                        ++i;
                    }
                    if (i > StartName && i <= Type.Len())
                    {
                        EnumNames.Add(Type.Mid(StartName, i - StartName));
                    }
                    SearchStart = i + 1;
                }
            };

        for (const FBPReaderVariableInfo& Var : OutSnapshot.Variables)
        {
            ExtractFromTypeString(Var.Type);
        }
        for (const FBPReaderGraphInfo& Graph : OutSnapshot.Graphs)
        {
            for (const FBPReaderGraphVariableInfo& V : Graph.Parameters)    ExtractFromTypeString(V.Type);
            for (const FBPReaderGraphVariableInfo& V : Graph.LocalVariables) ExtractFromTypeString(V.Type);
            for (const FBPReaderGraphVariableInfo& V : Graph.ReturnValues)  ExtractFromTypeString(V.Type);
            for (const FBPReaderNodeInfo& Node : Graph.Nodes)
            {
                for (const FBPReaderPinInfo& Pin : Node.Pins)
                {
                    ExtractFromTypeString(Pin.PinTypeDisplay);
                }
            }
        }

        if (EnumNames.Num() == 0) return;

        // Резолвим UEnum по имени. Имён немного (обычно 1–5 на BP), поэтому
        // полный проход по всем UEnum в памяти приемлем.
        TMap<FString, const UEnum*> FoundEnums;
        for (TObjectIterator<UEnum> It; It; ++It)
        {
            const UEnum* E = *It;
            if (!E) continue;
            const FString Name = E->GetName();
            if (EnumNames.Contains(Name) && !FoundEnums.Contains(Name))
            {
                FoundEnums.Add(Name, E);
            }
        }

        TArray<FString> SortedNames = EnumNames.Array();
        SortedNames.Sort();

        for (const FString& Name : SortedNames)
        {
            const UEnum* const* Found = FoundEnums.Find(Name);
            if (!Found || !*Found) continue;

            FBPReaderEnumInfo Info;
            Info.Name = Name;

            const UEnum* Enum = *Found;
            const int32 NumEntries = Enum->NumEnums();
            for (int32 i = 0; i < NumEntries; ++i)
            {
                const FString ShortName = Enum->GetNameStringByIndex(i);
                // C++-enum'ы содержат служебный _MAX в конце; BP-enum'ы — нет.
                if (ShortName.EndsWith(TEXT("_MAX"))) continue;

                FBPReaderEnumValue Val;
                Val.EntryName = ShortName;
                Val.DisplayName = Enum->GetDisplayNameTextByIndex(i).ToString();
                if (Val.DisplayName.IsEmpty()) Val.DisplayName = ShortName;
                Info.Values.Add(MoveTemp(Val));
            }

            if (Info.Values.Num() > 0)
            {
                OutSnapshot.Enums.Add(MoveTemp(Info));
            }
        }
    }
}

bool FBPGraphCollector::Collect(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot)
{
    if (!Blueprint)
    {
        UE_LOG(LogTemp, Error, TEXT("FBPGraphCollector::Collect — Blueprint is nullptr."));
        return false;
    }

    OutSnapshot.AssetPath = Blueprint->GetPathName();
    OutSnapshot.AssetName = Blueprint->GetName();
    OutSnapshot.ParentClassName = Blueprint->ParentClass ? Blueprint->ParentClass->GetName() : TEXT("None");
    OutSnapshot.GeneratedAtIso = FDateTime::UtcNow().ToIso8601();
    OutSnapshot.EngineVersion = FEngineVersion::Current().ToString();
    OutSnapshot.PluginVersion = TEXT("1.0.0");

    CollectVariables(Blueprint, OutSnapshot);

    TArray<UEdGraph*> AllGraphs;
    for (UEdGraph* Graph : Blueprint->UbergraphPages)  if (Graph) AllGraphs.Add(Graph);
    for (UEdGraph* Graph : Blueprint->FunctionGraphs)  if (Graph) AllGraphs.Add(Graph);
    for (UEdGraph* Graph : Blueprint->MacroGraphs)     if (Graph) AllGraphs.Add(Graph);

    // FIX #2: сначала собираем все основные графы, затем — BoundGraph'и
    // Composite-нод (рекурсивно, с дедупом). Порядок не важен для парсинга,
    // но основные графы идут первыми — так читается естественнее.
    TArray<UEdGraph*> CompositeGraphs;
    {
        TSet<UEdGraph*> SeenCompositeGraphs;
        for (UEdGraph* Graph : AllGraphs)
        {
            CollectCompositeGraphs(Graph, CompositeGraphs, SeenCompositeGraphs);
        }
    }

    for (UEdGraph* Graph : AllGraphs)
    {
        FBPReaderGraphInfo GraphInfo;
        CollectGraph(Graph, GraphInfo);
        OutSnapshot.Graphs.Add(MoveTemp(GraphInfo));
    }

    for (UEdGraph* Graph : CompositeGraphs)
    {
        FBPReaderGraphInfo GraphInfo;
        CollectGraph(Graph, GraphInfo);
        OutSnapshot.Graphs.Add(MoveTemp(GraphInfo));
    }

    // FIX Enums: постпроход по готовому snapshot — собираем все enum'ы,
    // встреченные в типах. Делается после графов, потому что пины содержат
    // PinTypeDisplay с "enum<Name>".
    CollectEnumsFromSnapshot(OutSnapshot);

    return true;
}

void FBPGraphCollector::CollectVariables(UBlueprint* Blueprint, FBPReaderSnapshot& OutSnapshot)
{
    if (!Blueprint) return;

    for (const FBPVariableDescription& Var : Blueprint->NewVariables)
    {
        FBPReaderVariableInfo Info;
        Info.Name = Var.VarName.ToString();
        Info.FriendlyName = Var.FriendlyName;
        Info.DefaultValue = Var.DefaultValue;
        Info.Category = Var.Category.ToString();
        Info.Type = TypeToDisplay(Var.VarType);

        Info.bIsArray = Var.VarType.IsArray();
        Info.bIsSet = Var.VarType.IsSet();
        Info.bIsMap = Var.VarType.IsMap();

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

    // FIX #2: Outer у BoundGraph коллапс-ноды — сама нода K2Node_Composite,
    // а не Blueprint. Поэтому проверяем Composite ПЕРВЫМ, иначе граф упадёт
    // в "Unknown".
    if (Graph->GetOuter() && Graph->GetOuter()->IsA<UK2Node_Composite>())
    {
        OutGraphInfo.GraphType = TEXT("Composite");
    }
    else if (Graph->GetOuter() && Graph->GetOuter()->IsA<UBlueprint>())
    {
        UBlueprint* OuterBP = Cast<UBlueprint>(Graph->GetOuter());
        if (OuterBP->UbergraphPages.Contains(Graph))        OutGraphInfo.GraphType = TEXT("Ubergraph");
        else if (OuterBP->FunctionGraphs.Contains(Graph))   OutGraphInfo.GraphType = TEXT("Function");
        else if (OuterBP->MacroGraphs.Contains(Graph))      OutGraphInfo.GraphType = TEXT("Macro");
    }
    if (OutGraphInfo.GraphType.IsEmpty()) OutGraphInfo.GraphType = TEXT("Unknown");

    // Signature (params / locals / returns)
    CollectGraphVariables(Graph, OutGraphInfo);

    // Nodes
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (!Node) continue;
        if (Node->IsA<UK2Node_Knot>()) continue;
        if (IsServiceNode(Node)) continue;

        FBPReaderNodeInfo NodeInfo;
        CollectNode(Node, NodeInfo);
        OutGraphInfo.Nodes.Add(MoveTemp(NodeInfo));
    }

    // Pure data flow (для pure-функций и макросов без exec)
    BuildPureDataFlow(Graph, OutGraphInfo);
}

void FBPGraphCollector::CollectGraphVariables(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo)
{
    if (!Graph) return;

    // FIX #1: общий set для дедупа возвратов из всех источников графа
    // (несколько FunctionResult-нод или несколько outputs-тоннелей).
    TSet<FString> SeenReturnKeys;

    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (!Node) continue;
        if (IsServiceNode(Node)) continue;

        // ── FunctionEntry: параметры (OUT, не-exec) + локальные переменные ──
        if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            for (UEdGraphPin* Pin : Entry->Pins)
            {
                if (!Pin) continue;
                if (Pin->Direction != EGPD_Output) continue;
                if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;

                FBPReaderGraphVariableInfo Info;
                Info.Name = Pin->PinName.ToString();
                Info.Type = TypeToDisplay(Pin->PinType);
                FillContainerFlags(Pin->PinType, Info);
                OutGraphInfo.Parameters.Add(MoveTemp(Info));
            }

            for (const FBPVariableDescription& Var : Entry->LocalVariables)
            {
                FBPReaderGraphVariableInfo Info;
                Info.Name = Var.VarName.ToString();
                Info.Type = TypeToDisplay(Var.VarType);
                Info.DefaultValue = Var.DefaultValue;
                Info.Category = Var.Category.ToString();
                FillContainerFlags(Var.VarType, Info);
                OutGraphInfo.LocalVariables.Add(MoveTemp(Info));
            }
        }

        // ── FunctionResult: возвраты (IN, не-exec) ──
        else if (UK2Node_FunctionResult* Result = Cast<UK2Node_FunctionResult>(Node))
        {
            for (UEdGraphPin* Pin : Result->Pins)
            {
                if (!Pin) continue;
                if (Pin->Direction != EGPD_Input) continue;
                if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;

                FBPReaderGraphVariableInfo Info;
                Info.Name = Pin->PinName.ToString();
                Info.Type = TypeToDisplay(Pin->PinType);
                FillContainerFlags(Pin->PinType, Info);
                // FIX #1: дедуп по Name|Type
                AddReturnValueUnique(OutGraphInfo.ReturnValues, SeenReturnKeys, MoveTemp(Info));
            }
        }

        // ── Tunnel: макросы и pure-functions с Tunnel-входами/выходами ──
        else if (UK2Node_Tunnel* Tunnel = Cast<UK2Node_Tunnel>(Node))
        {
            // Inputs tunnel макроса: только outputs (параметры)
            if (!Tunnel->bCanHaveInputs && Tunnel->bCanHaveOutputs)
            {
                for (UEdGraphPin* Pin : Tunnel->Pins)
                {
                    if (!Pin) continue;
                    if (Pin->Direction != EGPD_Output) continue;
                    if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;

                    FBPReaderGraphVariableInfo Info;
                    Info.Name = Pin->PinName.ToString();
                    Info.Type = TypeToDisplay(Pin->PinType);
                    FillContainerFlags(Pin->PinType, Info);
                    OutGraphInfo.Parameters.Add(MoveTemp(Info));
                }
            }
            // Outputs tunnel макроса: только inputs (returns)
            else if (Tunnel->bCanHaveInputs && !Tunnel->bCanHaveOutputs)
            {
                for (UEdGraphPin* Pin : Tunnel->Pins)
                {
                    if (!Pin) continue;
                    if (Pin->Direction != EGPD_Input) continue;
                    if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;

                    FBPReaderGraphVariableInfo Info;
                    Info.Name = Pin->PinName.ToString();
                    Info.Type = TypeToDisplay(Pin->PinType);
                    FillContainerFlags(Pin->PinType, Info);
                    // FIX #1: дедуп по Name|Type
                    AddReturnValueUnique(OutGraphInfo.ReturnValues, SeenReturnKeys, MoveTemp(Info));
                }
            }
        }
    }
}

void FBPGraphCollector::BuildPureDataFlow(UEdGraph* Graph, FBPReaderGraphInfo& OutGraphInfo)
{
    if (!Graph) return;

    // Входные ноды для pure-flow: Tunnel с OUT-связями без IN-связей,
    // или FunctionEntry без exec-выхода.
    TArray<UEdGraphNode*> EntryNodes;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (!Node) continue;

        if (UK2Node_Tunnel* Tunnel = Cast<UK2Node_Tunnel>(Node))
        {
            bool bHasOutLink = false;
            bool bHasInLink = false;
            for (UEdGraphPin* Pin : Tunnel->Pins)
            {
                if (!Pin || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                if (Pin->Direction == EGPD_Output && Pin->LinkedTo.Num() > 0) bHasOutLink = true;
                if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() > 0) bHasInLink = true;
            }
            if (bHasOutLink && !bHasInLink)
            {
                EntryNodes.Add(Tunnel);
            }
        }
        else if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
        {
            // Pure-функция: FunctionEntry без линкованного exec-выхода
            bool bHasExecOut = false;
            for (UEdGraphPin* Pin : Entry->Pins)
            {
                if (!Pin) continue;
                if (Pin->Direction == EGPD_Output
                    && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec
                    && Pin->LinkedTo.Num() > 0)
                {
                    bHasExecOut = true;
                    break;
                }
            }
            if (!bHasExecOut)
            {
                EntryNodes.Add(Entry);
            }
        }
    }

    if (EntryNodes.Num() == 0) return;

    TSet<UEdGraphNode*> ExpandedNodes;
    TSet<UEdGraphNode*> PathNodes;

    for (UEdGraphNode* EntryNode : EntryNodes)
    {
        for (UEdGraphPin* OutPin : EntryNode->Pins)
        {
            if (!OutPin) continue;
            if (OutPin->Direction != EGPD_Output) continue;
            if (OutPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
            if (OutPin->LinkedTo.Num() == 0) continue;

            // FIX #2: разворачиваем Knot-цепочки ДО создания Root, чтобы
            // в PureDataFlowRoots не попадал сам Knot как корневой узел.
            TArray<UEdGraphPin*> ResolvedRootTargets;
            TSet<UEdGraphPin*> RootVisited;
            ResolveLinkedPins_Internal(OutPin, ResolvedRootTargets, RootVisited);

            for (UEdGraphPin* TargetInPin : ResolvedRootTargets)
            {
                if (!TargetInPin) continue;
                UEdGraphNode* TargetNode = TargetInPin->GetOwningNode();
                if (!TargetNode) continue;
                // FIX #2: страховка на случай висячих Knot'ов.
                if (TargetNode->IsA<UK2Node_Knot>()) continue;

                FBPReaderExecStep Root;
                TraversePureDataFlow(OutPin, TargetNode, ExpandedNodes, PathNodes, Root);
                OutGraphInfo.PureDataFlowRoots.Add(MoveTemp(Root));
            }
        }
    }
}

void FBPGraphCollector::TraversePureDataFlow(
    UEdGraphPin* InPinFromParent,
    UEdGraphNode* Node,
    TSet<UEdGraphNode*>& ExpandedNodes,
    TSet<UEdGraphNode*>& PathNodes,
    FBPReaderExecStep& OutStep)
{
    if (!Node) return;
    // FIX #2: Knot никогда не должен становиться узлом pure-flow.
    if (Node->IsA<UK2Node_Knot>()) return;

    OutStep.NodeId = GenerateNodeId(Node);
    OutStep.NodeTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
    OutStep.NodeClass = Node->GetClass()->GetName();
    OutStep.EntryPinName = InPinFromParent ? InPinFromParent->PinName.ToString() : FString();

    // FIX #5: импурная нода — терминал pure-flow. Проверка стоит ДО проверок
    // цикла и merge: импурная нода не раскрывается вовсе, поэтому и на повторный
    // заход она честно показывается как `*(exec)*`, а не как `*(ref)*` на пустом
    // листе. FunctionResult — исключение: в pure-функции это легитимная граница
    // возврата значения (и её data-выходов нет, так что рекурсия там и так
    // завершается естественным образом).
    if (HasAnyExecPin(Node) && !Node->IsA<UK2Node_FunctionResult>())
    {
        OutStep.bIsExecTerminal = true;
        return;
    }

    // FIX #3: как и в Exec Flow — различаем цикл и merge.
    if (PathNodes.Contains(Node))
    {
        OutStep.bIsReference = true;
        OutStep.bIsCycleRef = true;
        return;
    }
    if (ExpandedNodes.Contains(Node))
    {
        OutStep.bIsReference = true;
        OutStep.bIsMergeRef = true;
        return;
    }

    ExpandedNodes.Add(Node);
    PathNodes.Add(Node);

    // Рекурсия по всем OUT data-пинам (knot'ы пропускаем: они «прозрачные»)
    for (UEdGraphPin* OutPin : Node->Pins)
    {
        if (!OutPin) continue;
        if (OutPin->Direction != EGPD_Output) continue;
        if (OutPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
        if (OutPin->LinkedTo.Num() == 0) continue;

        TArray<UEdGraphPin*> Resolved;
        TSet<UEdGraphPin*> Visited;
        ResolveLinkedPins_Internal(OutPin, Resolved, Visited);

        for (UEdGraphPin* TargetInPin : Resolved)
        {
            if (!TargetInPin) continue;
            UEdGraphNode* TargetNode = TargetInPin->GetOwningNode();
            if (!TargetNode) continue;

            FBPReaderExecStep Child;
            TraversePureDataFlow(OutPin, TargetNode, ExpandedNodes, PathNodes, Child);
            OutStep.Children.Add(MoveTemp(Child));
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
    OutNodeInfo.NodePosX = Node->NodePosX;
    OutNodeInfo.NodePosY = Node->NodePosY;
    OutNodeInfo.NodeWidth = Node->NodeWidth;
    OutNodeInfo.NodeHeight = Node->NodeHeight;

    OutNodeInfo.bIsEntryPoint = Node->IsA<UK2Node_Event>() || Node->IsA<UK2Node_FunctionEntry>();
    OutNodeInfo.bIsDisabled = Node->IsNodeEnabled() == false;

    if (UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node))
    {
        OutNodeInfo.FunctionReference = CallNode->FunctionReference.GetMemberName().ToString();
        OutNodeInfo.bIsPure = CallNode->IsNodePure();
        OutNodeInfo.bIsLatent = CallNode->IsLatentFunction();
    }
    else if (UK2Node_Event* EventNode = Cast<UK2Node_Event>(Node))
    {
        OutNodeInfo.EventReference = EventNode->GetFunctionName().ToString();
    }
    else if (UK2Node_Variable* VarNode = Cast<UK2Node_Variable>(Node))
    {
        OutNodeInfo.VariableReference = VarNode->GetVarName().ToString();
    }

    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (!Pin) continue;
        FBPReaderPinInfo PinInfo;
        CollectPin(Pin, Node, PinInfo);
        OutNodeInfo.Pins.Add(MoveTemp(PinInfo));
    }
}

void FBPGraphCollector::CollectPin(UEdGraphPin* Pin, UEdGraphNode* OwnerNode, FBPReaderPinInfo& OutPinInfo)
{
    if (!Pin || !OwnerNode) return;

    OutPinInfo.PinId = GeneratePinId(Pin);
    OutPinInfo.PinName = TrimPinGuidSuffix(Pin->PinName.ToString());
    OutPinInfo.PinFriendlyName = Pin->PinFriendlyName.ToString();
    OutPinInfo.Direction = (Pin->Direction == EGPD_Input) ? EBPReaderPinDirection::Input : EBPReaderPinDirection::Output;

    if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
        OutPinInfo.Kind = EBPReaderPinKind::Exec;
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Delegate)
        OutPinInfo.Kind = EBPReaderPinKind::Delegate;
    else
        OutPinInfo.Kind = EBPReaderPinKind::Data;

    OutPinInfo.PinTypeCategory = Pin->PinType.PinCategory.ToString();
    OutPinInfo.PinTypeSubCategory = Pin->PinType.PinSubCategory.ToString();
    OutPinInfo.PinTypeObjectName = Pin->PinType.PinSubCategoryObject.IsValid() ? Pin->PinType.PinSubCategoryObject->GetName() : TEXT("");

    // Человеко-читаемый тип: enum<eTeams>, object<Actor>, array<object<Actor>>, ...
    OutPinInfo.PinTypeDisplay = TypeToDisplay(Pin->PinType);

    OutPinInfo.bIsArray = Pin->PinType.IsArray();
    OutPinInfo.bIsSet = Pin->PinType.IsSet();
    OutPinInfo.bIsMap = Pin->PinType.IsMap();
    OutPinInfo.bIsReference = Pin->PinType.bIsReference;
    OutPinInfo.bIsConst = Pin->PinType.bIsConst;
    OutPinInfo.bIsHidden = Pin->bHidden;
    OutPinInfo.bIsLinked = Pin->LinkedTo.Num() > 0;

    // Literal имеет смысл только для unconnected INPUT-пинов.
    // У output-пинов Pin->DefaultValue — это просто «нуль» по типу
    // (0.0 / false / 0 / пустая struct), он ничего не значит и
    // в markdown выдавал ложный сигнал вроде "= 0.0" у ReturnValue.
    if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0)
    {
        ExtractLiteral(Pin, OutPinInfo.Literal);
    }
    else
    {
        OutPinInfo.Literal.Kind = EBPReaderLiteralKind::None;
        OutPinInfo.Literal.RawDisplayString.Empty();
    }

    // FIX #4: LinkedTo заполняется ТОЛЬКО для output-пинов.
    // Связь в UE-графе симметрична: пин A.LinkedTo содержит B, и B.LinkedTo
    // содержит A. Дублирование на обоих концах давало ~40–50% объёма секции
    // Graphs без прироста информации. Теперь источник значения ищется так:
    //   1. взять входной пин потребителя (bIsLinked = true, LinkedTo пуст);
    //   2. найти output-пин этого же узла с таким же PinName-базой — по его
    //      LinkedTo виден поставщик.
    // Для exec-пинов пары «then / then» и «exec in / exec out» соответствуют
    // друг другу по имени напрямую. Информация полностью сохраняется.
    if (Pin->Direction == EGPD_Output)
    {
        TArray<UEdGraphPin*> ResolvedPins;
        TSet<UEdGraphPin*> Visited;
        ResolveLinkedPins_Internal(Pin, ResolvedPins, Visited);

        for (UEdGraphPin* LinkedPin : ResolvedPins)
        {
            if (!LinkedPin || !LinkedPin->GetOwningNode()) continue;

            FBPReaderPinRef PinRef;
            PinRef.NodeId = GenerateNodeId(LinkedPin->GetOwningNode());
            PinRef.NodeTitle = LinkedPin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString();
            PinRef.PinId = GeneratePinId(LinkedPin);
            PinRef.PinName = TrimPinGuidSuffix(LinkedPin->PinName.ToString());

            OutPinInfo.LinkedTo.Add(MoveTemp(PinRef));
        }
    }
}

void FBPGraphCollector::ExtractLiteral(UEdGraphPin* Pin, FBPReaderLiteral& OutLiteral)
{
    if (!Pin) return;

    OutLiteral.RawDisplayString = Pin->DefaultValue;
    if (Pin->DefaultObject)
    {
        OutLiteral.RawDisplayString = Pin->DefaultObject->GetPathName();
    }

    if (OutLiteral.RawDisplayString.IsEmpty())
    {
        OutLiteral.Kind = EBPReaderLiteralKind::None;
        return;
    }

    if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean)
    {
        OutLiteral.Kind = EBPReaderLiteralKind::Bool;
        OutLiteral.bBoolValue = Pin->DefaultValue.ToBool();
    }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int)
    {
        OutLiteral.Kind = EBPReaderLiteralKind::Int;
        OutLiteral.IntValue = FCString::Atoi64(*Pin->DefaultValue);
    }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Real)
    {
        OutLiteral.Kind = EBPReaderLiteralKind::Float;
        OutLiteral.FloatValue = FCString::Atod(*Pin->DefaultValue);
    }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_String)
    {
        OutLiteral.Kind = EBPReaderLiteralKind::String;
        OutLiteral.StringValue = Pin->DefaultValue;
    }
    else if (Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Object || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Class)
    {
        OutLiteral.Kind = EBPReaderLiteralKind::Object;
        OutLiteral.TypeName = Pin->PinType.PinSubCategoryObject.IsValid() ? Pin->PinType.PinSubCategoryObject->GetName() : TEXT("");
    }
    else
    {
        OutLiteral.Kind = EBPReaderLiteralKind::Other;
    }
}

FString FBPGraphCollector::GenerateNodeId(const UEdGraphNode* Node)
{
    if (!Node) return TEXT("null");
    if (Node->NodeGuid.IsValid()) return Node->NodeGuid.ToString();
    return FString::Printf(TEXT("Node_%p"), Node);
}

FString FBPGraphCollector::GeneratePinId(const UEdGraphPin* Pin)
{
    if (!Pin) return TEXT("null");
    if (Pin->PinId.IsValid()) return Pin->PinId.ToString();
    return FString::Printf(TEXT("Pin_%p"), Pin);
}