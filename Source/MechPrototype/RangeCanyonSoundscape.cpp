#include "RangeCanyonBrush.h"
#include "RangeArena.h"

#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/PackageName.h"
#include "RangeCanyonAudio.h"
#include "RangeClassicAudio.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"

namespace
{
const TCHAR* const CanyonAudioPackage = TEXT("/Game/LocalPlaytests/ClassicAudio2017/DA_CanyonAudio");
constexpr float CanyonBedFade = .2f;
constexpr float CanyonSilence = .0005f;
// The 2017 gust event: -20 dB and 0.83 of that at the emitter, silent at 75 m, each take up to 3.08 dB quieter
// and a sixth of an octave either way, three at once. Its bank spaces takes 6.728 s apart at the least; how
// much longer an emitter waits is not in the files, so the longest wait here is authored.
constexpr float CanyonGustGain = .0833f;
constexpr float CanyonGustQuietest = .70f;
constexpr float CanyonGustOctaves = .1667f;
constexpr float CanyonGustReach = 7500.f;
constexpr float CanyonGustFade = .3f;
constexpr double CanyonGustShortestWait = 6.728;
constexpr double CanyonGustLongestWait = 20.;
constexpr int32 CanyonGustVoices = 3;
// A sole counts as wet from this far above the surface down.
constexpr double CanyonWaterSkim = 10.;

// 1 inside the area and falling to 0 over Reach beyond its edge. The areas have no height limit.
float CanyonAreaFade(const TArray<FVector>& Polygon, const FVector& Point, float Reach)
{
    const int32 Count = Polygon.Num();
    if (Count < 3) return 0.f;
    const FVector2D P(Point);
    bool bInside = false;
    double Nearest = TNumericLimits<double>::Max();
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const FVector2D A(Polygon[Index]), B(Polygon[(Index + 1) % Count]);
        if ((A.Y > P.Y) != (B.Y > P.Y) && P.X < (B.X - A.X) * (P.Y - A.Y) / (B.Y - A.Y) + A.X) bInside = !bInside;
        Nearest = FMath::Min(Nearest, FVector2D::DistSquared(P, FMath::ClosestPointOnSegment2D(P, A, B)));
    }
    if (bInside) return 1.f;
    return Reach > 0.f ? FMath::Clamp(1.f - static_cast<float>(FMath::Sqrt(Nearest)) / Reach, 0.f, 1.f) : 0.f;
}

