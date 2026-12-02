#include "Writer/FBPReportWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

namespace
{
    // Экранирование для ячеек Markdown-таблицы
    FString EscapeMdCell(const FString& In)
    {
        return In.Replace(TEXT("|"), TEXT("\\|")).Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
    }

    // Санитизация: убираем NUL и невалидные UTF-16 суррогаты — они могут обрывать
    // SaveStringToFile с ForceUTF8WithoutBOM на больших файлах.
    FString SanitizeForUtf8(const FString& In)
    {
        FString Out;
        Out.Reserve(In.Len());
        for (int32 i = 0; i < In.Len(); ++i)
        {
            const TCHAR C = In[i];
            if (C == 0) continue;

            if (C >= 0xD800 && C <= 0xDBFF)
            {
                if (i + 1 < In.Len() && In[i + 1] >= 0xDC00 && In[i + 1] <= 0xDFFF)
                {
                    Out.AppendChar(C);
                    Out.AppendChar(In[i + 1]);
                    ++i;
                }
                continue;
            }
            if (C >= 0xDC00 && C <= 0xDFFF) continue;

            Out.AppendChar(C);
        }
        return Out;
    }

    // Локальный подсчёт строк: FString::CountLines() недоступен в UE 5.8.
    int32 CountLinesLocal(const FString& In)
    {
        if (In.IsEmpty()) return 0;
        int32 Lines = 1;
        for (const TCHAR C : In)
        {
            if (C == TEXT('\n')) ++Lines;
        }
        return Lines;
    }

    // Sanitize имени графа для имени файла (Variant A / "As parts").
    FString SanitizeFileName(const FString& In)
    {
        FString Out = In;
        static const FString InvalidChars = TEXT("/\\:*?\"<>|");
        for (int32 i = 0; i < Out.Len(); ++i)
        {
            if (Out[i] == 0) { Out[i] = TEXT('_'); continue; }
            if (InvalidChars.Contains(FString::Chr(Out[i])))
            {
                Out[i] = TEXT('_');
            }
        }
        Out.TrimStartAndEndInline();
        if (Out.IsEmpty()) Out = TEXT("Graph");
        return Out;
    }

    // Компактные имена классов нод (K2Node_VariableSet → VarSet).
    // Полное имя сохраняется в JSON для инструментального парсинга.
    FString CompactNodeClass(const FString& In)
    {
        static const TMap<FString, FString> Map = {
            {TEXT("K2Node_Event"),             TEXT("Event")},
            {TEXT("K2Node_CustomEvent"),       TEXT("CustomEvent")},
            {TEXT("K2Node_FunctionEntry"),     TEXT("FuncEntry")},
            {TEXT("K2Node_FunctionResult"),    TEXT("FuncResult")},
            {TEXT("K2Node_CallFunction"),      TEXT("FuncCall")},
            {TEXT("K2Node_CallArrayFunction"), TEXT("ArrFunc")},
            {TEXT("K2Node_VariableSet"),       TEXT("VarSet")},
            {TEXT("K2Node_VariableGet"),       TEXT("VarGet")},
            {TEXT("K2Node_IfThenElse"),        TEXT("Branch")},
            {TEXT("K2Node_MacroInstance"),     TEXT("Macro")},
            {TEXT("K2Node_MathExpression"),    TEXT("MathExpr")},
            {TEXT("K2Node_PromotableOperator"),TEXT("Op")},
            {TEXT("K2Node_CommutativeAssociativeBinaryOperator"), TEXT("BinOp")},
            {TEXT("K2Node_Message"),           TEXT("Msg")},
            {TEXT("K2Node_DynamicCast"),       TEXT("Cast")},
            {TEXT("K2Node_Knot"),              TEXT("Knot")},
            {TEXT("K2Node_SpawnActorFromClass"), TEXT("Spawn")},
            {TEXT("K2Node_GetDataTableRow"),   TEXT("DTRow")},
            {TEXT("K2Node_Select"),            TEXT("Select")},
            {TEXT("K2Node_Self"),              TEXT("Self")},
            {TEXT("K2Node_Tunnel"),            TEXT("Tunnel")},
            {TEXT("K2Node_AddComponent"),      TEXT("AddComp")},
            {TEXT("K2Node_GetArrayItem"),      TEXT("ArrGet")},
            {TEXT("K2Node_MapForEach"),        TEXT("MapIter")},
            {TEXT("K2Node_MakeArray"),         TEXT("MakeArr")},
            {TEXT("K2Node_MakeStruct"),        TEXT("MakeStruct")},
            {TEXT("K2Node_BreakStruct"),       TEXT("BreakStruct")},
            {TEXT("K2Node_EnumEquality"),      TEXT("EnumEq")},
            {TEXT("K2Node_EnumInequality"),    TEXT("EnumNeq")},
            {TEXT("K2Node_AddDelegate"),       TEXT("AddDel")},
            {TEXT("K2Node_ComponentBoundEvent"),TEXT("CompEvent")},
            {TEXT("K2Node_Composite"),         TEXT("Composite")},
            {TEXT("K2Node_AIMoveTo"),          TEXT("AIMove")},
            {TEXT("K2Node_SwitchEnum"),        TEXT("SwitchEnum")},
            {TEXT("K2Node_SwitchString"),      TEXT("SwitchStr")},
            {TEXT("K2Node_SwitchInteger"),     TEXT("SwitchInt")},
        };
        if (const FString* Found = Map.Find(In)) return *Found;
        if (In.StartsWith(TEXT("K2Node_"))) return In.RightChop(7);
        return In;
    }

