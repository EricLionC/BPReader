#include "Writer/FMaterialReportWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

namespace
{
    FString EscapeMdCell(const FString& In)
    {
        return In.Replace(TEXT("|"), TEXT("\\|")).Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
    }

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

    int32 CountLinesLocal(const FString& In)
    {
        if (In.IsEmpty()) return 0;
        int32 Lines = 1;
        for (const TCHAR C : In) if (C == TEXT('\n')) ++Lines;
        return Lines;
    }

    bool SaveText(const FString& Content, const FString& FilePath)
    {
        IPlatformFile& PF = FPlatformFileManager::Get().GetPlatformFile();
        const FString Dir = FPaths::GetPath(FilePath);
        if (!PF.DirectoryExists(*Dir)) PF.CreateDirectoryTree(*Dir);
        return FFileHelper::SaveStringToFile(SanitizeForUtf8(Content), *FilePath,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }

    // ── Settings ──
    void RenderSettings(FString& Out, const FMaterialSnapshot& S)
    {
        Out += TEXT("## Settings\n\n");

        if (S.bIsInstance)
        {
            Out += FString::Printf(TEXT("- Parent: `%s`\n"), *EscapeMdCell(S.ParentPath));
            Out += TEXT("- Settings below are inherited from the parent material.\n\n");
        }

        Out += FString::Printf(TEXT("- Domain: %s\n"), *EscapeMdCell(S.Domain));
        Out += FString::Printf(TEXT("- Blend Mode: %s\n"), *EscapeMdCell(S.BlendMode));
        Out += FString::Printf(TEXT("- Shading Model: %s\n"), *EscapeMdCell(S.ShadingModel));
        Out += FString::Printf(TEXT("- Two Sided: %s\n"), S.bTwoSided ? TEXT("true") : TEXT("false"));
        if (S.UsageFlags.Num() > 0)
        {
            Out += FString::Printf(TEXT("- Usage: %s\n"), *EscapeMdCell(FString::Join(S.UsageFlags, TEXT(", "))));
        }
        Out += TEXT("\n");
    }

    // ── Parameters ──
    void RenderParameters(FString& Out, const FMaterialSnapshot& S)
    {
        Out += TEXT("## Parameters\n\n");
        if (S.bIsInstance)
        {
            Out += TEXT("_For instances: inherited parameters are listed with their parent defaults; overrides follow with Override = yes._\n\n");
        }

        if (S.Scalars.Num() > 0)
        {
            Out += TEXT("### Scalars\n\n| Name | Value | Override |\n|------|-------|----------|\n");
            for (const FMaterialParamScalar& P : S.Scalars)
            {
                Out += FString::Printf(TEXT("| %s | %s | %s |\n"),
                    *EscapeMdCell(P.Name), *FString::SanitizeFloat(P.Value),
                    P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            }
            Out += TEXT("\n");
        }

        if (S.Vectors.Num() > 0)
        {
            Out += TEXT("### Vectors\n\n| Name | R | G | B | A | Override |\n|------|---|---|---|---|----------|\n");
            for (const FMaterialParamVector& P : S.Vectors)
            {
                Out += FString::Printf(TEXT("| %s | %.4f | %.4f | %.4f | %.4f | %s |\n"),
                    *EscapeMdCell(P.Name), P.Value.R, P.Value.G, P.Value.B, P.Value.A,
                    P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            }
            Out += TEXT("\n");
        }

        if (S.Textures.Num() > 0)
        {
            Out += TEXT("### Textures\n\n| Name | Asset | Override |\n|------|-------|----------|\n");
            for (const FMaterialParamTexture& P : S.Textures)
            {
                Out += FString::Printf(TEXT("| %s | `%s` | %s |\n"),
                    *EscapeMdCell(P.Name), *EscapeMdCell(P.TexturePath),
                    P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            }
            Out += TEXT("\n");
        }

        if (S.Switches.Num() > 0)
        {
            Out += TEXT("### Static Switches\n\n| Name | Value | Override |\n|------|-------|----------|\n");
            for (const FMaterialParamSwitch& P : S.Switches)
            {
                Out += FString::Printf(TEXT("| %s | %s | %s |\n"),
                    *EscapeMdCell(P.Name), P.bValue ? TEXT("true") : TEXT("false"),
                    P.bOverridden ? TEXT("**yes**") : TEXT("—"));
            }
            Out += TEXT("\n");
        }

        if (S.Scalars.Num() + S.Vectors.Num() + S.Textures.Num() + S.Switches.Num() == 0)
        {
            Out += TEXT("_(no parameters)_\n\n");
        }
    }

    // ── Expression graph ──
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
            Out += FString::Printf(TEXT("#### **%s** [%s]%s\n"),
                E.bIsRoot ? *E.CompactClass : *E.CompactClass, *E.Id,
                E.Desc.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" — %s"), *EscapeMdCell(E.Desc)));

            for (const FMaterialLiteral& L : E.Literals)
            {
                Out += FString::Printf(TEXT("  - %s = %s\n"), *L.Name, *L.Value);
            }
            for (const FMaterialLink& L : E.Inputs)
            {
                Out += FString::Printf(TEXT("  - in %s ← %s.%d%s\n"),
                    *L.InputName, *L.SourceId, L.SourceOutputIndex,
                    L.Mask.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(".%s"), *L.Mask));
            }
            if (E.Literals.Num() == 0 && E.Inputs.Num() == 0)
            {
                Out += TEXT("  - *(no inputs, no constants)*\n");
            }
            Out += TEXT("\n");
        }
    }

    // One-per-line expression list for the split index.
    void RenderExpressionList(FString& Out, const FMaterialSnapshot& S)
    {
        Out += FString::Printf(TEXT("## Expressions (%d)\n\n"), S.Expressions.Num());
        Out += FString::Printf(TEXT("_Full graph with connections: `%s/Expressions.md`._\n\n"),
            *S.AssetName);

        for (const FMaterialExpressionInfo& E : S.Expressions)
        {
            Out += FString::Printf(TEXT("- **%s** [%s]%s\n"),
                *E.CompactClass, *E.Id,
                E.Desc.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" — %s"), *EscapeMdCell(E.Desc)));
        }
        Out += TEXT("\n");
    }
}

