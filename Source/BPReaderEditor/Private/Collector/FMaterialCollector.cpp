#include "Collector/FMaterialCollector.h" // Должен быть первым
#include "Misc/Crc.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Misc/Paths.h"

namespace
{
    // FIX (Stable IDs): Используем CRC32 от имени ноды вместо PointerHash.
    // Теперь ShortId не меняется при перезапуске редактора.
    FString MakeShortId(const UMaterialExpression* Expr)
    {
        if (!Expr) return TEXT("00000000");
        return FString::Printf(TEXT("%08X"), FCrc::StrCrc32(*Expr->GetName()));
    }

    // MaterialExpressionMultiply -> Multiply ("MaterialExpression" = 18 chars)
    FString CompactExprClass(const FString& In)
    {
        if (In.StartsWith(TEXT("MaterialExpression")))
        {
            return In.RightChop(18);
        }
        return In;
    }

    FString ObjectPath(UObject* Obj)
    {
        return Obj ? FSoftObjectPath(Obj).ToString() : FString();
    }

    // ── Reflection helpers (resilient to engine-version moves) ──

    UObject* FindEditorOnlyData(UObject* Obj)
    {
        static const TCHAR* Names[] = { TEXT("EditorOnlyData"), TEXT("EditorOnly") };
        for (const TCHAR* N : Names)
        {
            if (FObjectPropertyBase* OP = FindFProperty<FObjectPropertyBase>(Obj->GetClass(), N))
            {
                if (UObject* V = OP->GetObjectPropertyValue_InContainer(Obj))
                {
                    return V;
                }
            }
        }
        return nullptr;
    }

    FString ReadEnumDisplay(UObject* Obj, const TCHAR* PropName)
    {
        auto ReadFrom = [PropName](UObject* Target) -> FString
            {
                if (!Target) return FString();
                if (FEnumProperty* EP = FindFProperty<FEnumProperty>(Target->GetClass(), PropName))
                {
                    void* Ptr = EP->ContainerPtrToValuePtr<void>(Target);
                    const int64 V = EP->GetUnderlyingProperty()->GetSignedIntPropertyValue(Ptr);
                    return EP->GetEnum() ? EP->GetEnum()->GetDisplayNameTextByValue(V).ToString() : FString();
                }
                if (FByteProperty* ByP = FindFProperty<FByteProperty>(Target->GetClass(), PropName))
                {
                    if (ByP->Enum)
                    {
                        const uint8 V = ByP->GetPropertyValue_InContainer(Target);
                        return ByP->Enum->GetDisplayNameTextByValue(V).ToString();
                    }
                }
                return FString();
            };

        FString S = ReadFrom(Obj);
        if (!S.IsEmpty()) return S;
        if (UObject* EOD = FindEditorOnlyData(Obj)) return ReadFrom(EOD);
        return FString();
    }

    bool ReadBoolFlag(UObject* Obj, const TCHAR* PropName)
    {
        auto ReadFrom = [PropName](UObject* Target) -> bool
            {
                if (!Target) return false;
                if (FBoolProperty* BP = FindFProperty<FBoolProperty>(Target->GetClass(), PropName))
                {
                    return BP->GetPropertyValue_InContainer(Target);
                }
                if (FByteProperty* ByP = FindFProperty<FByteProperty>(Target->GetClass(), PropName))
                {
                    return ByP->GetPropertyValue_InContainer(Target) != 0;
                }
                return false;
            };

        if (ReadFrom(Obj)) return true;
        if (UObject* EOD = FindEditorOnlyData(Obj)) return ReadFrom(EOD);
        return false;
    }

    FName GetMemberName(UMaterialExpression* Expr)
    {
        if (FNameProperty* NP = FindFProperty<FNameProperty>(Expr->GetClass(), TEXT("MemberName")))
        {
            return NP->GetPropertyValue_InContainer(Expr);
        }
        if (FNameProperty* NP2 = FindFProperty<FNameProperty>(Expr->GetClass(), TEXT("ParameterName")))
        {
            return NP2->GetPropertyValue_InContainer(Expr);
        }
        return NAME_None;
    }