    // FIX #6 (Variant B): сжатие человеко-читаемых типов для Markdown.
    // Полные имена сохраняются в snapshot и в JSON; сжимается только рендер в MD.
    FString CompactType(const FString& In)
    {
        FString S = In;
        S.TrimStartAndEndInline();
        if (S.IsEmpty()) return S;

        // Точные замены категорий (полное совпадение строки).
        if (S == TEXT("Float (double-precision)")) return TEXT("double");
        if (S == TEXT("Float (single-precision)")) return TEXT("float");
        if (S == TEXT("Integer"))                  return TEXT("int");
        if (S == TEXT("Boolean"))                  return TEXT("bool");

        // Хелпер: S начинается с Prefix и заканчивается на '>'.
        auto WrapMatch = [](const FString& S, const TCHAR* Prefix) -> bool
            {
                const int32 PrefixLen = FCString::Strlen(Prefix);
                return S.StartsWith(Prefix)
                    && S.EndsWith(TEXT(">"))
                    && S.Len() > PrefixLen + 1;
            };

        // object<T>, struct<T>, enum<T> → T (рекурсивно)
        if (WrapMatch(S, TEXT("object<"))) return CompactType(S.Mid(7, S.Len() - 8));
        if (WrapMatch(S, TEXT("struct<"))) return CompactType(S.Mid(7, S.Len() - 8));
        if (WrapMatch(S, TEXT("enum<")))   return CompactType(S.Mid(5, S.Len() - 6));

        // array<T> → T[] (рекурсивно)
        if (WrapMatch(S, TEXT("array<")))  return CompactType(S.Mid(6, S.Len() - 7)) + TEXT("[]");

        // set<T> → T{} (рекурсивно)
        if (WrapMatch(S, TEXT("set<")))    return CompactType(S.Mid(4, S.Len() - 5)) + TEXT("{}");

        // map<K, V> → map<K', V'> (рекурсивно; разделитель ищем на нулевой
        // глубине вложенности, чтобы не разорвать map<map<a,b>,c>).
        if (WrapMatch(S, TEXT("map<")))
        {
            const FString Inner = S.Mid(4, S.Len() - 5);

            int32 SepIdx = INDEX_NONE;
            int32 Depth = 0;
            for (int32 i = 0; i + 1 < Inner.Len(); ++i)
            {
                const TCHAR C = Inner[i];
                if (C == TEXT('<')) ++Depth;
                else if (C == TEXT('>')) --Depth;
                else if (Depth == 0 && C == TEXT(',') && Inner[i + 1] == TEXT(' '))
                {
                    SepIdx = i;
                    break;
                }
            }

            if (SepIdx != INDEX_NONE)
            {
                return TEXT("map<")
                    + CompactType(Inner.Left(SepIdx))
                    + TEXT(", ")
                    + CompactType(Inner.Mid(SepIdx + 2))
                    + TEXT(">");
            }
        }

        return S;
    }

