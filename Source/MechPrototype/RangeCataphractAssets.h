#pragma once

#include "CoreMinimal.h"

namespace RangeChassisStudy
{
struct FAssets
{
    const TCHAR* Skin;
    const TCHAR* HitModel;
};

inline constexpr FAssets Cataphract{
    TEXT("/Game/LocalPlaytests/CataphractStudy/SK_Cataphract3D"),
    TEXT("/Game/LocalPlaytests/CataphractStudy/DA_Cataphract3DHits")
};

inline constexpr FAssets Atlas{
    TEXT("/Game/LocalPlaytests/AtlasReaper/SK_AtlasReaper"),
    TEXT("/Game/LocalPlaytests/AtlasReaper/DA_AtlasReaperHits")
};

struct FAtlasVariant
{
    const TCHAR* Name;
    FName Package;
};

inline TConstArrayView<FAtlasVariant> AtlasVariants()
{
    static const FAtlasVariant Variants[] = {
        {TEXT("Deathbringer"), FName(TEXT("/Game/LocalPlaytests/AtlasReaper/Variants/Deathbringer/SK_AtlasDeathbringer"))},
        {TEXT("Hellforged"), FName(TEXT("/Game/LocalPlaytests/AtlasReaper/Variants/Hellforged/SK_AtlasHellforged"))},
        {TEXT("Harbinger"), FName(TEXT("/Game/LocalPlaytests/AtlasReaper/Variants/Harbinger/SK_AtlasHarbinger"))}
    };
    return Variants;
}

inline const FAssets* ForSkin(FName Package)
{
    static const FName CataphractPackage(Cataphract.Skin), AtlasPackage(Atlas.Skin);
    if (Package == CataphractPackage) return &Cataphract;
    if (Package == AtlasPackage) return &Atlas;
    for (const auto& Variant : AtlasVariants())
        if (Variant.Package == Package) return &Atlas;
    return nullptr;
}
}
