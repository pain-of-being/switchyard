#include "RangeCataphractTrialCheck.h"
#include "RangeCataphractTarget.h"
#include "RangeGameMode.h"
#include "RangeNativeHitModel.h"
#include "TimberWolfMeshComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

ARangeCataphractTrialCheck::ARangeCataphractTrialCheck()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
}

void ARangeCataphractTrialCheck::Start(ARangeCataphractTarget& Study)
{
    auto* Check = Study.GetWorld()->SpawnActor<ARangeCataphractTrialCheck>();
    if (!Check) { FPlatformMisc::RequestExitWithStatus(false, 1); return; }
    Check->Target = &Study;
    Check->AddTickPrerequisiteActor(&Study);
    Check->SpawnHeading = Study.GetActorRotation().Yaw;
    Check->Origin = Study.GetActorLocation();
    auto* Controller = Study.GetWorld()->GetFirstPlayerController();
    const APawn* Pilot = Controller ? Controller->GetPawn() : nullptr;
    Check->ViewSide = Pilot ? (Pilot->GetActorLocation() - Check->Origin).GetSafeNormal2D() : Study.GetActorRightVector();
    if (Study.IsAtlasStudy())
    {
        if (FParse::Value(FCommandLine::Get(), TEXT("AtlasStudyPhoto="), Check->AtlasPhoto))
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(Check->AtlasPhoto), true);
    }
    else if (FParse::Value(FCommandLine::Get(), TEXT("CataphractStudyFrames="), Check->Frames))
        IFileManager::Get().MakeDirectory(*Check->Frames, true);
}

void ARangeCataphractTrialCheck::CheckArmor()
{
    auto* Study = Target.Get();
    auto* Mode = GetWorld()->GetAuthGameMode<ARangeGameMode>();
    if (!Study || !Mode || !Study->GetNativeHull()) return;
    const auto* Mesh = Study->GetChassisMesh();
    // Trace either side of actual posed facets, through the same dispatch that a fired shot uses.
    // Every non-torso region has one pool. Each torso has a separately authored rear.
    for (const auto& Part : Study->GetNativeHull()->Parts)
    {
        const uint32 Flag = 1u << (Part.Region + (Part.bRear ? 8 : 0));
        if (ArmorFacings & Flag) continue;
        const auto World = Mesh->GetBindToPose(Part.Bone) * Mesh->GetComponentTransform();
        for (int32 I = 0; I + 2 < Part.Indices.Num(); I += 3)
        {
            const FVector A = World.TransformPosition(Part.Points[Part.Indices[I]]);
            const FVector B = World.TransformPosition(Part.Points[Part.Indices[I+1]]);
            const FVector C = World.TransformPosition(Part.Points[Part.Indices[I+2]]);
            const FVector N = FVector::CrossProduct(B-A, C-A).GetSafeNormal();
            const FVector P = (A+B+C) / 3.;
            const auto Contact = Mode->TraceRange(P + N * 3., P - N * 3., nullptr);
            if (Contact.Walker != Study || int32(Contact.Region) != Part.Region ||
                (Contact.Facing == MechChassis::EArmorFacing::Rear) != Part.bRear) continue;
            ArmorFacings |= Flag;
            const auto Before = Study->GetDamageModel().GetHealth(Contact.Region);
            const auto Result = Study->ApplySurfaceDamage(Contact, 1.f);
            const auto After = Study->GetDamageModel().GetHealth(Contact.Region);
            if (Result.ArmorDamage == 1.f && Before.Structure == After.Structure &&
                (Part.bRear ? Before.RearArmor - After.RearArmor == 1.f && Before.FrontArmor == After.FrontArmor
                            : Before.FrontArmor - After.FrontArmor == 1.f && Before.RearArmor == After.RearArmor))
                ++Wounds;
            break;
        }
    }
}