    // FIX #6 (Variant B): тривиальные дефолты движка (0 / 0.0 / false) не
    // печатаются в MD — это не решения автора графа, а шум. Осмысленные
    // значения (строки, имена, enum'ы, object-пути, ненулевые числа) остаются.
    bool IsTrivialDefault(const FBPReaderPinInfo& Pin)
    {
        if (!Pin.Literal.IsSet()) return false;

        switch (Pin.Literal.Kind)
        {
        case EBPReaderLiteralKind::Bool:  return !Pin.Literal.bBoolValue;
        case EBPReaderLiteralKind::Int:   return Pin.Literal.IntValue == 0;
        case EBPReaderLiteralKind::Float: return Pin.Literal.FloatValue == 0.0;
        default:                          return false;
        }
    }

    // FIX Enums: placeholder — движок сам сгенерировал display-name из entry-name
    bool IsEnumPlaceholder(const FBPReaderEnumValue& V)
    {
        if (!V.DisplayName.Contains(TEXT(" "))) return false;
        const FString Stripped = V.DisplayName.Replace(TEXT(" "), TEXT(""));
        return Stripped == V.EntryName;
    }

    // ── JSON: ExecStep (дерево) ──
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
        else if (Step.bIsExecTerminal)
        {
            Obj->SetBoolField(TEXT("bIsExecTerminal"), true);
        }
        else if (Step.Children.Num() > 0)
        {
            TArray<TSharedPtr<FJsonValue>> ChildrenJson;
            ChildrenJson.Reserve(Step.Children.Num());
            for (const FBPReaderExecStep& Child : Step.Children)
            {
                ChildrenJson.Add(StepToJson(Child));
            }
            Obj->SetArrayField(TEXT("Children"), ChildrenJson);
        }
        return MakeShared<FJsonValueObject>(Obj);
    }

    // ── JSON: GraphVariableInfo ──
    TSharedPtr<FJsonValue> GraphVarToJson(const FBPReaderGraphVariableInfo& Var)
    {
        TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
        Obj->SetStringField(TEXT("Name"), Var.Name);
        Obj->SetStringField(TEXT("Type"), Var.Type);
        if (!Var.DefaultValue.IsEmpty()) Obj->SetStringField(TEXT("DefaultValue"), Var.DefaultValue);
        if (!Var.Category.IsEmpty() && Var.Category != TEXT("Default")) Obj->SetStringField(TEXT("Category"), Var.Category);
        if (Var.bIsArray) Obj->SetBoolField(TEXT("bIsArray"), true);
        if (Var.bIsSet)   Obj->SetBoolField(TEXT("bIsSet"), true);
        if (Var.bIsMap)   Obj->SetBoolField(TEXT("bIsMap"), true);
        return MakeShared<FJsonValueObject>(Obj);
    }

    // ── Markdown: дерево ExecStep ──
    void RenderStepTree(
        FString& Out,
        const FBPReaderExecStep& Step,
        int32 Depth,
        bool bShowPinName)
    {
        const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));

        FString PinStr;
        if (bShowPinName && !Step.EntryPinName.IsEmpty())
        {
            PinStr = FString::Printf(TEXT("[%s] "), *Step.EntryPinName);
        }

        FString RefMark;
        if (Step.bIsCycleRef)
        {
            RefMark = TEXT(" *(cycle)*");
        }
        else if (Step.bIsMergeRef)
        {
            RefMark = TEXT(" *(ref)*");
        }
        else if (Step.bIsReference)
        {
            RefMark = TEXT(" *(ref)*");
        }
        else if (Step.bIsExecTerminal)
        {
            RefMark = (Step.NodeClass == TEXT("K2Node_Tunnel"))
                ? TEXT(" *(tunnel)*")
                : TEXT(" *(exec)*");
        }
        const FString ShortId = Step.NodeId.Left(8);

        Out += FString::Printf(TEXT("%s- %s%s [%s]%s\n"),
            *Indent, *PinStr, *Step.NodeTitle, *ShortId, *RefMark);

        const bool bChildShowPins = Step.Children.Num() > 1;
        for (const FBPReaderExecStep& Child : Step.Children)
        {
            RenderStepTree(Out, Child, Depth + 1, bChildShowPins);
        }
    }

    // ── Markdown: Signature (компактно) ──
    void RenderSignature(FString& Out, const FBPReaderGraphInfo& Graph)
    {
        if (Graph.Parameters.Num() == 0
            && Graph.ReturnValues.Num() == 0
            && Graph.LocalVariables.Num() == 0)
        {
            return;
        }

        Out += TEXT("**Signature:**\n");

        auto RenderList = [&Out](const TCHAR* Label, const TArray<FBPReaderGraphVariableInfo>& Vars)
            {
                if (Vars.Num() == 0) return;
                TArray<FString> Items;
                for (const FBPReaderGraphVariableInfo& V : Vars)
                {
                    Items.Add(FString::Printf(TEXT("%s (%s)"), *V.Name, *CompactType(V.Type)));
                }
                Out += FString::Printf(TEXT("- %s: %s\n"), Label, *FString::Join(Items, TEXT(", ")));
            };

        RenderList(TEXT("params"), Graph.Parameters);
        RenderList(TEXT("returns"), Graph.ReturnValues);
        RenderList(TEXT("locals"), Graph.LocalVariables);

        Out += TEXT("\n");
    }

    // ── Markdown: общие легенды (Variant A/B) ──
    void AppendGraphLegend(FString& Out)
    {
        Out += TEXT("_Legend: types are compact — `Actor` = object<Actor>, `Vector` = struct<Vector>, `eTeams` = enum<eTeams>, `class<T>` kept as is; `T[]` = array<T>, `T{}` = set<T>, `map<K,V>` = map<K,V>; `int` = Integer, `double` = Float (double-precision), `float` = Float (single-precision), `bool` = Boolean. Links use ShortId only: `Target@ShortId.Pin` — ShortId matches `[ShortId]` in node headers of this file. Trivial engine defaults (0 / 0.0 / false) on input pins are omitted._\n\n");
        Out += TEXT("_Pure Data Flow marks: `*(exec)*` — impure node (value consumer, not expanded); `*(tunnel)*` — out-tunnel (value returns to caller)._\n\n");
    }

    // Дополнительная легенда для режима As parts: где искать цели ShortId.
    void AppendSplitLegend(FString& Out, const FString& AssetName)
    {
        Out += TEXT("_Split export: each graph has its own file in `");
        Out += AssetName;
        Out += TEXT("/`. Links use ShortId only; ShortIds are (almost) unique per asset — to locate the graph containing a ShortId, use the node lists in the index file. Cross-graph links (e.g. to a Composite interface pin) point to nodes in another graph file._\n\n");
    }

    // ── Markdown: шапка с опциональным ParentClass ──
    FString MakeBlueprintHeader(const FBPReaderSnapshot& Snapshot)
    {
        FString Header = FString::Printf(TEXT("# Blueprint: %s"), *Snapshot.AssetName);
        if (!Snapshot.ParentClassName.IsEmpty() && Snapshot.ParentClassName != TEXT("None"))
        {
            Header += FString::Printf(TEXT(" (%s)"), *Snapshot.ParentClassName);
        }
        Header += TEXT("\n\n");
        return Header;
    }

    // ── Markdown: секция ## Enums ──
    void RenderEnumsTable(FString& Out, const FBPReaderSnapshot& Snapshot)
    {
        if (Snapshot.Enums.Num() == 0) return;

        Out += TEXT("## Enums\n\n");
        for (const FBPReaderEnumInfo& E : Snapshot.Enums)
        {
            if (E.Values.Num() == 0) continue;

            TArray<FString> RealItems;
            int32 PlaceholderCount = 0;

            for (const FBPReaderEnumValue& V : E.Values)
            {
                if (IsEnumPlaceholder(V))
                {
                    ++PlaceholderCount;
                    continue;
                }

                if (V.DisplayName == V.EntryName || V.DisplayName.IsEmpty())
                {
                    RealItems.Add(V.EntryName);
                }
                else
                {
                    RealItems.Add(FString::Printf(TEXT("%s (%s)"),
                        *V.DisplayName, *V.EntryName));
                }
            }

            if (RealItems.Num() == 0 && PlaceholderCount == 0) continue;

            FString Line = FString::Printf(TEXT("- `%s`: %s"),
                *E.Name, *FString::Join(RealItems, TEXT(", ")));

            if (PlaceholderCount > 5)
            {
                Line += FString::Printf(TEXT(" [+%d default value(s) omitted]"),
                    PlaceholderCount);
            }
            Out += Line;
            Out += TEXT("\n");
        }
        Out += TEXT("\n");
    }

    // ── Markdown: таблица Variables (общая для Entire и Split) ──
    void RenderVariablesTable(FString& Out, const FBPReaderSnapshot& Snapshot)
    {
        Out += TEXT("## Variables\n\n");
        if (Snapshot.Variables.Num() == 0)
        {
            Out += TEXT("_(none)_\n\n");
            return;
        }

        Out += TEXT("| Name | Type | Default | Category | Flags |\n");
        Out += TEXT("|------|------|---------|----------|-------|\n");

        for (const FBPReaderVariableInfo& Var : Snapshot.Variables)
        {
            const FString DisplayName = (Var.FriendlyName.IsEmpty() || Var.FriendlyName == Var.Name)
                ? Var.Name
                : FString::Printf(TEXT("%s (%s)"), *Var.FriendlyName, *Var.Name);

            const FString DefaultStr = Var.DefaultValue.IsEmpty() ? TEXT("—") : Var.DefaultValue;
            const FString CatStr = Var.Category.IsEmpty() ? TEXT("Default") : Var.Category;
            const FString FlagsStr = Var.GetFlagsString().IsEmpty() ? TEXT("—") : Var.GetFlagsString();

            Out += FString::Printf(
                TEXT("| %s | `%s` | `%s` | %s | %s |\n"),
                *EscapeMdCell(DisplayName),
                *EscapeMdCell(CompactType(Var.Type)),
                *EscapeMdCell(DefaultStr),
                *EscapeMdCell(CatStr),
                *EscapeMdCell(FlagsStr)
            );
        }
        Out += TEXT("\n");
    }

    // ── Markdown: тело одного графа (Signature + Pure Flow + ноды с пинами) ──
    void RenderGraphBody(FString& Out, const FBPReaderGraphInfo& Graph)
    {
        RenderSignature(Out, Graph);

        if (Graph.PureDataFlowRoots.Num() > 0)
        {
            Out += TEXT("**Pure Data Flow:**\n");
            for (const FBPReaderExecStep& Root : Graph.PureDataFlowRoots)
            {
                RenderStepTree(Out, Root, 0, false);
            }
            Out += TEXT("\n");
        }

        for (const FBPReaderNodeInfo& Node : Graph.Nodes)
        {
            const FString ShortId = Node.NodeId.Left(8);
            const FString CompactClass = CompactNodeClass(Node.NodeClass);
            const FString EntryMark = Node.bIsEntryPoint ? TEXT(" ★") : TEXT("");

            Out += FString::Printf(TEXT("#### **%s** [%s] (%s)%s\n"),
                *Node.NodeTitle, *ShortId, *CompactClass, *EntryMark);

            bool bHasPins = false;
            for (const FBPReaderPinInfo& Pin : Node.Pins)
            {
                if (Pin.bIsHidden) continue;
                bHasPins = true;

                const FString DirStr = (Pin.Direction == EBPReaderPinDirection::Input) ? TEXT("in") : TEXT("out");

                FString PinTypeStr;
                if (!Pin.PinTypeDisplay.IsEmpty())
                {
                    PinTypeStr = CompactType(Pin.PinTypeDisplay);
                }
                else
                {
                    PinTypeStr = CompactType(Pin.PinTypeCategory);
                }

                FString ValueStr;
                if (Pin.Literal.IsSet() && !IsTrivialDefault(Pin))
                {
                    ValueStr = FString::Printf(TEXT(" = %s"), *Pin.Literal.RawDisplayString);
                }

                FString LinkStr;
                if (Pin.LinkedTo.Num() > 0)
                {
                    TArray<FString> Links;
                    Links.Reserve(Pin.LinkedTo.Num());
                    for (const FBPReaderPinRef& Ref : Pin.LinkedTo)
                    {
                        Links.Add(FString::Printf(TEXT("%s.%s"),
                            *Ref.NodeId.Left(8), *Ref.PinName));
                    }
                    LinkStr = FString::Printf(TEXT(" → %s"), *FString::Join(Links, TEXT(", ")));
                }

                Out += FString::Printf(TEXT("  - %s %s %s%s%s\n"),
                    *DirStr, *PinTypeStr, *Pin.PinName, *ValueStr, *LinkStr);
            }
            if (!bHasPins)
            {
                Out += TEXT("  - *(no visible pins)*\n");
            }
            Out += TEXT("\n");
        }
    }
}

