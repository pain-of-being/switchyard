#pragma once

#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/ConfigCacheIni.h"

namespace RangeMenuLayout
{
inline constexpr int32 ScalePresets[] = {100, 115, 130};
inline constexpr TCHAR SettingsSection[] = TEXT("Switchyard.Interface");
inline constexpr TCHAR ScaleKey[] = TEXT("MenuScalePercent");

inline int32 LoadScalePercent()
{
    int32 Saved = 100;
    if (GConfig) GConfig->GetInt(SettingsSection, ScaleKey, Saved, GGameUserSettingsIni);
    for (const int32 Percent : ScalePresets) if (Percent == Saved) return Percent;
    return 100;
}

inline void SaveScalePercent(int32 Percent)
{
    if (!GConfig) return;
    GConfig->SetInt(SettingsSection, ScaleKey, Percent, GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

// Use the allotted size in Slate units. The enclosing viewport already accounts for platform DPI.
// At 16:9 the design surface is 1600 x 900. Narrow windows retain room for rail, diagram and warehouse.
inline float Scale(const FVector2D& Viewport, int32 Percent)
{
    if (Viewport.X <= 0. || Viewport.Y <= 0.) return 1.f;
    const double ByHeight = Viewport.Y / 900. * (Percent / 100.);
    return static_cast<float>(FMath::Min3(ByHeight, Viewport.X / 1000., Viewport.Y / 620.));
}
}
