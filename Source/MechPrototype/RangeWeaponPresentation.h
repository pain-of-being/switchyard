#pragma once

#include "Engine/StaticMesh.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"
#include "UObject/ConstructorHelpers.h"

namespace Armory { class FLoadout; }
class UTimberWolfMeshComponent;

// Native objects are hard references on the owning class default object, including in a cooked build.
namespace RangeWeaponArt
{
inline const FName Exit(TEXT("Exit"));

struct FFittedModel
{
    UStaticMesh* Mesh = nullptr;
    FTransform Seat = FTransform::Identity;
};

FFittedModel ResolveFittedModel(const UTimberWolfMeshComponent& Chassis, const Armory::FLoadout& Fit, int32 Mount);

TOptional<FTransform> SeatTransform(const UTimberWolfMeshComponent& Chassis, const Armory::FLoadout& Fit,
    int32 Index, const UStaticMesh* Mesh, const char* ItemId);

// The IS medium pulse sound has three resonant attacks across its burn.
inline float ISPulseEnvelope(double Age, double Burn)
{
    const double Phase = FMath::Fmod(.6 * FMath::Clamp(Age / FMath::Max(Burn, .001), 0., 1.), .24);
    const double Width = Phase < .045 ? .026 : .049;
    return static_cast<float>(FMath::Exp(-FMath::Square((Phase - .045) / Width)));
}

inline float BeamTransmission(double Meters, double Optimal, double Max)
{
    const double Near = FMath::Clamp(Meters / FMath::Max(1., Optimal), 0., 1.);
    const double Far = FMath::Clamp((Meters - Optimal) / FMath::Max(1., Max - Optimal), 0., 1.);
    return static_cast<float>((1. - .16 * Near) * (1. - .90 * Far * Far * (3. - 2. * Far)));
}

inline FName Tube(int32 Index)
{
    static const TArray<FName> Names = [] {
        TArray<FName> Result;
        for (int32 I = 0; I < 20; ++I) Result.Emplace(*FString::Printf(TEXT("Tube_%02d"), I));
        return Result;
    }();
    return Names[Index];
}

template<class T>
T* FindAsset(const TCHAR* Folder, const char* Asset)
{
    if (!*Asset) return nullptr;
    const FString Name = UTF8_TO_TCHAR(Asset);
    const FString Path = FString::Printf(TEXT("/Game/Switchyard/%s/%s.%s"), Folder, *Name, *Name);
    ConstructorHelpers::FObjectFinderOptional<T> Finder(*Path);
    return Finder.Get();
}

inline void Spatialize(FSoundAttenuationSettings& Settings, float Falloff)
{
    Settings.bSpatialize = true;
    Settings.bAttenuate = true;
    Settings.AttenuationShapeExtents = FVector(550., 0., 0.);
    Settings.FalloffDistance = Falloff;
    Settings.NonSpatializedRadiusStart = 0.f;
    Settings.NonSpatializedRadiusEnd = 0.f;
}
}