bool FBPReportWriter::WriteToJson(const FBPReaderSnapshot& Snapshot, const FString& OutputFilePath)
{
    TSharedRef<FJsonObject> RootObject = MakeShared<FJsonObject>();
    RootObject->SetStringField(TEXT("AssetName"), Snapshot.AssetName);

    if (!Snapshot.ParentClassName.IsEmpty() && Snapshot.ParentClassName != TEXT("None"))
    {
        RootObject->SetStringField(TEXT("ParentClassName"), Snapshot.ParentClassName);
    }

    RootObject->SetStringField(TEXT("FormatNote"),
        TEXT("Index-only JSON: variables, node lists (name/class/id), flow trees and enum values "
            "(entry/display name pairs) only. Pins, literals, links and defaults are in the .md export: "
            "a single file (Entire file) or per-graph files listed in the index .md (As parts). "
            "Type strings here are canonical (full), not compact."));

    if (Snapshot.Enums.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> EnumsArr;
        for (const FBPReaderEnumInfo& E : Snapshot.Enums)
        {
            TSharedRef<FJsonObject> EnumObj = MakeShared<FJsonObject>();
            EnumObj->SetStringField(TEXT("Name"), E.Name);

            TArray<TSharedPtr<FJsonValue>> ValuesArr;
            ValuesArr.Reserve(E.Values.Num());
            for (const FBPReaderEnumValue& V : E.Values)
            {
                TSharedRef<FJsonObject> ValObj = MakeShared<FJsonObject>();
                ValObj->SetStringField(TEXT("EntryName"), V.EntryName);
                ValObj->SetStringField(TEXT("DisplayName"), V.DisplayName);
                ValuesArr.Add(MakeShared<FJsonValueObject>(ValObj));
            }
            EnumObj->SetArrayField(TEXT("Values"), ValuesArr);
            EnumsArr.Add(MakeShared<FJsonValueObject>(EnumObj));
        }
        RootObject->SetArrayField(TEXT("Enums"), EnumsArr);
    }

    TArray<TSharedPtr<FJsonValue>> VarsArray;
    for (const FBPReaderVariableInfo& Var : Snapshot.Variables)
    {
        TSharedRef<FJsonObject> VarObj = MakeShared<FJsonObject>();
        VarObj->SetStringField(TEXT("Name"), Var.Name);
        if (!Var.FriendlyName.IsEmpty() && Var.FriendlyName != Var.Name)
        {
            VarObj->SetStringField(TEXT("FriendlyName"), Var.FriendlyName);
        }
        VarObj->SetStringField(TEXT("Type"), Var.Type);
        VarObj->SetStringField(TEXT("DefaultValue"), Var.DefaultValue);
        VarObj->SetStringField(TEXT("Category"), Var.Category);
        VarObj->SetBoolField(TEXT("InstanceEditable"), Var.bInstanceEditable);
        VarObj->SetBoolField(TEXT("BlueprintReadOnly"), Var.bBlueprintReadOnly);
        VarObj->SetBoolField(TEXT("ExposeOnSpawn"), Var.bExposeOnSpawn);
        VarObj->SetBoolField(TEXT("Private"), Var.bPrivate);
        VarObj->SetBoolField(TEXT("Replicated"), Var.bReplicated);
        if (Var.bIsArray) VarObj->SetBoolField(TEXT("bIsArray"), true);
        if (Var.bIsSet)   VarObj->SetBoolField(TEXT("bIsSet"), true);
        if (Var.bIsMap)   VarObj->SetBoolField(TEXT("bIsMap"), true);
        VarsArray.Add(MakeShared<FJsonValueObject>(VarObj));
    }
    RootObject->SetArrayField(TEXT("Variables"), VarsArray);

    TArray<TSharedPtr<FJsonValue>> GraphsArray;
    for (const FBPReaderGraphInfo& Graph : Snapshot.Graphs)
    {
        TSharedRef<FJsonObject> GraphObj = MakeShared<FJsonObject>();
        GraphObj->SetStringField(TEXT("GraphName"), Graph.GraphName);
        GraphObj->SetStringField(TEXT("GraphType"), Graph.GraphType);

        if (Graph.Parameters.Num() > 0)
        {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& V : Graph.Parameters) Arr.Add(GraphVarToJson(V));
            GraphObj->SetArrayField(TEXT("Parameters"), Arr);
        }
        if (Graph.ReturnValues.Num() > 0)
        {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& V : Graph.ReturnValues) Arr.Add(GraphVarToJson(V));
            GraphObj->SetArrayField(TEXT("ReturnValues"), Arr);
        }
        if (Graph.LocalVariables.Num() > 0)
        {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& V : Graph.LocalVariables) Arr.Add(GraphVarToJson(V));
            GraphObj->SetArrayField(TEXT("LocalVariables"), Arr);
        }

        if (Graph.PureDataFlowRoots.Num() > 0)
        {
            TArray<TSharedPtr<FJsonValue>> Arr;
            for (const auto& Root : Graph.PureDataFlowRoots) Arr.Add(StepToJson(Root));
            GraphObj->SetArrayField(TEXT("PureDataFlow"), Arr);
        }

        TArray<TSharedPtr<FJsonValue>> NodesArray;
        for (const FBPReaderNodeInfo& Node : Graph.Nodes)
        {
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

    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    FString Directory = FPaths::GetPath(OutputFilePath);
    if (!PlatformFile.DirectoryExists(*Directory)) PlatformFile.CreateDirectoryTree(*Directory);

    return FFileHelper::SaveStringToFile(
        SanitizeForUtf8(OutputString), *OutputFilePath,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool FBPReportWriter::WriteToMarkdown(const FBPReaderSnapshot& Snapshot, const FString& OutputFilePath)
{
    FString Markdown = MakeBlueprintHeader(Snapshot);

    RenderEnumsTable(Markdown, Snapshot);

    RenderVariablesTable(Markdown, Snapshot);

    Markdown += TEXT("## Exec Flow\n\n");
    if (Snapshot.ExecFlows.Num() == 0)
    {
        Markdown += TEXT("_(no exec flows detected)_\n\n");
    }
    else
    {
        Markdown += TEXT("_Marks: `*(cycle)*` — back-edge (loop returns here); `*(ref)*` — merge (subtree expanded above)._\n\n");

        for (const FBPReaderExecFlow& Flow : Snapshot.ExecFlows)
        {
            Markdown += FString::Printf(TEXT("### Flow: %s\n\n"), *Flow.FlowName);
            for (const FBPReaderExecStep& Root : Flow.Steps)
            {
                RenderStepTree(Markdown, Root, 0, false);
            }
            Markdown += TEXT("\n");
        }
    }

    Markdown += TEXT("## Graphs\n\n");
    AppendGraphLegend(Markdown);

    for (const FBPReaderGraphInfo& Graph : Snapshot.Graphs)
    {
        const FString TypeSuffix = (Graph.GraphType == TEXT("Composite"))
            ? TEXT(" *(Composite)*")
            : FString();
        Markdown += FString::Printf(TEXT("### %s%s\n"), *Graph.GraphName, *TypeSuffix);

        RenderGraphBody(Markdown, Graph);
    }

    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    FString Directory = FPaths::GetPath(OutputFilePath);
    if (!PlatformFile.DirectoryExists(*Directory)) PlatformFile.CreateDirectoryTree(*Directory);

    const bool bOk = FFileHelper::SaveStringToFile(
        SanitizeForUtf8(Markdown), *OutputFilePath,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

    UE_LOG(LogTemp, Log,
        TEXT("BPReader: WriteToMarkdown %s — %d chars, %d lines"),
        *OutputFilePath, Markdown.Len(), CountLinesLocal(Markdown));

    return bOk;
}

bool FBPReportWriter::WriteToMarkdownSplit(const FBPReaderSnapshot& Snapshot, const FString& IndexFilePath)
{
    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

    const FString IndexDir = FPaths::GetPath(IndexFilePath);
    const FString GraphsDir = IndexDir / Snapshot.AssetName;
    if (!PlatformFile.DirectoryExists(*GraphsDir)) PlatformFile.CreateDirectoryTree(*GraphsDir);

    TArray<FString> GraphFileNames;
    GraphFileNames.Reserve(Snapshot.Graphs.Num());
    {
        TSet<FString> Taken;
        for (const FBPReaderGraphInfo& Graph : Snapshot.Graphs)
        {
            const FString Base = SanitizeFileName(Graph.GraphName);
            FString Candidate = Base + TEXT(".md");
            int32 Suffix = 2;
            while (Taken.Contains(Candidate))
            {
                Candidate = FString::Printf(TEXT("%s_%d.md"), *Base, Suffix++);
            }
            Taken.Add(Candidate);
            GraphFileNames.Add(Candidate);
        }
    }

    FString Index = MakeBlueprintHeader(Snapshot);
    Index += TEXT("This is the INDEX of a split export. Full pin/link details for each graph live in `");
    Index += Snapshot.AssetName;
    Index += TEXT("/<GraphFile>.md`. Read this index first, then pull only the graph files you need.\n\n");

    RenderEnumsTable(Index, Snapshot);

    RenderVariablesTable(Index, Snapshot);

    Index += TEXT("## Exec Flow\n\n");
    if (Snapshot.ExecFlows.Num() == 0)
    {
        Index += TEXT("_(no exec flows detected)_\n\n");
    }
    else
    {
        Index += TEXT("_Marks: `*(cycle)*` — back-edge (loop returns here); `*(ref)*` — merge (subtree expanded above)._\n\n");

        for (const FBPReaderExecFlow& Flow : Snapshot.ExecFlows)
        {
            Index += FString::Printf(TEXT("### Flow: %s\n\n"), *Flow.FlowName);
            for (const FBPReaderExecStep& Root : Flow.Steps)
            {
                RenderStepTree(Index, Root, 0, false);
            }
            Index += TEXT("\n");
        }
    }

    Index += TEXT("## Graphs\n\n");
    Index += FString::Printf(TEXT("_%d graph file(s) in `%s/`. Each entry lists the file, its signature and its nodes (ShortIds) so any link target can be located._\n\n"),
        Snapshot.Graphs.Num(), *Snapshot.AssetName);

    bool bAllGraphFilesOk = true;
    bool bAtLeastOne = false;

    for (int32 GraphIdx = 0; GraphIdx < Snapshot.Graphs.Num(); ++GraphIdx)
    {
        const FBPReaderGraphInfo& Graph = Snapshot.Graphs[GraphIdx];
        const FString& FileName = GraphFileNames[GraphIdx];

        const FString TypeSuffix = (Graph.GraphType == TEXT("Composite"))
            ? TEXT(" *(Composite)*")
            : FString();

        Index += FString::Printf(TEXT("### %s%s\n"), *Graph.GraphName, *TypeSuffix);
        Index += FString::Printf(TEXT("File: `%s/%s`\n\n"), *Snapshot.AssetName, *FileName);

        RenderSignature(Index, Graph);

        if (Graph.Nodes.Num() > 0)
        {
            TArray<FString> NodeItems;
            NodeItems.Reserve(Graph.Nodes.Num());
            for (const FBPReaderNodeInfo& Node : Graph.Nodes)
            {
                NodeItems.Add(FString::Printf(TEXT("%s [%s]"),
                    *Node.NodeTitle, *Node.NodeId.Left(8)));
            }
            Index += FString::Printf(TEXT("Nodes: %s\n\n"), *FString::Join(NodeItems, TEXT(", ")));
        }
        else
        {
            Index += TEXT("Nodes: _(none)_\n\n");
        }

        FString GraphMd;
        GraphMd += FString::Printf(TEXT("# %s — Graph: %s%s\n\n"),
            *Snapshot.AssetName, *Graph.GraphName, *TypeSuffix);
        GraphMd += FString::Printf(TEXT("Part of split export. Index file: `../%s.md`.\n\n"),
            *Snapshot.AssetName);

        AppendGraphLegend(GraphMd);
        AppendSplitLegend(GraphMd, Snapshot.AssetName);

        RenderGraphBody(GraphMd, Graph);

        const FString GraphFilePath = GraphsDir / FileName;
        const bool bGraphOk = FFileHelper::SaveStringToFile(
            SanitizeForUtf8(GraphMd), *GraphFilePath,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

        if (bGraphOk) bAtLeastOne = true;
        else          bAllGraphFilesOk = false;

        UE_LOG(LogTemp, Log,
            TEXT("BPReader: WriteToMarkdownSplit %s — %d chars, %d lines"),
            *GraphFilePath, GraphMd.Len(), CountLinesLocal(GraphMd));
    }

    if (!bAtLeastOne) return false;

    const bool bIndexOk = FFileHelper::SaveStringToFile(
        SanitizeForUtf8(Index), *IndexFilePath,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

    UE_LOG(LogTemp, Log,
        TEXT("BPReader: WriteToMarkdownSplit index %s — %d chars, %d graphs"),
        *IndexFilePath, Index.Len(), Snapshot.Graphs.Num());

    return bIndexOk && bAllGraphFilesOk;
}