    // ── Literals ──
    void CollectLiterals(UMaterialExpression* Expr, TArray<FMaterialLiteral>& Out)
    {
        static const TSet<FString> Skip = {
            TEXT("Desc"), TEXT("Group"), TEXT("Keywords"),
            TEXT("MaterialExpressionEditorX"), TEXT("MaterialExpressionEditorY"),
            TEXT("MaterialExpressionComment"), TEXT("Material"),
            TEXT("bCollapsed"), TEXT("bCommentVisible"), TEXT("bCommentBubbled"),
            TEXT("bHasCompilerMessage"), TEXT("EditorOnly"),
            TEXT("bHidePreviewValues"), TEXT("FunctionInputs"), TEXT("FunctionOutputs"),
            TEXT("SortPriority"),
            TEXT("bRealtimePreview"), TEXT("bShowInputs"), TEXT("bShowOutputs"),
            TEXT("bShowOutputNameOnPin"), TEXT("bShowMaskColorsOnPin"),
            TEXT("bHidePreviewWindow"), TEXT("bShaderInputData"),
            TEXT("bIsParameterExpression"), TEXT("bCommentBubbleVisible"),
            TEXT("bNeedToUpdatePreview"), TEXT("bShowOutputsTitleOnResult"),
            TEXT("bShowInputsTitleOnResult"), TEXT("bShowOutputsOnResult"),
            TEXT("bShowInputsOnResult"), TEXT("bEnabled"), TEXT("bEditable"),
            TEXT("bShowPropertiesAsVariables"), TEXT("bShowPropertiesAsPinDefaults"),
            TEXT("bShowPropertiesAsDetailsOnly"), TEXT("bUseExpandedProperties")
        };

        for (TFieldIterator<FProperty> It(Expr->GetClass()); It; ++It)
        {
            FProperty* P = *It;
            if (!P) continue;

            const FString Name = P->GetName();
            if (Skip.Contains(Name)) continue;
            if (P->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated)) continue;

            void* ValuePtr = P->ContainerPtrToValuePtr<void>(Expr);

            if (FStructProperty* SP = CastField<FStructProperty>(P))
            {
                if (SP->Struct && SP->Struct->GetFName() == TEXT("LinearColor"))
                {
                    auto Comp = [SP, ValuePtr](const TCHAR* Member) -> double
                        {
                            if (FFloatProperty* FP = FindFProperty<FFloatProperty>(SP->Struct, Member))
                            {
                                void* MP = FP->ContainerPtrToValuePtr<void>(ValuePtr);
                                return FP->GetFloatingPointPropertyValue(MP);
                            }
                            return 0.0;
                        };

                    const double R = Comp(TEXT("R"));
                    const double G = Comp(TEXT("G"));
                    const double B = Comp(TEXT("B"));
                    const double A = Comp(TEXT("A"));
                    if (R != 0.0 || G != 0.0 || B != 0.0 || A != 0.0)
                    {
                        Out.Add({ Name, FString::Printf(TEXT("(R=%s, G=%s, B=%s, A=%s)"),
                            *FString::SanitizeFloat(R), *FString::SanitizeFloat(G),
                            *FString::SanitizeFloat(B), *FString::SanitizeFloat(A)) });
                    }
                }
            }
            else if (FNumericProperty* Num = CastField<FNumericProperty>(P))
            {
                FString Value;

                if (FByteProperty* ByteP = CastField<FByteProperty>(P))
                {
                    if (ByteP->Enum)
                    {
                        const uint8 V = ByteP->GetPropertyValue(ValuePtr);
                        if (V != 0)
                        {
                            Value = ByteP->Enum->GetDisplayNameTextByValue(V).ToString();
                        }
                    }
                    else if (const uint8 V = ByteP->GetPropertyValue(ValuePtr))
                    {
                        Value = FString::FromInt(V);
                    }
                }
                else if (Num->IsFloatingPoint())
                {
                    const double V = Num->GetFloatingPointPropertyValue(ValuePtr);
                    if (V != 0.0)
                    {
                        Value = FString::SanitizeFloat(V);
                    }
                }
                else if (Num->IsInteger())
                {
                    const int64 V = Num->GetSignedIntPropertyValue(ValuePtr);
                    if (V != 0)
                    {
                        Value = FString::Printf(TEXT("%lld"), V);
                    }
                }

                if (!Value.IsEmpty()) Out.Add({ Name, Value });
            }
            else if (FBoolProperty* B = CastField<FBoolProperty>(P))
            {
                if (B->GetPropertyValue(ValuePtr))
                {
                    Out.Add({ Name, TEXT("true") });
                }
            }
            else if (FNameProperty* NP = CastField<FNameProperty>(P))
            {
                const FName V = NP->GetPropertyValue(ValuePtr);
                if (!V.IsNone())
                {
                    Out.Add({ Name, V.ToString() });
                }
            }
            else if (FStrProperty* SP2 = CastField<FStrProperty>(P))
            {
                const FString V = SP2->GetPropertyValue(ValuePtr);
                if (!V.IsEmpty())
                {
                    Out.Add({ Name, V });
                }
            }
            else if (FEnumProperty* EP = CastField<FEnumProperty>(P))
            {
                const int64 V = EP->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValuePtr);
                if (V != 0 && EP->GetEnum())
                {
                    Out.Add({ Name, EP->GetEnum()->GetDisplayNameTextByValue(V).ToString() });
                }
            }
            else if (FSoftObjectProperty* SOP = CastField<FSoftObjectProperty>(P))
            {
                const FSoftObjectPath Path = SOP->GetPropertyValue(ValuePtr).GetUniqueID();
                if (Path.IsValid())
                {
                    Out.Add({ Name, Path.ToString() });
                }
            }
            else if (FObjectPropertyBase* OP = CastField<FObjectPropertyBase>(P))
            {
                UObject* V = OP->GetObjectPropertyValue(ValuePtr);
                if (V && !V->IsA(UMaterialExpression::StaticClass()))
                {
                    Out.Add({ Name, ObjectPath(V) });
                }
            }
        }
    }

    // ── Consumer-side connections ──
    // FIX (C4996 & FExpressionInputIterator API): используем CountInputs() и GetInput(Index).
    void CollectInputs(UMaterialExpression* Expr, FMaterialExpressionInfo& Info)
    {
        const int32 InputCount = Expr->CountInputs();
        for (int32 i = 0; i < InputCount; ++i)
        {
            const FExpressionInput* In = Expr->GetInput(i);
            if (!In || !In->Expression) continue;

            FMaterialLink L;
            L.InputName = Expr->GetInputName(i).ToString();
            L.SourceId = MakeShortId(In->Expression);
            L.SourceOutputIndex = In->OutputIndex;

            if (In->Mask != 0)
            {
                FString M;
                if (In->MaskR) M += TEXT("R");
                if (In->MaskG) M += TEXT("G");
                if (In->MaskB) M += TEXT("B");
                if (In->MaskA) M += TEXT("A");
                L.Mask = M;
            }
            Info.Inputs.Add(MoveTemp(L));
        }
    }

    void CollectExpression(UMaterialExpression* Expr, FMaterialExpressionInfo& Info)
    {
        Info.Id = MakeShortId(Expr);
        Info.ClassName = Expr->GetClass()->GetName();
        Info.CompactClass = CompactExprClass(Info.ClassName);

        if (FStrProperty* DP = FindFProperty<FStrProperty>(Expr->GetClass(), TEXT("Desc")))
        {
            Info.Desc = DP->GetPropertyValue_InContainer(Expr);
        }

        Info.bIsRoot = false;
        CollectLiterals(Expr, Info.Literals);
        CollectInputs(Expr, Info);
    }

    void CollectUsageFlags(UMaterial* Base, TArray<FString>& Out)
    {
        struct FKnownFlag { const TCHAR* Prop; const TCHAR* Label; };
        static const FKnownFlag Known[] = {
            { TEXT("bUsedWithSkeletalMesh"),          TEXT("SkeletalMesh") },
            { TEXT("bUsedWithInstancedStaticMeshes"), TEXT("InstancedStaticMeshes") },
            { TEXT("bUsedWithStaticLighting"),        TEXT("StaticLighting") },
            { TEXT("bUsedWithParticleSprites"),       TEXT("ParticleSprites") },
            { TEXT("bUsedWithNiagaraSprites"),        TEXT("NiagaraSprites") },
            { TEXT("bUsedWithSplineMeshes"),          TEXT("SplineMeshes") },
            { TEXT("bUsedWithLandscapeGrass"),        TEXT("LandscapeGrass") },
            { TEXT("bUsedWithMorphTargets"),          TEXT("MorphTargets") },
            { TEXT("bUsedAsSpecialEngineMaterial"),   TEXT("SpecialEngine") },
        };

        for (const FKnownFlag& K : Known)
        {
            if (FBoolProperty* P = FindFProperty<FBoolProperty>(Base->GetClass(), K.Prop))
            {
                if (P->GetPropertyValue_InContainer(Base))
                {
                    Out.Add(K.Label);
                }
            }
        }
    }
}

