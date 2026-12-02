#include "RangeWalker.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "RangeGameMode.h"
#include "RangeArena.h"

void ARangeWalker::CycleArtView()
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC) return;
    if (!ArtCamera)
    {
        ArtCamera = GetWorld()->SpawnActor<ACameraActor>();
        if (!ArtCamera) return;
        ArtInput = NewObject<UInputComponent>(ArtCamera, TEXT("ArtCameraControls"));
        ArtInput->bBlockInput = true;
        ArtInput->Priority = 50;
        ArtInput->BindAction(TEXT("ArtView"), IE_Pressed, this, &ARangeWalker::CycleArtView);
        ArtInput->BindAction(TEXT("ArtCloser"), IE_Pressed, this, &ARangeWalker::ArtCloser);
        ArtInput->BindAction(TEXT("ArtFarther"), IE_Pressed, this, &ARangeWalker::ArtFarther);
        ArtInput->BindAxis(TEXT("AimYaw"), this, &ARangeWalker::OrbitYaw);
        ArtInput->BindAxis(TEXT("AimPitch"), this, &ARangeWalker::OrbitPitch);
        BindPilotAction(ArtInput, TEXT("Screenshot"), EPilotAction::Screenshot);
        BindPilotAction(ArtInput, TEXT("Help"), EPilotAction::Help);
        BindPilotAction(ArtInput, TEXT("PauseRange"), EPilotAction::PauseRange);
        ArtInput->RegisterComponent();
        ArtCamera->GetCameraComponent()->SetConstraintAspectRatio(false);
    }
    ArtView = (ArtView + 1) % 3;
    if (ArtView == 0)
    {
        PC->PopInputComponent(ArtInput);
        PC->SetViewTarget(this);
        return;
    }
    if (ArtView == 1)
    {
        ClearPilotInput();
        SetScope(false);
        DriveInput = SteerInput = 0.f;
        HeldFireSlots = 0;
        bFreeLook = bInvertArmLock = false;
        FullStop();
        ArtAzimuth = -28.f;
        ArtElevation = 4.5f;
        ArtRadius = MechChassis::StockRackHeight * 2.5f;
        PC->PushInputComponent(ArtInput);
    }
    UpdateArtCamera();
    PC->SetViewTarget(ArtCamera);
}

void ARangeWalker::UpdateArtCamera()
{
    FVector Focus;
    FVector Position;
    float Fov;
    if (ArtView == 1)
    {
        const auto* Range = GetWorld()->GetAuthGameMode<ARangeGameMode>();
        const auto* Subject = Range ? Range->GetRangeTarget() : nullptr;
        if (!Subject) return;
        const double Closeness = FMath::Clamp((2.5 - ArtRadius / MechChassis::StockRackHeight) / 1.35, 0., 1.);
        Focus = Subject->GetActorLocation() + FVector(0,0,MechChassis::StockRackHeight * (.48 + .20 * Closeness) - Subject->ActualHalfHeight());
        const FRotator Orbit(ArtElevation, Subject->GetActorRotation().Yaw + ArtAzimuth, 0.);
        Position = Focus + Orbit.Vector() * ArtRadius;
        FHitResult Obstruction;
        FCollisionQueryParams Ray(SCENE_QUERY_STAT(QuarryOrbit), false, Subject);
        Ray.AddIgnoredActor(this);
        if (GetWorld()->SweepSingleByChannel(Obstruction, Focus, Position, FQuat::Identity, ECC_Camera,
                FCollisionShape::MakeSphere(14.f), Ray))
            Position = Obstruction.Location;
        Fov = 42.f;
    }
    else
    {
        const auto* Range=GetWorld()->GetAuthGameMode<ARangeGameMode>();
        if (!Range || !Range->GetArena()) return;
        Focus=Range->GetArena()->GetSite(TEXT("Theta"));
        Position=Focus+FVector(-67000.,-42500.,38600.);
        Fov=62.f;
    }
    ArtCamera->SetActorLocationAndRotation(Position, (Focus - Position).Rotation());
    ArtCamera->GetCameraComponent()->SetFieldOfView(Fov);
}

void ARangeWalker::OrbitYaw(float Value)
{
    if (ArtView == 1) ArtAzimuth = FRotator::NormalizeAxis(ArtAzimuth + Value*.18f);
}

void ARangeWalker::OrbitPitch(float Value)
{
    if (ArtView == 1) ArtElevation = FMath::Clamp(ArtElevation + Value*.18f, -4.f, 62.f);
}

void ARangeWalker::ArtCloser() { ArtRadius = FMath::Max(MechChassis::StockRackHeight * .8f, ArtRadius / 1.17f); }
void ARangeWalker::ArtFarther() { ArtRadius = FMath::Min(MechChassis::StockRackHeight * 3.3f, ArtRadius * 1.17f); }
