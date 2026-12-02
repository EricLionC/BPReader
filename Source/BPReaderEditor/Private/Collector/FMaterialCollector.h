#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialInterface.h"
#include "Snapshot/FMaterialSnapshot.h"

class BPREADEREDITOR_API FMaterialCollector
{
public:
    // Collects settings + parameters + full expression graph into Snapshot.
    // Returns false if the material pointer is invalid.
    static bool Collect(UMaterialInterface* Material, FMaterialSnapshot& Out);
};