void ARangeCataphractTrialCheck::Capture(double T)
{
    if (Frames.IsEmpty() && AtlasPhoto.IsEmpty()) return;
    auto* PC = GetWorld()->GetFirstPlayerController();
    auto* Study = Target.Get();
    if (!PC || !Study) return;
    if (!Frames.IsEmpty() && !bSeatShot && T >= .65)
    {
        FScreenshotRequest::RequestScreenshot(Frames / TEXT("PilotSeat.png"), false, false);
        bSeatShot = true;
        return;
    }
    if (T >= 42.)
    {
        if (PC->GetViewTarget() != PC->GetPawn())
        {
            PC->SetViewTarget(PC->GetPawn());
            if (auto* HUD = PC->GetHUD()) HUD->bShowHUD = true;
        }
        if (!Frames.IsEmpty() && !bReadoutShot && T >= 43.3)
        {
            FScreenshotRequest::RequestScreenshot(Frames / TEXT("TargetCard.png"), false, false);
            bReadoutShot = true;
        }
        return;
    }
    if (T < 1.) return;
    if (!Camera.IsValid())
    {
        Camera = GetWorld()->SpawnActor<ACameraActor>();
        if (!Camera.IsValid()) return;
        Camera->GetCameraComponent()->SetFieldOfView(Study->IsAtlasStudy() ? 63.f : 53.f);
        if (auto* HUD = PC->GetHUD()) HUD->bShowHUD = false;
        PC->SetViewTarget(Camera.Get());
    }
    const FVector Center = Study->GetActorLocation() + FVector(0,0,35.);
    // Hold the camera on the pilot's side of the lane. A planted turn exposes the opposite face naturally.
    const FVector Track = FMath::Lerp(Origin, Study->GetActorLocation(), .55);
    FVector Offset = ViewSide * 3100.;
    if (Study->IsAtlasStudy())
    {
        // A front three-quarter view stays clear of the stationary pilot behind the lane.
        const FVector Facing = FRotator(0., SpawnHeading, 0.).Vector();
        Offset = (ViewSide + Facing).GetSafeNormal2D() * 3000.;
    }
    FVector Lens = Track + Offset + FVector(0,0,210.);
    FHitResult Cover;
    if (GetWorld()->LineTraceSingleByObjectType(Cover, Center, Lens, FCollisionObjectQueryParams(ECC_WorldStatic),
        FCollisionQueryParams(SCENE_QUERY_STAT(CataphractCamera), true, Study)))
        Lens = Cover.ImpactPoint + (Center-Lens).GetSafeNormal() * 35.;
    Camera->SetActorLocationAndRotation(Lens, (Center-Lens).Rotation());
    if (!AtlasPhoto.IsEmpty())
    {
        if (T >= 4. && Number == 0)
        {
            FScreenshotRequest::RequestScreenshot(AtlasPhoto, false, false);
            ++Number;
        }
        return;
    }
    if ((T >= 2. && T < 8.) || (T >= 10. && T < 13.) || (T >= 16. && T < 21.) || (T >= 26. && T < 30.))
        FScreenshotRequest::RequestScreenshot(Frames / FString::Printf(TEXT("CTF-%05d.png"), Number++), false, false);
}