bool FMaterialCollector::Collect(UMaterialInterface* Material, FMaterialSnapshot& Out)
{
    if (!Material) return false;

    Out = FMaterialSnapshot();
    Out.AssetName = Material->GetName();

    // 1. Parent chain, root first: [root UMaterial ... leaf].
    TArray<UMaterialInterface*> Chain;
    {
        UMaterialInterface* Cur = Material;
        while (Cur)
        {
            Chain.Insert(Cur, 0);
            const UMaterialInstanceConstant* MIC = Cast<UMaterialInstanceConstant>(Cur);
            if (!MIC || !MIC->Parent) break;
            Cur = MIC->Parent;
        }
    }

    UMaterial* Root = Chain.Num() ? Cast<UMaterial>(Chain[0]) : nullptr;
    UMaterialInstanceConstant* Leaf = Cast<UMaterialInstanceConstant>(Material);

    Out.bIsInstance = (Leaf != nullptr);
    if (Leaf)
    {
        Out.ParentPath = ObjectPath(Leaf->Parent);
    }

    // 2. Settings from the root material (instances inherit them).
    UObject* SettingsSource = Root ? static_cast<UObject*>(Root) : static_cast<UObject*>(Material);
    Out.Domain = ReadEnumDisplay(SettingsSource, TEXT("MaterialDomain"));
    Out.BlendMode = ReadEnumDisplay(SettingsSource, TEXT("BlendMode"));
    Out.ShadingModel = ReadEnumDisplay(SettingsSource, TEXT("ShadingModel"));
    Out.bTwoSided = ReadBoolFlag(SettingsSource, TEXT("TwoSided"))
        || ReadBoolFlag(SettingsSource, TEXT("bTwoSided"));
    if (Root)
    {
        CollectUsageFlags(Root, Out.UsageFlags);
    }

    // 3. Parameters.
    if (Root)
    {
        TSet<FString> Seen;

        const auto& Exprs = Root->GetExpressionCollection().Expressions;
        for (int32 i = 0; i < Exprs.Num(); ++i)
        {
            UMaterialExpression* Expr = Exprs[i];
            if (!Expr) continue;

            const FName Member = GetMemberName(Expr);
            if (Member.IsNone()) continue;

            const FString NameStr = Member.ToString();
            const bool bNew = !Seen.Contains(NameStr);
            Seen.Add(NameStr);
            if (!bNew) continue;

            const FHashedMaterialParameterInfo Info(Member);

            if (FStructProperty* VecProp = FindFProperty<FStructProperty>(Expr->GetClass(), TEXT("DefaultValue")))
            {
                if (VecProp->Struct && VecProp->Struct->GetFName() == TEXT("LinearColor"))
                {
                    FLinearColor V;
                    if (!Material->GetVectorParameterValue(Info, V, false))
                    {
                        Root->GetVectorParameterDefaultValue(Info, V);
                    }

                    bool bOver = false;
                    if (Leaf)
                    {
                        FLinearColor Tmp;
                        bOver = Material->GetVectorParameterValue(Info, Tmp, true);
                    }
                    Out.Vectors.Add({ NameStr, V, bOver });
                }
            }
            else if (FBoolProperty* BoolProp = FindFProperty<FBoolProperty>(Expr->GetClass(), TEXT("DefaultValue")))
            {
                FGuid Guid;
                bool V = false;
                if (!Material->GetStaticSwitchParameterValue(Info, V, Guid, false))
                {
                    Root->GetStaticSwitchParameterDefaultValue(Info, V, Guid);
                }

                bool bOver = false;
                if (Leaf)
                {
                    FGuid TmpGuid;
                    bool Tmp = false;
                    bOver = Material->GetStaticSwitchParameterValue(Info, Tmp, TmpGuid, true);
                }
                Out.Switches.Add({ NameStr, V, bOver });
            }
            else if (FNumericProperty* NumProp = FindFProperty<FNumericProperty>(Expr->GetClass(), TEXT("DefaultValue")))
            {
                float V = 0.f;
                if (!Material->GetScalarParameterValue(Info, V, false))
                {
                    Root->GetScalarParameterDefaultValue(Info, V);
                }

                bool bOver = false;
                if (Leaf)
                {
                    float Tmp;
                    bOver = Material->GetScalarParameterValue(Info, Tmp, true);
                }
                Out.Scalars.Add({ NameStr, V, bOver });
            }
            else if (Expr->IsA(UMaterialExpressionTextureBase::StaticClass()))
            {
                UTexture* T = nullptr;
                if (!Material->GetTextureParameterValue(Info, T, false) || !T)
                {
                    Root->GetTextureParameterDefaultValue(Info, T);
                }

                bool bOver = false;
                if (Leaf)
                {
                    UTexture* Tmp = nullptr;
                    bOver = Material->GetTextureParameterValue(Info, Tmp, true) && Tmp;
                }
                Out.Textures.Add({ NameStr, ObjectPath(T), bOver });
            }
        }

        auto SortScalars = [](TArray<FMaterialParamScalar>& A)
            { A.Sort([](const FMaterialParamScalar& X, const FMaterialParamScalar& Y) { return X.Name < Y.Name; }); };
        auto SortVectors = [](TArray<FMaterialParamVector>& A)
            { A.Sort([](const FMaterialParamVector& X, const FMaterialParamVector& Y) { return X.Name < Y.Name; }); };
        auto SortTextures = [](TArray<FMaterialParamTexture>& A)
            { A.Sort([](const FMaterialParamTexture& X, const FMaterialParamTexture& Y) { return X.Name < Y.Name; }); };
        auto SortSwitches = [](TArray<FMaterialParamSwitch>& A)
            { A.Sort([](const FMaterialParamSwitch& X, const FMaterialParamSwitch& Y) { return X.Name < Y.Name; }); };

        SortScalars(Out.Scalars);
        SortVectors(Out.Vectors);
        SortTextures(Out.Textures);
        SortSwitches(Out.Switches);
    }

    // 4. Expression graph — only for the base material asset.
    if (Root == Material)
    {
        const auto& Col = Root->GetExpressionCollection();

        for (int32 i = 0; i < Col.Expressions.Num(); ++i)
        {
            UMaterialExpression* Expr = Col.Expressions[i];
            if (!Expr) continue;

            FMaterialExpressionInfo Info;
            CollectExpression(Expr, Info);
            Out.Expressions.Add(MoveTemp(Info));
        }

        FMaterialExpressionInfo Info;
        Info.Id = TEXT("MatOutput");
        Info.ClassName = TEXT("MaterialOutputRoot");
        Info.CompactClass = TEXT("Material Output");
        Info.bIsRoot = true;

        struct FProp { EMaterialProperty Prop; const TCHAR* Label; };
        static const FProp Props[] = {
            { MP_BaseColor,        TEXT("BaseColor") },
            { MP_Metallic,         TEXT("Metallic") },
            { MP_Specular,         TEXT("Specular") },
            { MP_Roughness,        TEXT("Roughness") },
            { MP_Anisotropy,       TEXT("Anisotropy") },
            { MP_Normal,           TEXT("Normal") },
            { MP_Tangent,          TEXT("Tangent") },
            { MP_EmissiveColor,    TEXT("EmissiveColor") },
            { MP_Opacity,          TEXT("Opacity") },
            { MP_OpacityMask,      TEXT("OpacityMask") },
            { MP_AmbientOcclusion, TEXT("AmbientOcclusion") },
            { MP_WorldPositionOffset, TEXT("WorldPositionOffset") },
            { MP_SubsurfaceColor,  TEXT("SubsurfaceColor") },
            { MP_Refraction,       TEXT("Refraction") },
            { MP_PixelDepthOffset, TEXT("PixelDepthOffset") },
        };

        for (const FProp& P : Props)
        {
            FExpressionInput* In = Root->GetExpressionInputForProperty(P.Prop);
            if (!In || !In->Expression) continue;

            FMaterialLink L;
            L.InputName = P.Label;
            L.SourceId = MakeShortId(In->Expression);
            L.SourceOutputIndex = In->OutputIndex;
            if (In->Mask != 0)
            {
                FString M;
                if (In->MaskR) M += TEXT("R");
                if (In->MaskG) M += TEXT("G");
                if (In->MaskB) M += TEXT("B");
                if (In->MaskA) M += TEXT("A");
                L.Mask = M;
            }
            Info.Inputs.Add(MoveTemp(L));
        }

        Out.Expressions.Add(MoveTemp(Info));
    }

    return true;
}