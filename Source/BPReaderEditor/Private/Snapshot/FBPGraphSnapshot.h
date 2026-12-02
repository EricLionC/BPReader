// Copyright (c) 2025. All Rights Reserved.
// BPReader — Editor-only plugin for exporting Blueprint graphs.

#pragma once

#include "CoreMinimal.h"
#include "FBPGraphSnapshot.generated.h"

UENUM()
enum class EBPReaderPinDirection : uint8
{
    Input = 0,
    Output = 1
};

UENUM()
enum class EBPReaderPinKind : uint8
{
    Exec = 0,
    Data = 1,
    Delegate = 2,
    Unknown = 3
};

UENUM()
enum class EBPReaderLiteralKind : uint8
{
    None = 0,
    Bool = 1,
    Int = 2,
    Float = 3,
    String = 4,
    Name = 5,
    Text = 6,
    Vector = 7,
    Rotator = 8,
    Transform = 9,
    Object = 10,
    Class = 11,
    Enum = 12,
    Struct = 13,
    Other = 14
};

USTRUCT()
struct FBPReaderLiteral
{
    GENERATED_BODY()

    UPROPERTY()
    EBPReaderLiteralKind Kind = EBPReaderLiteralKind::None;

    UPROPERTY()
    FString RawDisplayString;

    UPROPERTY()
    bool bBoolValue = false;

    UPROPERTY()
    int64 IntValue = 0;

    UPROPERTY()
    double FloatValue = 0.0;

    UPROPERTY()
    FString StringValue;

    UPROPERTY()
    FString TypeName;

    UPROPERTY()
    TMap<FString, FString> Fields;

    bool IsSet() const { return Kind != EBPReaderLiteralKind::None; }
};

USTRUCT()
struct FBPReaderPinRef
{
    GENERATED_BODY()

    UPROPERTY()
    FString NodeId;

    UPROPERTY()
    FString NodeTitle;

    UPROPERTY()
    FString PinId;

    UPROPERTY()
    FString PinName;
};

USTRUCT()
struct FBPReaderPinInfo
{
    GENERATED_BODY()

    UPROPERTY()
    FString PinId;

    UPROPERTY()
    FString PinName;

    UPROPERTY()
    FString PinFriendlyName;

    UPROPERTY()
    EBPReaderPinDirection Direction = EBPReaderPinDirection::Input;

    UPROPERTY()
    EBPReaderPinKind Kind = EBPReaderPinKind::Unknown;

    UPROPERTY()
    FString PinTypeCategory;

    UPROPERTY()
    FString PinTypeSubCategory;

    UPROPERTY()
    FString PinTypeObjectName;

    // Человеко-читаемый тип с учётом контейнеров и подтипов:
    //   bool, int, real, FString, object<Actor>, enum<eTeams>,
    //   struct<Vector>, array<object<Actor>>, set<int>, map<FString, int>
    UPROPERTY()
    FString PinTypeDisplay;

    UPROPERTY()
    bool bIsArray = false;

    UPROPERTY()
    bool bIsSet = false;

    UPROPERTY()
    bool bIsMap = false;

    UPROPERTY()
    bool bIsReference = false;

    UPROPERTY()
    bool bIsConst = false;

    UPROPERTY()
    bool bIsHidden = false;

    // FIX #4: связи теперь живут только на OUTPUT-пинах. Для входного пина
    // этот флаг по-прежнему показывает «пин подключён», а источник значения
    // ищется по LinkedTo соответствующего выходного пина (связь симметрична).
    UPROPERTY()
    bool bIsLinked = false;

    UPROPERTY()
    FBPReaderLiteral Literal;

    // FIX #4: заполняется только для output-пинов (см. комментарий в CollectPin).
    UPROPERTY()
    TArray<FBPReaderPinRef> LinkedTo;
};

USTRUCT()
struct FBPReaderNodeInfo
{
    GENERATED_BODY()

    UPROPERTY()
    FString NodeId;

    UPROPERTY()
    FString NodeGuid;

    UPROPERTY()
    FString NodeClass;

    UPROPERTY()
    FString NodeTitle;

    UPROPERTY()
    FString NodeComment;

    UPROPERTY()
    int32 NodePosX = 0;