void ARangeCataphractTrialCheck::Tick(float Seconds)
{
    Super::Tick(Seconds);
    auto* Study = Target.Get();
    if (!Study) { FPlatformMisc::RequestExitWithStatus(false, 1); return; }
    const auto* Mesh = Study->GetChassisMesh();
    const double T = Study->GetCourseTime();
    WallTime += Seconds;
    const auto* PC = GetWorld()->GetFirstPlayerController();
    auto* Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
    if (!bTargeted && Pilot && T >= .3 && Pilot->IsSensorContact(Study))
    {
        Pilot->CycleContact(1);
        bTargeted = Pilot->GetSelectedContact() == Study;
    }
    Capture(T);
    if (!bArmorChecked && T > 17.)
    {
        CheckArmor();
        bArmorChecked = true;
    }
    if (T > 1. && T < 43.)
    {
        const bool Grounded = Study->GetSystems().bGrounded;
        if (!Grounded) ++AirSamples;
        for (int32 I = 0; I < 2; ++I)
        {
            const bool Planted = Grounded && Mesh->IsFootPlanted(I);
            const int32 Contacts = Mesh->GetFootfallCount(I);
            const auto Ankle = Mesh->GetSocketTransform(I ? TEXT("Foot_R") : TEXT("Foot_L"));
            if (Planted && bOnSupport[I] && LastContact[I] == Contacts)
            {
                ++SupportSamples;
                MaxSlip = FMath::Max(MaxSlip, FVector::Dist(Support[I].GetLocation(), Ankle.GetLocation()));
                MaxTwist = FMath::Max(MaxTwist, double(FMath::RadiansToDegrees(Support[I].GetRotation().AngularDistance(Ankle.GetRotation()))));
            }
            else Support[I] = Ankle;
            bOnSupport[I] = Planted;
            LastContact[I] = Contacts;
        }
        Forward = FMath::Max(Forward, double(Study->GetSpeed()));
        Reverse = FMath::Min(Reverse, double(Study->GetSpeed()));
        MaxTurn = FMath::Max(MaxTurn, FMath::Abs(FMath::FindDeltaAngleDegrees(SpawnHeading, Study->GetActorRotation().Yaw)));
    }
    if (T < 43.7 && WallTime < 75.) return;
    const int32 Left = Mesh->GetFootfallCount(0), Right = Mesh->GetFootfallCount(1);
    constexpr uint32 Expected = 0xff | (1u<<8) | (1u<<14) | (1u<<15);
    const double Return = FVector::Dist2D(Origin, Study->GetActorLocation());
    const bool Settled = Mesh->IsFootPlanted(0) && Mesh->IsFootPlanted(1) && Mesh->GetGaitWeight() < .02f;
    const bool Scanned = bTargeted && Pilot && Pilot->GetSelectedContact() == Study && Pilot->GetTargetScanFraction() >= 1.;
    bool Readout = true;
    if (Study->IsAtlasStudy())
    {
        constexpr const TCHAR* ExpectedWeapons[] = {TEXT("AC/20"), TEXT("LRM 20"), TEXT("SRM 6"),
            TEXT("MEDIUM LASER"), TEXT("MEDIUM LASER"), TEXT("MEDIUM LASER"), TEXT("MEDIUM LASER")};
        Readout = FCString::Strcmp(Study->GetChassisLabel(), TEXT("ATLAS AS7-D")) == 0;
        bool bOnline = false;
        for (int32 I = 0; I < UE_ARRAY_COUNT(ExpectedWeapons); ++I)
        {
            const TCHAR* Name = Study->GetScanWeapon(I, bOnline);
            Readout &= Name && bOnline && FCString::Strcmp(Name, ExpectedWeapons[I]) == 0;
        }
        Readout &= Study->GetScanWeapon(UE_ARRAY_COUNT(ExpectedWeapons), bOnline) == nullptr;
        if (!AtlasPhoto.IsEmpty()) Readout &= Number == 1 && IFileManager::Get().FileSize(*AtlasPhoto) > 0;
        UE_LOG(LogTemp, Display, TEXT("Atlas stock scan | %s | AC/20, LRM 20, SRM 6, four medium lasers | valid=%d"), Study->GetChassisLabel(), Readout);
    }
    const bool Pass = Readout && Scanned && ArmorFacings == Expected && Wounds == 11 && Left >= 4 && Right >= 4 && SupportSamples >= 40 &&
        MaxSlip < 2. && MaxTwist < 1. && Forward > 200. && Reverse < -90. && MaxTurn > 175. && Return < 100. && Settled;
    UE_LOG(LogTemp, Display, TEXT("%s trial %s | contact samples=%d planted slip=%.3f cm twist=%.3f deg | landings L=%d R=%d | max forward=%.1f reverse=%.1f cm/s turn=%.1f deg return=%.1f cm airborne frames=%d settled=%d | armor mask=%04x correct damage=%d/11 | target scanned=%d saved frames=%d"),
        Study->IsAtlasStudy() ? TEXT("Atlas") : TEXT("Cataphract"), Pass ? TEXT("PASSED") : TEXT("FAILED"), SupportSamples, MaxSlip, MaxTwist, Left, Right, Forward, Reverse, MaxTurn,
        Return, AirSamples, Settled, ArmorFacings, Wounds, Scanned, Number);
    SetActorTickEnabled(false);
    FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
}