// ── Entire file ──
bool FMaterialReportWriter::WriteToMarkdown(const FMaterialSnapshot& S, const FString& OutputFilePath)
{
    FString Md = FString::Printf(TEXT("# Material: %s\n\n"), *S.AssetName);
    if (S.bIsInstance)
    {
        Md += TEXT("_Material Instance. Expression graph lives in the parent asset — export the parent for full node logic._\n\n");
    }

    RenderSettings(Md, S);
    RenderParameters(Md, S);

    // Instances have no expression graph of their own — skip the empty section.
    if (!S.bIsInstance)
    {
        RenderExpressions(Md, S);
    }

    const bool bOk = SaveText(Md, OutputFilePath);
    UE_LOG(LogTemp, Log, TEXT("BPReader: WriteToMarkdown(material) %s — %d chars, %d lines"),
        *OutputFilePath, Md.Len(), CountLinesLocal(Md));
    return bOk;
}

// ── As parts: index + Expressions ──
bool FMaterialReportWriter::WriteToMarkdownSplit(const FMaterialSnapshot& S, const FString& IndexFilePath)
{
    const FString IndexDir = FPaths::GetPath(IndexFilePath);
    const FString SubDir = IndexDir / S.AssetName;

    FString Index = FString::Printf(TEXT("# Material: %s\n\n"), *S.AssetName);
    if (S.bIsInstance)
    {
        Index += FString::Printf(TEXT("_Material Instance of `%s`. Instances have no expression graph of their own — export the parent asset for full node logic._\n\n"),
            *S.ParentPath);
    }
    else
    {
        Index += FString::Printf(TEXT("This is the INDEX of a split export. Full expression graph: `%s/Expressions.md`.\n\n"),
            *S.AssetName);
    }

    RenderSettings(Index, S);
    RenderParameters(Index, S);

    // Base materials: expression list in the index + full graph file.
    // Instances: no graph, no Expressions.md.
    if (!S.bIsInstance)
    {
        RenderExpressionList(Index, S);

        FString GraphMd = FString::Printf(TEXT("# %s — Expression Graph\n\n"), *S.AssetName);
        GraphMd += FString::Printf(TEXT("Part of split export. Index file: `../%s.md`.\n\n"), *S.AssetName);
        AppendExprLegend(GraphMd);
        RenderExpressions(GraphMd, S);

        if (!SaveText(GraphMd, SubDir / TEXT("Expressions.md")))
        {
            return false;
        }
    }

    const bool bIndexOk = SaveText(Index, IndexFilePath);
    UE_LOG(LogTemp, Log, TEXT("BPReader: WriteToMarkdownSplit(material) %s — index %d chars%s"),
        *IndexFilePath, Index.Len(),
        S.bIsInstance ? TEXT(" (instance, no graph)") : TEXT(""));

    return bIndexOk;
}