    UPROPERTY()
    int32 NodePosY = 0;

    UPROPERTY()
    int32 NodeWidth = 0;

    UPROPERTY()
    int32 NodeHeight = 0;

    UPROPERTY()
    bool bIsEntryPoint = false;

    UPROPERTY()
    bool bIsDisabled = false;

    UPROPERTY()
    bool bIsPure = false;

    UPROPERTY()
    bool bIsLatent = false;

    UPROPERTY()
    FString FunctionReference;

    UPROPERTY()
    FString EventReference;

    UPROPERTY()
    FString VariableReference;

    UPROPERTY()
    TArray<FBPReaderPinInfo> Pins;
};

// ─── Exec Flow (дерево) ─────────────────────────────────────────────────────
// ВАЖНО: FBPReaderExecStep и FBPReaderExecFlow объявлены ДО FBPReaderGraphInfo,
// потому что граф содержит TArray<FBPReaderExecStep> (PureDataFlowRoots).
USTRUCT()
struct FBPReaderExecStep
{
    GENERATED_BODY()

    UPROPERTY()
    FString NodeId;

    UPROPERTY()
    FString NodeTitle;

    UPROPERTY()
    FString NodeClass;

    // Имя exec-пина родителя (для Exec Flow) или data-пина родителя (для Pure Data Flow).
    UPROPERTY()
    FString EntryPinName;

    UPROPERTY()
    bool bIsReference = false;

    // FIX #3: различение типов ref — раньше и цикл, и merge давали одинаковый
    // bIsReference, и LLM не могла отличить «цикл возвращается сюда» от
    // «поддерево уже раскрыто выше». Теперь:
    //   bIsCycleRef — back-edge: узел уже лежит на текущем пути (цикл);
    //   bIsMergeRef — узел полностью раскрыт в другой ветке (merge-точка),
    //                 полное поддерево находится выше по файлу.
    // bIsReference сохраняется как «обобщённый» маркер: true в обоих случаях,
    // для совместимости с существующими парсерами.
    UPROPERTY()
    bool bIsCycleRef = false;

    UPROPERTY()
    bool bIsMergeRef = false;

    // FIX #5: терминал Pure Data Flow. Нода импурная (имеет exec-пины) и является
    // потребителем значения — в pure-flow она НЕ раскрывается, дети не обходятся.
    // Для шагов Exec Flow всегда false.
    UPROPERTY()
    bool bIsExecTerminal = false;

    // ВАЖНО: не UPROPERTY из-за ограничения UHT на рекурсивные USTRUCT через TArray.
    // JSON сериализуется вручную через FJsonObject в FBPReportWriter.
    TArray<FBPReaderExecStep> Children;
};

USTRUCT()
struct FBPReaderExecFlow
{
    GENERATED_BODY()

    UPROPERTY()
    FString FlowName;

    UPROPERTY()
    FString StartNodeId;

    UPROPERTY()
    TArray<FBPReaderExecStep> Steps;
};

// ─── Переменные графа (локальные / параметры / возвраты) ────────────────────
USTRUCT()
struct FBPReaderGraphVariableInfo
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString Type;

    UPROPERTY()
    FString DefaultValue;

    UPROPERTY()
    FString Category;

    // Дублируют информацию из Type — для удобства машинного парсинга без
    // разбора строки. В JSON выводятся только когда true.
    UPROPERTY()
    bool bIsArray = false;

    UPROPERTY()
    bool bIsSet = false;

    UPROPERTY()
    bool bIsMap = false;
};

USTRUCT()
struct FBPReaderGraphInfo
{
    GENERATED_BODY()

    UPROPERTY()
    FString GraphId;

    UPROPERTY()
    FString GraphGuid;

    UPROPERTY()
    FString GraphName;

    UPROPERTY()
    FString GraphClass;

    // "Ubergraph", "Function", "Macro", "Composite", "Unknown".
    // FIX Composite: BoundGraph коллапс-нод не живёт в основных массивах
    // Blueprint, поэтому раньше графы коллапсов вообще не экспортировались.
    // Теперь они добавляются как отдельные графы с GraphType = "Composite".
    UPROPERTY()
    FString GraphType;

