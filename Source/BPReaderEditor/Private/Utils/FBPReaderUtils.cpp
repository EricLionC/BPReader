#include "Utils/FBPReaderUtils.h"
#include "EdGraphSchema_K2.h"
#include "EdGraphNode_Comment.h"
#include "Engine/LatentActionManager.h"
#include "K2Node_Knot.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

FString FBPReaderUtils::EscapeMdCell(const FString& In)
{
    return In.Replace(TEXT("|"), TEXT("\\|")).Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
}

FString FBPReaderUtils::SanitizeForUtf8(const FString& In)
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

int32 FBPReaderUtils::CountLinesLocal(const FString& In)
{
    if (In.IsEmpty()) return 0;
    int32 Lines = 1;
    for (const TCHAR C : In)
    {
        if (C == TEXT('\n')) ++Lines;
    }
    return Lines;
}

bool FBPReaderUtils::SaveText(const FString& Content, const FString& FilePath)
{
    IPlatformFile& PF = FPlatformFileManager::Get().GetPlatformFile();
    const FString Dir = FPaths::GetPath(FilePath);
    if (!PF.DirectoryExists(*Dir)) PF.CreateDirectoryTree(*Dir);
    return FFileHelper::SaveStringToFile(SanitizeForUtf8(Content), *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

FString FBPReaderUtils::TrimPinGuidSuffix(const FString& PinName)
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

FString FBPReaderUtils::TypeToDisplay(const FEdGraphPinType& Type)
{
    if (Type.IsMap())
    {
        FEdGraphPinType KeyPinType;
        KeyPinType.PinCategory = Type.PinCategory;
        KeyPinType.PinSubCategory = Type.PinSubCategory;
        KeyPinType.PinSubCategoryObject = Type.PinSubCategoryObject;
        KeyPinType.ContainerType = EPinContainerType::None;

        const FString KeyStr = (KeyPinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
            ? FString(TEXT("any")) : TypeToDisplay(KeyPinType);

        FEdGraphPinType ValuePinType;
        ValuePinType.PinCategory = Type.PinValueType.TerminalCategory;
        ValuePinType.PinSubCategory = Type.PinValueType.TerminalSubCategory;
        ValuePinType.PinSubCategoryObject = Type.PinValueType.TerminalSubCategoryObject;

        const FString ValueStr = (ValuePinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
            ? FString(TEXT("any")) : TypeToDisplay(ValuePinType);

        return FString::Printf(TEXT("map<%s, %s>"), *KeyStr, *ValueStr);
    }

    FEdGraphPinType BaseType = Type;
    BaseType.ContainerType = EPinContainerType::None;
    FString TypeStr = UEdGraphSchema_K2::TypeToText(BaseType).ToString();
    if (Type.PinSubCategoryObject.IsValid())
    {
        UObject* SubObj = Type.PinSubCategoryObject.Get();
        if (SubObj)
        {
            if (SubObj->IsA<UEnum>()) TypeStr = FString::Printf(TEXT("enum<%s>"), *SubObj->GetName());
            else if (SubObj->IsA<UScriptStruct>()) TypeStr = FString::Printf(TEXT("struct<%s>"), *SubObj->GetName());
            else TypeStr = FString::Printf(TEXT("%s<%s>"), *Type.PinCategory.ToString(), *SubObj->GetName());
        }
    }

    if (Type.IsArray()) TypeStr = FString::Printf(TEXT("array<%s>"), *TypeStr);
    else if (Type.IsSet()) TypeStr = FString::Printf(TEXT("set<%s>"), *TypeStr);

    return TypeStr;
}

bool FBPReaderUtils::IsServiceNode(UEdGraphNode* Node)
{
    if (!Node) return true;
    if (Node->IsA<UEdGraphNode_Comment>()) return true;
    if (!Node->IsNodeEnabled()) return true;

    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Struct &&
            Pin->PinType.PinSubCategoryObject == FLatentActionInfo::StaticStruct())
        {
            return true;
        }
    }
    return false;
}

bool FBPReaderUtils::HasAnyExecPin(UEdGraphNode* Node)
{
    if (!Node) return false;
    for (UEdGraphPin* Pin : Node->Pins)
    {
        if (Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) return true;
    }
    return false;
}

void FBPReaderUtils::ResolveLinkedPins(UEdGraphPin* Pin, TArray<UEdGraphPin*>& OutResolved, TSet<UEdGraphPin*>& Visited)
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
                    ResolveLinkedPins(KnotPin, OutResolved, Visited);
                }
            }
        }
        else
        {
            OutResolved.Add(Linked);
        }
    }
}

