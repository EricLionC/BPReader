#pragma once

#include "CoreMinimal.h"

// Parameter entries. For Material Instances the collector fills the parent
// parameters first (bOverridden = false) and then the instance overrides
// (bOverridden = true), so the diff is visible in one table.
struct FMaterialParamScalar { FString Name; float Value = 0.0f; bool bOverridden = false; };
struct FMaterialParamVector { FString Name; FLinearColor Value = FLinearColor::Black; bool bOverridden = false; };
struct FMaterialParamTexture { FString Name; FString TexturePath; bool bOverridden = false; };
struct FMaterialParamSwitch { FString Name; bool bValue = false; bool bOverridden = false; };

// One connection: consumer input <- source expression output.
// Materials store links on the input side (unlike Blueprint LinkedTo),
// hence the reverse arrow in the MD renderer.
struct FMaterialLink
{
    FString InputName;
    FString SourceId;        // ShortId (8 hex) of the source expression
    int32 SourceOutputIndex = 0; // which output of the source expression
    FString Mask;            // "R" / "RG" / "RGB" / "A" — empty if full output
};

struct FMaterialLiteral
{
    FString Name;   // reflected property name (ConstA, Texture, Function...)
    FString Value;  // formatted value (asset path for object properties)
};

struct FMaterialExpressionInfo
{
    FString Id;             // ShortId (8 hex from PointerHash)
    FString ClassName;      // full: MaterialExpressionMultiply
    FString CompactClass;   // Multiply
    FString Desc;           // user-set description (often meaningful)
    bool bIsRoot = false;   // material output node
    TArray<FMaterialLiteral> Literals;
    TArray<FMaterialLink> Inputs;
};

struct FMaterialSnapshot
{
    FString AssetName;
    bool bIsInstance = false;
    FString ParentPath;     // for instances

    // Shader settings; for instances these are inherited from the parent.
    FString Domain;
    FString BlendMode;
    FString ShadingModel;   // "(inherited)" for instances
    bool bTwoSided = false;
    TArray<FString> UsageFlags;

    TArray<FMaterialParamScalar> Scalars;
    TArray<FMaterialParamVector> Vectors;
    TArray<FMaterialParamTexture> Textures;
    TArray<FMaterialParamSwitch> Switches;

    TArray<FMaterialExpressionInfo> Expressions;
};