    // Signature (для Function / Macro): входные параметры, локальные переменные, возвраты
    UPROPERTY()
    TArray<FBPReaderGraphVariableInfo> Parameters;

    UPROPERTY()
    TArray<FBPReaderGraphVariableInfo> LocalVariables;

    UPROPERTY()
    TArray<FBPReaderGraphVariableInfo> ReturnValues;

    // Pure data flow — для функций/макросов без exec-пинов.
    UPROPERTY()
    TArray<FBPReaderExecStep> PureDataFlowRoots;

    UPROPERTY()
    TArray<FBPReaderNodeInfo> Nodes;
};

// ─── Переменные Blueprint ────────────────────────────────────────────────────
USTRUCT()
struct FBPReaderVariableInfo
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    FString FriendlyName;

    UPROPERTY()
    FString Type;

    UPROPERTY()
    FString DefaultValue;

    UPROPERTY()
    FString Category;

    UPROPERTY()
    bool bInstanceEditable = false;

    UPROPERTY()
    bool bBlueprintReadOnly = false;

    UPROPERTY()
    bool bExposeOnSpawn = false;

    // ВНИМАНИЕ: сейчас заполняется из CPF_Protected, что не совсем корректно —
    // Protected ≠ Private. Оставлено как есть до отдельного фикса.
    UPROPERTY()
    bool bPrivate = false;

    UPROPERTY()
    bool bReplicated = false;

    UPROPERTY()
    bool bIsArray = false;

    UPROPERTY()
    bool bIsSet = false;

    UPROPERTY()
    bool bIsMap = false;

    FString GetFlagsString() const
    {
        TArray<FString> Flags;
        if (bInstanceEditable)  Flags.Add(TEXT("Edit"));
        if (bBlueprintReadOnly) Flags.Add(TEXT("BlueprintReadOnly"));
        if (bExposeOnSpawn)     Flags.Add(TEXT("ExposeOnSpawn"));
        if (bPrivate)           Flags.Add(TEXT("Private"));
        if (bReplicated)        Flags.Add(TEXT("Replicated"));
        return FString::Join(Flags, TEXT(", "));
    }
};

// ─── Enums, использованные в ассете ─────────────────────────────────────────
// Улучшение: помимо display-name'ов храним entry-name'ы. Это позволяет:
//   1. Связать литерал в графе (TraceTypeQuery3) с осмысленным именем (SpawnUnit);
//   2. Отфильтровать placeholder'ы (Trace Type Query 4..64), которые движок
//      генерирует из C++-enum'ов без UMETA(DisplayName) — они не несут смысла.
// Связка: EntryName = то, что видно на пине/в литерале; DisplayName = то, что
// показывает UEnum::GetDisplayNameTextByIndex.
USTRUCT()
struct FBPReaderEnumValue
{
    GENERATED_BODY()

    // Имя entry в UEnum (TraceTypeQuery3, TeamA, NewEnumerator0…).
    UPROPERTY()
    FString EntryName;

    // Человеческое display-name (SpawnUnit, TeamA, Planing…). Может совпадать
    // с EntryName для C++-enum'ов без UMETA.
    UPROPERTY()
    FString DisplayName;
};

USTRUCT()
struct FBPReaderEnumInfo
{
    GENERATED_BODY()

    UPROPERTY()
    FString Name;

    UPROPERTY()
    TArray<FBPReaderEnumValue> Values;
};

USTRUCT()
struct FBPReaderSnapshot
{
    GENERATED_BODY()

    UPROPERTY()
    FString AssetPath;

    UPROPERTY()
    FString AssetName;

    UPROPERTY()
    FString ParentClassName;

    UPROPERTY()
    FString GeneratedAtIso;

    UPROPERTY()
    FString EngineVersion;

    UPROPERTY()
    FString PluginVersion;

    UPROPERTY()
    TArray<FBPReaderVariableInfo> Variables;

    UPROPERTY()
    TArray<FBPReaderGraphInfo> Graphs;

    UPROPERTY()
    TArray<FBPReaderExecFlow> ExecFlows;

    // Постпроход: enum'ы, встреченные в типах переменных, параметров, локальных,
    // возвратов и пинов. Сортированы по имени; значения — пары Entry/Display.
    UPROPERTY()
    TArray<FBPReaderEnumInfo> Enums;
};