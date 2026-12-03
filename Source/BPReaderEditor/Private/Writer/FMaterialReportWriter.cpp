#include "Writer/FMaterialReportWriter.h"
#include "Utils/FBPReaderUtils.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace
{
    void RenderSettings(FString& Out, const FMaterialSnapshot& S)
    {
        Out += TEXT("## Settings\n\n");
        if (S.bIsInstance)
        {
            Out += FString::Printf(TEXT("- Parent: `%s`\n"), *FBPReaderUtils::EscapeMdCell(S.ParentPath));
            Out += TEXT("- Settings below are inherited from the parent material.\n\n");
        }
        Out += FString::Printf(TEXT("- Domain: %s\n- Blend Mode: %s\n- Shading Model: %s\n- Two Sided: %s\n"),
            *FBPReaderUtils::EscapeMdCell(S.Domain), *FBPReaderUtils::EscapeMdCell(S.BlendMode), *FBPReaderUtils::EscapeMdCell(S.ShadingModel), S.bTwoSided ? TEXT("true") : TEXT("false"));
        if (S.UsageFlags.Num() > 0) Out += FString::Printf(TEXT("- Usage: %s\n"), *FBPReaderUtils::EscapeMdCell(FString::Join(S.UsageFlags, TEXT(", "))));
        Out += TEXT("\n");
    }

    void RenderParameters(FString& Out, const FMaterialSnapshot& S)
    {
        Out += TEXT("## Parameters\n\n");
        if (S.bIsInstance) Out += TEXT("_For instances: inherited parameters are listed with their parent defaults; overrides follow with Override = yes._\n\n");

        if (S.Scalars.Num() > 0)
        {
            Out += TEXT("### Scalars\n\n| Name | Value | Override |\n|------|-------|----------|\n");
            for (const FMaterialParamScalar& P : S.Scalars) Out += FString::Printf(TEXT("| %s | %s | %s |\n"), *FBPReaderUtils::EscapeMdCell(P.Name), *FString::SanitizeFloat(P.Value), P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            Out += TEXT("\n");
        }
        if (S.Vectors.Num() > 0)
        {
            Out += TEXT("### Vectors\n\n| Name | R | G | B | A | Override |\n|------|---|---|---|---|----------|\n");
            for (const FMaterialParamVector& P : S.Vectors) Out += FString::Printf(TEXT("| %s | %.4f | %.4f | %.4f | %.4f | %s |\n"), *FBPReaderUtils::EscapeMdCell(P.Name), P.Value.R, P.Value.G, P.Value.B, P.Value.A, P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            Out += TEXT("\n");
        }
        if (S.Textures.Num() > 0)
        {
            Out += TEXT("### Textures\n\n| Name | Asset | Override |\n|------|-------|----------|\n");
            for (const FMaterialParamTexture& P : S.Textures) Out += FString::Printf(TEXT("| %s | `%s` | %s |\n"), *FBPReaderUtils::EscapeMdCell(P.Name), *FBPReaderUtils::EscapeMdCell(P.TexturePath), P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            Out += TEXT("\n");
        }
        if (S.Switches.Num() > 0)
        {
            Out += TEXT("### Static Switches\n\n| Name | Value | Override |\n|------|-------|----------|\n");
            for (const FMaterialParamSwitch& P : S.Switches) Out += FString::Printf(TEXT("| %s | %s | %s |\n"), *FBPReaderUtils::EscapeMdCell(P.Name), P.bValue ? TEXT("true") : TEXT("false"), P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            Out += TEXT("\n");
        }
        if (S.Scalars.Num() + S.Vectors.Num() + S.Textures.Num() + S.Switches.Num() == 0) Out += TEXT("_(no parameters)_\n\n");
    }

    void AppendExprLegend(FString& Out)
    {
        Out += TEXT("_Legend: expressions are `CompactClass [ShortId]` (`MaterialExpressionMultiply` → `Multiply`). Input lines `in <Name> ← <Src>.<OutIdx>[.<Mask>]` point from the consumer to the source — materials store links on the input side (reverse of Blueprint links). Output index 0 = first output of the source (function calls have several). `Material Output` is the root node; its inputs are the final material attributes (BaseColor, Metallic, Normal...). Constant properties are listed as `<Prop> = <value>` (asset paths for object references); trivial zero literals are omitted._\n\n");
    }

    void RenderExpressions(FString& Out, const FMaterialSnapshot& S)
    {
        Out += FString::Printf(TEXT("## Expression Graph (%d)\n\n"), S.Expressions.Num());
        AppendExprLegend(Out);

        for (const FMaterialExpressionInfo& E : S.Expressions)
        {
            Out += FString::Printf(TEXT("#### **%s** [%s]%s\n"), *E.CompactClass, *E.Id, E.Desc.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" — %s"), *FBPReaderUtils::EscapeMdCell(E.Desc)));
            for (const FMaterialLiteral& L : E.Literals) Out += FString::Printf(TEXT("  - %s = %s\n"), *L.Name, *L.Value);
            for (const FMaterialLink& L : E.Inputs) Out += FString::Printf(TEXT("  - in %s ← %s.%d%s\n"), *L.InputName, *L.SourceId, L.SourceOutputIndex, L.Mask.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(".%s"), *L.Mask));
            if (E.Literals.Num() == 0 && E.Inputs.Num() == 0) Out += TEXT("  - *(no inputs, no constants)*\n");
            Out += TEXT("\n");
        }
    }

    void RenderExpressionList(FString& Out, const FMaterialSnapshot& S)
    {
        Out += FString::Printf(TEXT("## Expressions (%d)\n\n"), S.Expressions.Num());
        Out += FString::Printf(TEXT("_Full graph with connections: `%s/Expressions.md`._\n\n"), *S.AssetName);
        for (const FMaterialExpressionInfo& E : S.Expressions) Out += FString::Printf(TEXT("- **%s** [%s]%s\n"), *E.CompactClass, *E.Id, E.Desc.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" — %s"), *FBPReaderUtils::EscapeMdCell(E.Desc)));
        Out += TEXT("\n");
    }
}

