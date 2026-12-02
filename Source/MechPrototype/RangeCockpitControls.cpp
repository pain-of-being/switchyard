#include "RangeWalker.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "Misc/PackageName.h"

namespace
{
const FName StickSocket(TEXT("Control_Joystick"));
const FName LeverSocket(TEXT("Control_Throttle"));
constexpr TCHAR CabinDirectory[] = TEXT("/Game/LocalPlaytests/TimberWolfCockpit/");

UStaticMesh* FindCabinPart(const TCHAR* Name)
{
    const FString Path = FString(CabinDirectory) + Name;
    return FPackageName::DoesPackageExist(Path) ? LoadObject<UStaticMesh>(nullptr, *Path) : nullptr;
}
}

void ARangeWalker::SetupCockpitControls()
{
    NativePilotStick = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("NativePilotStick"));
    NativePilotThrottle = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("NativePilotThrottle"));
    NativePilotStick->SetupAttachment(NativeInterior, StickSocket);
    NativePilotThrottle->SetupAttachment(NativeInterior, LeverSocket);
    for (auto* Control : {NativePilotStick.Get(), NativePilotThrottle.Get()})
    {
        Control->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Control->SetGenerateOverlapEvents(false);
        Control->SetCanEverAffectNavigation(false);
        Control->SetCastShadow(false);
        Control->SetVisibility(false);
    }
}

void ARangeWalker::InstallPilotInterior(UStaticMesh* Interior, bool bVictor)
{
    UStaticMesh* Stick = nullptr;
    UStaticMesh* Lever = nullptr;
    if (Interior && Interior->GetOutermost()->GetName() == TEXT("/Game/LocalPlaytests/TimberWolfCockpit/SM_TimberWolfCockpit"))
    {
        auto* Shell = FindCabinPart(TEXT("SM_TimberWolfCockpitShell"));
        if (Shell && Shell->FindSocket(StickSocket) && Shell->FindSocket(LeverSocket) && Shell->FindSocket(TEXT("PilotEye_1x")))
        {
            auto* Handle = FindCabinPart(TEXT("SM_TimberWolfJoystick"));
            auto* ThrottleLever = FindCabinPart(TEXT("SM_TimberWolfThrottle"));
            if (Handle && ThrottleLever)
            {
                Interior = Shell;
                Stick = Handle;
                Lever = ThrottleLever;
            }
        }
    }
    if (NativeInterior->GetStaticMesh() != Interior)
    {
        NativeInterior->SetStaticMesh(Interior);
        NativePilotStick->SetStaticMesh(Stick);
        NativePilotThrottle->SetStaticMesh(Lever);
        InteriorGlassSlot = Interior && !bVictor ? NativeInterior->GetMaterialIndex(TEXT("glass")) : INDEX_NONE;
        PendingCockpitAim = CockpitStickPosition = FVector2D::ZeroVector;
        CockpitLeverPosition = 0.f;
        NativePilotStick->SetRelativeRotation(FRotator::ZeroRotator);
        NativePilotThrottle->SetRelativeLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
    }
    NativeInterior->SetRelativeLocation(-Torso->GetRelativeLocation());
    UpdatePilotCockpitView(Cast<APlayerController>(GetController()));
}

void ARangeWalker::SetPilotInteriorVisible(bool bVisible)
{
    NativeInterior->SetVisibility(bVisible);
    const bool bShowControls = bVisible && NativePilotStick->GetStaticMesh() && NativePilotThrottle->GetStaticMesh();
    NativePilotStick->SetVisibility(bShowControls);
    NativePilotThrottle->SetVisibility(bShowControls);
}

void ARangeWalker::UpdateCockpitControls(float DeltaSeconds)
{
    const FVector2D Input = PendingCockpitAim;
    PendingCockpitAim = FVector2D::ZeroVector;
    if (!NativePilotStick->GetStaticMesh() || DeltaSeconds <= UE_SMALL_NUMBER) return;

    // Mouse bindings supply angular displacement. Normalize by the active actuator's travel this frame.
    const auto Rate = [this](const TimberWolf::FAimAxis& Axis) { return IsArmLocked() ? Axis.TorsoRate : Axis.ArmRate; };
    const FVector2D Demand(Input.X / (Rate(GetYawAxis()) * DeltaSeconds), Input.Y / (Rate(GetPitchAxis()) * DeltaSeconds));
    // The October 2017 pilot.dba additive clips cover neutral to full travel in 15 frames at 30 Hz.
    const float MaxStep = 2.f * DeltaSeconds;
    CockpitStickPosition += (Demand.GetClampedToMaxSize(1.) - CockpitStickPosition).GetClampedToMaxSize(MaxStep);
    CockpitLeverPosition = FMath::FInterpConstantTo(CockpitLeverPosition, Throttle, DeltaSeconds, 2.f);
    NativePilotStick->SetRelativeRotation(FRotator(-20. * CockpitStickPosition.Y, 0., 20. * CockpitStickPosition.X));
    NativePilotThrottle->SetRelativeLocationAndRotation(
        FVector(14.90983, .03825, 0.) * CockpitLeverPosition, FRotator(0., .082 * CockpitLeverPosition, 0.));
}