// Whether the water surface over or under a point, if any, is at or above it. Corners come three to a triangle.
bool WaterCovers(const TArray<FVector>& Corners, const FVector& Point, double Skim)
{
    for (int32 First = 0; First + 2 < Corners.Num(); First += 3)
    {
        const FVector& A = Corners[First];
        const FVector& B = Corners[First + 1];
        const FVector& C = Corners[First + 2];
        if (Point.X < FMath::Min3(A.X, B.X, C.X) || Point.X > FMath::Max3(A.X, B.X, C.X) ||
            Point.Y < FMath::Min3(A.Y, B.Y, C.Y) || Point.Y > FMath::Max3(A.Y, B.Y, C.Y)) continue;
        // Where the point falls in the triangle seen from above.
        const double Area = (B.X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (B.Y - A.Y);
        if (FMath::Abs(Area) < UE_KINDA_SMALL_NUMBER) continue;
        const double U = ((Point.X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (Point.Y - A.Y)) / Area;
        const double V = ((B.X - A.X) * (Point.Y - A.Y) - (Point.X - A.X) * (B.Y - A.Y)) / Area;
        if (U < 0. || V < 0. || U + V > 1.) continue;
        // Only at or under the surface here: a foot on a bridge over the same water is dry.
        if (Point.Z <= A.Z + U * (B.Z - A.Z) + V * (C.Z - A.Z) + Skim) return true;
    }
    return false;
}
}

void ARangeArena::BeginPlay()
{
    Super::BeginPlay();
    if (GetNetMode()!=NM_Client && GetWorld()->GetMapName().EndsWith(TEXT("CanyonNetwork2017")))
        GetWorld()->SpawnActor<ARangeCanyonBrush>();
    if (!HasSite(TEXT("ClassicSpanDeck")) || IsRunningCommandlet() || GetNetMode() == NM_DedicatedServer ||
        !FPackageName::DoesPackageExist(CanyonAudioPackage)) return;
    CanyonAudio = LoadObject<URangeCanyonAudio>(nullptr, *(FString(CanyonAudioPackage) + TEXT(".DA_CanyonAudio")),
        nullptr, LOAD_NoWarn);
    // Planted feet still need the map's water triangles if the pilot changes audio tracks after deploying.
    if (!CanyonAudio) return;

    // The beds are heard around the listener, as the level's ambient volumes were, not from a point in the world.
    for (int32 Index = 0; Index < CanyonAudio->Beds.Num(); ++Index)
    {
        USoundWave* Wave = CanyonAudio->Beds[Index].Sound;
        UAudioComponent* Voice = nullptr;
        if (Wave)
        {
            Voice = NewObject<UAudioComponent>(this, Wave->GetFName());
            Voice->bAutoActivate = false;
            Voice->bStopWhenOwnerDestroyed = true;
            Voice->bAllowSpatialization = false;
            Voice->SetupAttachment(GetRootComponent());
            Voice->SetVolumeMultiplier(0.f);
            Voice->RegisterComponent();
        }
        WaterBeds.Add(Voice);
    }

    GustAttenuation = NewObject<USoundAttenuation>(this);
    auto& Distance = GustAttenuation->Attenuation;
    Distance.DistanceAlgorithm = EAttenuationDistanceModel::Custom;
    auto* Curve = Distance.CustomAttenuationCurve.GetRichCurve();
    Curve->AddKey(0.f, 1.f);
    Curve->AddKey(24.02f / 75.f, .5923f / .8333f);
    Curve->AddKey(55.58f / 75.f, .3988f / .8333f);
    Curve->AddKey(1.f, 0.f);
    Distance.AttenuationShapeExtents = FVector::ZeroVector;
    Distance.FalloffDistance = CanyonGustReach;
    RefreshAudioTrack();
}

void ARangeArena::RefreshAudioTrack()
{
    if (!CanyonAudio) return;
    const bool bEnabled = RangeClassicAudio::IsEnabled();
    const auto Active = RangeClassicAudio::ActiveTrack();
    const auto Choose = [Active, bEnabled](USoundWave* Original) -> USoundWave*
    {
        if (!bEnabled || !Original) return nullptr;
        return Active == RangeClassicAudio::ETrack::Trump ?
            RangeClassicAudio::FindTrackWave(Active, Original->GetName()) : Original;
    };
    for (int32 Index = 0; Index < WaterBeds.Num(); ++Index)
    {
        if (auto* Voice = WaterBeds[Index].Get())
        {
            Voice->Stop();
            Voice->SetSound(Choose(CanyonAudio->Beds[Index].Sound));
        }
    }
    for (UAudioComponent* Voice : GustVoices)
    {
        Voice->Stop();
        Voice->SetSound(nullptr);
    }
    GustTakes.Reset();
    if (bEnabled)
        for (USoundWave* Original : CanyonAudio->GustSounds) GustTakes.Add(Choose(Original));
    if (bEnabled && NextGustTimes.IsEmpty())
    {
        const double Now = GetWorld()->GetTimeSeconds();
        for (int32 Site = 0; Site < CanyonAudio->GustSites.Num(); ++Site)
            NextGustTimes.Add(Now + GustRandom.FRandRange(0., CanyonGustLongestWait));
    }
    if (!bEnabled) NextGustTimes.Reset();
    SetActorTickEnabled(bEnabled);
}

void ARangeArena::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const UWorld* World = GetWorld();
    const APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
    if (!CanyonAudio || !Player) return;
    FVector Ear, Front, Right;
    Player->GetAudioListenerPosition(Ear, Front, Right);

    for (int32 Index = 0; Index < WaterBeds.Num(); ++Index)
    {
        UAudioComponent* Voice = WaterBeds[Index];
        if (!Voice || !Voice->Sound) continue;
        const auto& Bed = CanyonAudio->Beds[Index];
        const float Gain = Bed.Gain * CanyonAreaFade(Bed.Polygon, Ear, Bed.OuterRadius);
        const auto State = Voice->GetPlayState();
        if (Gain > CanyonSilence)
        {
            if (!FMath::IsNearlyEqual(Voice->VolumeMultiplier, Gain, .0005f)) Voice->SetVolumeMultiplier(Gain);
            if (State == EAudioComponentPlayState::Stopped || State == EAudioComponentPlayState::FadingOut)
                Voice->FadeIn(CanyonBedFade);
        }
        else if (State == EAudioComponentPlayState::Playing || State == EAudioComponentPlayState::FadingIn)
            Voice->FadeOut(CanyonBedFade, 0.f);
    }

    const double Now = World->GetTimeSeconds();
    const int32 Takes = GustTakes.Num();
    int32 Sounding = 0;
    for (const UAudioComponent* Voice : GustVoices) Sounding += Voice && Voice->IsPlaying();
    for (int32 Site = 0; Site < NextGustTimes.Num(); ++Site)
    {
        if (Now < NextGustTimes[Site]) continue;
        NextGustTimes[Site] = Now + GustRandom.FRandRange(CanyonGustShortestWait, CanyonGustLongestWait);
        const FVector& Where = CanyonAudio->GustSites[Site];
        // A gust out of earshot passes unheard, and a fourth at once is dropped as the original event dropped it.
        if (Takes == 0 || Sounding >= CanyonGustVoices ||
            FVector::DistSquared(Where, Ear) > FMath::Square(CanyonGustReach)) continue;
        // Never the same take twice running.
        GustSequence = Takes > 1 ? (GustSequence + 1 + GustRandom.RandHelper(Takes - 1)) % Takes : 0;
        USoundWave* Take = GustTakes[GustSequence];
        if (!Take) continue;
        UAudioComponent* Voice = nullptr;
        for (UAudioComponent* Idle : GustVoices)
            if (Idle && !Idle->IsPlaying()) { Voice = Idle; break; }
        if (!Voice)
        {
            Voice = NewObject<UAudioComponent>(this);
            Voice->bAutoActivate = false;
            Voice->bStopWhenOwnerDestroyed = true;
            Voice->bAllowSpatialization = true;
            Voice->AttenuationSettings = GustAttenuation;
            Voice->SetupAttachment(GetRootComponent());
            Voice->RegisterComponent();
            GustVoices.Add(Voice);
        }
        Voice->SetWorldLocation(Where);
        Voice->SetSound(Take);
        Voice->SetPitchMultiplier(FMath::Pow(2.f, GustRandom.FRandRange(-CanyonGustOctaves, CanyonGustOctaves)));
        Voice->SetVolumeMultiplier(CanyonGustGain * GustRandom.FRandRange(CanyonGustQuietest, 1.f));
        Voice->FadeIn(CanyonGustFade);
        ++Sounding;
    }
}

bool ARangeArena::IsFootInWater(const FVector& Sole) const
{
    if (!FootstepWaterPatches.IsEmpty() && ActorHasTag(TEXT("Native2017_ForestColony2017")))
    {
        const FVector Local = GetActorTransform().InverseTransformPosition(Sole);
        for (const FRangeFootstepWaterPatch& Patch : FootstepWaterPatches)
        {
            if (Local.X >= Patch.MinXY.X && Local.X <= Patch.MaxXY.X &&
                Local.Y >= Patch.MinXY.Y && Local.Y <= Patch.MaxXY.Y && WaterCovers(Patch.Corners, Local, 0.))
                return true;
        }
        return false;
    }
    return CanyonAudio && WaterCovers(CanyonAudio->WaterTriangles, Sole, CanyonWaterSkim);
}