bool FMaterialReportWriter::WriteToMarkdown(const FMaterialSnapshot& S, const FString& OutputFilePath)
{
    FString Md = FString::Printf(TEXT("# Material: %s\n\n"), *S.AssetName);
    if (S.bIsInstance) Md += TEXT("_Material Instance. Expression graph lives in the parent asset._\n\n");
    RenderSettings(Md, S);
    RenderParameters(Md, S);
    if (!S.bIsInstance) RenderExpressions(Md, S);
    return FBPReaderUtils::SaveText(Md, OutputFilePath);
}

bool FMaterialReportWriter::WriteToMarkdownSplit(const FMaterialSnapshot& S, const FString& IndexFilePath)
{
    const FString IndexDir = FPaths::GetPath(IndexFilePath);
    const FString SubDir = IndexDir / S.AssetName;

    FString Index = FString::Printf(TEXT("# Material: %s\n\n"), *S.AssetName);
    if (S.bIsInstance) Index += FString::Printf(TEXT("_Material Instance of `%s`. Instances have no expression graph._\n\n"), *S.ParentPath);
    else Index += FString::Printf(TEXT("This is the INDEX of a split export. Full expression graph: `%s/Expressions.md`.\n\n"), *S.AssetName);

    RenderSettings(Index, S);
    RenderParameters(Index, S);

    if (!S.bIsInstance)
    {
        RenderExpressionList(Index, S);
        FString GraphMd = FString::Printf(TEXT("# %s — Expression Graph\n\nPart of split export. Index file: `../%s.md`.\n\n"), *S.AssetName, *S.AssetName);
        AppendExprLegend(GraphMd);
        RenderExpressions(GraphMd, S);
        if (!FBPReaderUtils::SaveText(GraphMd, SubDir / TEXT("Expressions.md"))) return false;
    }
    return FBPReaderUtils::SaveText(Index, IndexFilePath);
}