// ── JSON ──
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
    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FString& F : S.UsageFlags) Arr.Add(MakeShared<FJsonValueString>(F));
        if (Arr.Num() > 0) Root->SetArrayField(TEXT("UsageFlags"), Arr);
    }

    auto ParamToJson = [](const FString& Name, bool bOverridden)
        {
            TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetStringField(TEXT("Name"), Name);
            if (bOverridden) O->SetBoolField(TEXT("bOverridden"), true);
            return O;
        };

    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FMaterialParamScalar& P : S.Scalars)
        {
            TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden);
            O->SetNumberField(TEXT("Value"), P.Value);
            Arr.Add(MakeShared<FJsonValueObject>(O));
        }
        Root->SetArrayField(TEXT("Scalars"), Arr);
    }
    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FMaterialParamVector& P : S.Vectors)
        {
            TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden);
            O->SetNumberField(TEXT("R"), P.Value.R);
            O->SetNumberField(TEXT("G"), P.Value.G);
            O->SetNumberField(TEXT("B"), P.Value.B);
            O->SetNumberField(TEXT("A"), P.Value.A);
            Arr.Add(MakeShared<FJsonValueObject>(O));
        }
        Root->SetArrayField(TEXT("Vectors"), Arr);
    }
    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FMaterialParamTexture& P : S.Textures)
        {
            TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden);
            O->SetStringField(TEXT("TexturePath"), P.TexturePath);
            Arr.Add(MakeShared<FJsonValueObject>(O));
        }
        Root->SetArrayField(TEXT("Textures"), Arr);
    }
    {
        TArray<TSharedPtr<FJsonValue>> Arr;
        for (const FMaterialParamSwitch& P : S.Switches)
        {
            TSharedRef<FJsonObject> O = ParamToJson(P.Name, P.bOverridden);
            O->SetBoolField(TEXT("Value"), P.bValue);
            Arr.Add(MakeShared<FJsonValueObject>(O));
        }
        Root->SetArrayField(TEXT("StaticSwitches"), Arr);
    }

    // Instances have no expression graph — don't write an empty array.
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

            {
                TArray<TSharedPtr<FJsonValue>> Lits;
                for (const FMaterialLiteral& L : E.Literals)
                {
                    TSharedRef<FJsonObject> LO = MakeShared<FJsonObject>();
                    LO->SetStringField(TEXT("Name"), L.Name);
                    LO->SetStringField(TEXT("Value"), L.Value);
                    Lits.Add(MakeShared<FJsonValueObject>(LO));
                }
                if (Lits.Num() > 0) O->SetArrayField(TEXT("Literals"), Lits);
            }
            {
                TArray<TSharedPtr<FJsonValue>> Ins;
                for (const FMaterialLink& L : E.Inputs)
                {
                    TSharedRef<FJsonObject> LO = MakeShared<FJsonObject>();
                    LO->SetStringField(TEXT("InputName"), L.InputName);
                    LO->SetStringField(TEXT("Source"), L.SourceId);
                    LO->SetNumberField(TEXT("OutputIndex"), L.SourceOutputIndex);
                    if (!L.Mask.IsEmpty()) LO->SetStringField(TEXT("Mask"), L.Mask);
                    Ins.Add(MakeShared<FJsonValueObject>(LO));
                }
                if (Ins.Num() > 0) O->SetArrayField(TEXT("Inputs"), Ins);
            }
            Arr.Add(MakeShared<FJsonValueObject>(O));
        }
        Root->SetArrayField(TEXT("Expressions"), Arr);
    }

    FString OutputString;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
    FJsonSerializer::Serialize(Root, Writer);

    return SaveText(OutputString, OutputFilePath);
}