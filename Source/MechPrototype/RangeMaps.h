#pragma once

#include "CoreMinimal.h"

namespace RangeMaps
{
    // Top-level range worlds in mounted content. Package names are stable travel identifiers.
    TArray<FName> Installed();
    FString DisplayName(FName Package);
    FName DefaultPackage();
    FName ControlCourse();
}