bool FMaterialReportWriter::WriteToJson(const FMaterialSnapshot& S, const FString& OutputFilePath)
{
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetStringField(TEXT("AssetName"), S.AssetName);
    Root->SetBoolField(TEXT("bIsInstance"), S.bIsInstance);
    if (!S.ParentPath.IsEmpty()) Root->SetStringField(TEXT("ParentPath"), S.ParentPath);
    Root->SetStringField(TEXT("Domain"), S.Domain);
    Root->SetStringField(TEXT("BlendMode"), S.BlendMode);
    Root->SetStringField(TEXT("ShadingModel"), S.ShadingModel);
    Root->SetBoolField(TEXT("bTwoSided"), S.bTwoSided);
    if (S.UsageFlags.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FString& F : S.UsageFlags) Arr.Add(MakeShared<FJsonValueString>(F));
        Root->SetArrayField(TEXT("UsageFlags"), Arr);
    }

    auto ParamToJson = [](const FString& Name, bool bOverridden) {
        TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("Name"), Name);
        if (bOverridden) O->SetBoolField(TEXT("bOverridden"), true);
        return O;
        };

    TArray<TSharedPtr<FJsonValue>> ScalarsArr, VectorsArr, TexturesArr, SwitchesArr;
    for (const FMaterialParamScalar& P : S.Scalars) { TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden); O->SetNumberField(TEXT("Value"), P.Value); ScalarsArr.Add(MakeShared<FJsonValueObject>(O)); }
    for (const FMaterialParamVector& P : S.Vectors) { TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden); O->SetNumberField(TEXT("R"), P.Value.R); O->SetNumberField(TEXT("G"), P.Value.G); O->SetNumberField(TEXT("B"), P.Value.B); O->SetNumberField(TEXT("A"), P.Value.A); VectorsArr.Add(MakeShared<FJsonValueObject>(O)); }
    for (const FMaterialParamTexture& P : S.Textures) { TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden); O->SetStringField(TEXT("TexturePath"), P.TexturePath); TexturesArr.Add(MakeShared<FJsonValueObject>(O)); }
    for (const FMaterialParamSwitch& P : S.Switches) { TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden); O->SetBoolField(TEXT("Value"), P.bValue); SwitchesArr.Add(MakeShared<FJsonValueObject>(O)); }

    Root->SetArrayField(TEXT("Scalars"), ScalarsArr);
    Root->SetArrayField(TEXT("Vectors"), VectorsArr);
    Root->SetArrayField(TEXT("Textures"), TexturesArr);
    Root->SetArrayField(TEXT("StaticSwitches"), SwitchesArr);

    if (!S.bIsInstance)
    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FMaterialExpressionInfo& E : S.Expressions)
        {
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetStringField(TEXT("Id"), E.Id);
            O->SetStringField(TEXT("Class"), E.ClassName);
            if (!E.Desc.IsEmpty()) O->SetStringField(TEXT("Desc"), E.Desc);
            if (E.bIsRoot) O->SetBoolField(TEXT("bIsRoot"), true);

            if (E.Literals.Num() > 0) {
                TArray<TSharedPtr<FJsonValue>> Lits;
                for (const FMaterialLiteral& L : E.Literals) { TSharedRef<FJsonObject> LO = MakeShared<FJsonObject>(); LO->SetStringField(TEXT("Name"), L.Name); LO->SetStringField(TEXT("Value"), L.Value); Lits.Add(MakeShared<FJsonValueObject>(LO)); }
                O->SetArrayField(TEXT("Literals"), Lits);
            }
            if (E.Inputs.Num() > 0) {
                TArray<TSharedPtr<FJsonValue>> Ins;
                for (const FMaterialLink& L : E.Inputs) { TSharedRef<FJsonObject> LO = MakeShared<FJsonObject>(); LO->SetStringField(TEXT("InputName"), L.InputName); LO->SetStringField(TEXT("Source"), L.SourceId); LO->SetNumberField(TEXT("OutputIndex"), L.SourceOutputIndex); if (!L.Mask.IsEmpty()) LO->SetStringField(TEXT("Mask"), L.Mask); Ins.Add(MakeShared<FJsonValueObject>(LO)); }
                O->SetArrayField(TEXT("Inputs"), Ins);
            }
            Arr.Add(MakeShared<FJsonValueObject>(O));
        }
        Root->SetArrayField(TEXT("Expressions"), Arr);
    }

    FString OutputString;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
    FJsonSerializer::Serialize(Root, Writer);
    return FBPReaderUtils::SaveText(OutputString, OutputFilePath);
}