FString FBPReaderUtils::CompactNodeClass(const FString& In)
{
    static const TMap<FString, FString> Map = {
        {TEXT("K2Node_Event"), TEXT("Event")}, {TEXT("K2Node_CustomEvent"), TEXT("CustomEvent")},
        {TEXT("K2Node_FunctionEntry"), TEXT("FuncEntry")}, {TEXT("K2Node_FunctionResult"), TEXT("FuncResult")},
        {TEXT("K2Node_CallFunction"), TEXT("FuncCall")}, {TEXT("K2Node_CallArrayFunction"), TEXT("ArrFunc")},
        {TEXT("K2Node_VariableSet"), TEXT("VarSet")}, {TEXT("K2Node_VariableGet"), TEXT("VarGet")},
        {TEXT("K2Node_IfThenElse"), TEXT("Branch")}, {TEXT("K2Node_MacroInstance"), TEXT("Macro")},
        {TEXT("K2Node_MathExpression"), TEXT("MathExpr")}, {TEXT("K2Node_PromotableOperator"), TEXT("Op")},
        {TEXT("K2Node_CommutativeAssociativeBinaryOperator"), TEXT("BinOp")}, {TEXT("K2Node_Message"), TEXT("Msg")},
        {TEXT("K2Node_DynamicCast"), TEXT("Cast")}, {TEXT("K2Node_Knot"), TEXT("Knot")},
        {TEXT("K2Node_SpawnActorFromClass"), TEXT("Spawn")}, {TEXT("K2Node_GetDataTableRow"), TEXT("DTRow")},
        {TEXT("K2Node_Select"), TEXT("Select")}, {TEXT("K2Node_Self"), TEXT("Self")},
        {TEXT("K2Node_Tunnel"), TEXT("Tunnel")}, {TEXT("K2Node_AddComponent"), TEXT("AddComp")},
        {TEXT("K2Node_GetArrayItem"), TEXT("ArrGet")}, {TEXT("K2Node_MapForEach"), TEXT("MapIter")},
        {TEXT("K2Node_MakeArray"), TEXT("MakeArr")}, {TEXT("K2Node_MakeStruct"), TEXT("MakeStruct")},
        {TEXT("K2Node_BreakStruct"), TEXT("BreakStruct")}, {TEXT("K2Node_EnumEquality"), TEXT("EnumEq")},
        {TEXT("K2Node_EnumInequality"), TEXT("EnumNeq")}, {TEXT("K2Node_AddDelegate"), TEXT("AddDel")},
        {TEXT("K2Node_ComponentBoundEvent"), TEXT("CompEvent")}, {TEXT("K2Node_Composite"), TEXT("Composite")},
        {TEXT("K2Node_AIMoveTo"), TEXT("AIMove")}, {TEXT("K2Node_SwitchEnum"), TEXT("SwitchEnum")},
        {TEXT("K2Node_SwitchString"), TEXT("SwitchStr")}, {TEXT("K2Node_SwitchInteger"), TEXT("SwitchInt")},
    };
    if (const FString* Found = Map.Find(In)) return *Found;
    if (In.StartsWith(TEXT("K2Node_"))) return In.RightChop(7);
    return In;
}

FString FBPReaderUtils::CompactType(const FString& In)
{
    FString S = In;
    S.TrimStartAndEndInline();
    if (S.IsEmpty()) return S;

    if (S == TEXT("Float (double-precision)")) return TEXT("double");
    if (S == TEXT("Float (single-precision)")) return TEXT("float");
    if (S == TEXT("Integer")) return TEXT("int");
    if (S == TEXT("Boolean")) return TEXT("bool");

    auto WrapMatch = [](const FString& S, const TCHAR* Prefix) -> bool {
        const int32 PrefixLen = FCString::Strlen(Prefix);
        return S.StartsWith(Prefix) && S.EndsWith(TEXT(">")) && S.Len() > PrefixLen + 1;
        };

    if (WrapMatch(S, TEXT("object<"))) return CompactType(S.Mid(7, S.Len() - 8));
    if (WrapMatch(S, TEXT("struct<"))) return CompactType(S.Mid(7, S.Len() - 8));
    if (WrapMatch(S, TEXT("enum<")))   return CompactType(S.Mid(5, S.Len() - 6));
    if (WrapMatch(S, TEXT("array<")))  return CompactType(S.Mid(6, S.Len() - 7)) + TEXT("[]");
    if (WrapMatch(S, TEXT("set<")))    return CompactType(S.Mid(4, S.Len() - 5)) + TEXT("{}");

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
            else if (Depth == 0 && C == TEXT(',') && Inner[i + 1] == TEXT(' ')) { SepIdx = i; break; }
        }
        if (SepIdx != INDEX_NONE)
        {
            return TEXT("map<") + CompactType(Inner.Left(SepIdx)) + TEXT(", ") + CompactType(Inner.Mid(SepIdx + 2)) + TEXT(">");
        }
    }
    return S;
}

bool FBPReaderUtils::IsTrivialDefault(const FBPReaderPinInfo& Pin)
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

bool FBPReaderUtils::IsEnumPlaceholder(const FBPReaderEnumValue& V)
{
    if (!V.DisplayName.Contains(TEXT(" "))) return false;
    return V.DisplayName.Replace(TEXT(" "), TEXT("")) == V.EntryName;
}