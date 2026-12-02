// The heavy models are art previews. Exercise their cooked geometry on real empty Lab mounts.
#include "TimberWolfBallisticFits.h"

namespace
{
bool CheckBallisticExit(ARangeWalker& Pilot, int32 Mount, const Armory::FWeaponDefinition& Weapon,
    const UStaticMeshComponent& Model)
{
    const auto* Skin = Pilot.GetChassisMesh();
    const auto& HP = TimberWolf::Hardpoints[Mount];
    const bool Left = HP.Region == ERegion::LeftArm || HP.Region == ERegion::LeftTorso;
    const auto Port = TimberWolf::PortForMount(Pilot.GetArsenal().GetLoadout(), Mount);
    const auto Base = TimberWolf::PortExit(Port, Left);
    const auto Delta = TimberWolf::WeaponTipOffset(Port, Left, Weapon.Id);
    if (!Delta || !Model.DoesSocketExist(RangeWeaponArt::Exit)) return false;
    // Pose the independently measured chest/arm tip directly, bypassing the fitting transform.
    const FVector Rest(Base.X + Delta->X, Base.Y + Delta->Y, Base.Z + Delta->Z);
    const FTransform Joint = Skin->GetBindToPose(Model.GetAttachSocketName()) * Skin->GetComponentTransform();
    const FVector Actual = Model.GetSocketLocation(RangeWeaponArt::Exit);
    const FVector Axis = Model.GetForwardVector();
    FTimberWolfSurfaceHit Obstacle;
    return Actual.Equals(Joint.TransformPosition(Rest), .05) &&
        Axis.Equals(Joint.GetUnitAxis(EAxis::X), .001) &&
        !Skin->TraceSurface(Actual + Axis * .2, Actual + Axis * 300., Obstacle);
}

UStaticMeshComponent* FitProofModel(ARangeWalker& Pilot, int32 Mount, const Armory::FWeaponDefinition& Weapon)
{
    auto* Model = Pilot.GetFittedModel(Mount);
    if (!Model || *Pilot.GetArsenal().GetLoadout().ItemIdAt(Mount)) return nullptr;
    const FString Name = UTF8_TO_TCHAR(Weapon.Look.Mesh);
    const FString Path = FString::Printf(TEXT("/Game/Switchyard/Weapons/%s.%s"), *Name, *Name);
    auto* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
    const auto Seat = Pilot.GetWeaponSeatTransform(Mount, Mesh, Weapon.Id);
    if (!Seat) return nullptr;
    Model->SetStaticMesh(Mesh);
    Model->SetRelativeTransform(*Seat);
    Model->SetVisibility(true);
    return CheckBallisticExit(Pilot, Mount, Weapon, *Model) ? Model : nullptr;
}

bool CheckStackedGuns(ARangeWalker& Pilot, ERegion Region, const Armory::FWeaponDefinition& Below,
    const Armory::FWeaponDefinition& Above)
{
    const bool Left = Region == ERegion::LeftTorso;
    auto* Lower = FitProofModel(Pilot, Armory::MountIndex(Region, Left ? 2 : 0), Below);
    auto* Upper = FitProofModel(Pilot, Armory::MountIndex(Region, Left ? 3 : 2), Above);
    if (!Lower || !Upper) return false;
    // Complete native bounds, including feed, rear sleeve and collars, in the upper gun's local axes.
    const auto Relative = Lower->GetComponentTransform().GetRelativeTransform(Upper->GetComponentTransform());
    const auto LowerBox = Lower->GetStaticMesh()->GetBoundingBox().TransformBy(Relative);
    const double Gap = Upper->GetStaticMesh()->GetBoundingBox().Min.Z - LowerBox.Max.Z;
    UE_LOG(LogTemp, Display, TEXT("Heavy fit | %s | lower %s | upper %s | vertical clearance %.3f cm"),
        Left ? TEXT("left") : TEXT("right"), UTF8_TO_TCHAR(Below.Id), UTF8_TO_TCHAR(Above.Id), Gap);
    return Gap > 0.;
}
}

void FRangeControlSmoke::ScriptHeavyBallisticFit()
{
    Tap(EKeys::L);
    Do([this]
    {
        if (auto Lab = Pilot.GetMechLab())
        {
            for (auto Region : {ERegion::LeftArm, ERegion::RightArm, ERegion::LeftTorso, ERegion::RightTorso})
            {
                const bool Arm = Region == ERegion::LeftArm || Region == ERegion::RightArm;
                Lab->SetSectionVersion(Region, Arm ? "B" : "EBBM");
                for (int32 Local = 0; Local < Armory::MountCount(Region); ++Local)
                    if (Lab->GetDraft().IsActive(Armory::MountIndex(Region, Local)))
                        Lab->SetSocketWeapon(Region, Local, nullptr);
            }
            Lab->ApplyDraft();
        }
    });
    Do([this]
    {
        auto* Gauss = Range.GetWorld()->SpawnActor<ARangeGaussPreview>();
        Count = 0;
        if (!Gauss) return;
        // Occupied chin, inactive arm, empty energy and empty missile, followed by a valid ballistic arm.
        const bool Guards = !Gauss->MountAt(Pilot, 5) && !Gauss->MountAt(Pilot, 2) &&
            !Gauss->MountAt(Pilot, 4) && !Gauss->MountAt(Pilot, 8);
        const bool Mounted = Gauss->MountAt(Pilot, 1);
        const auto* Rifle = Gauss->GetRifle();
        const auto* Charge = FindObject<UAudioComponent>(Gauss, TEXT("BankAndDischarge"));
        const auto* Hold = FindObject<UAudioComponent>(Gauss, TEXT("HeldCurrent"));
        if (Guards && Mounted && CheckBallisticExit(Pilot, 1, Armory::GaussRifle, *Rifle) && Charge && Hold &&
            Charge->GetComponentLocation().Equals(Rifle->GetSocketLocation(RangeWeaponArt::Exit), .05) &&
            Hold->GetComponentLocation().Equals(Charge->GetComponentLocation(), .05)) ++Count;
        Gauss->Destroy();
        for (const auto* Weapon : {&Armory::GaussRifle, &Armory::UltraAutoCannon10})
            for (int32 Mount : {0, 1}) if (FitProofModel(Pilot, Mount, *Weapon)) ++Count;
    });
    Expect(TEXT("Gauss audio and lip share the posed ballistic exit, guards reject other mounts, both heavy arms clear the chassis"),
        [this] { return Count == 5; });

    FString Directory;
    const bool Photos = FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory);
    if (Photos) Do([this]
    {
        MountPhoto = Range.GetWorld()->SpawnActor<ACameraActor>();
        if (!MountPhoto.IsValid()) return;
        const auto* Skin = Pilot.GetChassisMesh();
        const auto* Port = Pilot.GetFittedModel(6);
        const FVector Base = Skin->GetSocketLocation(Port->GetAttachSocketName());
        const auto Joint = Skin->GetBindToPose(Port->GetAttachSocketName()) * Skin->GetComponentTransform();
        const FVector Eye = Base + Joint.TransformVectorNoScale(FVector(675, 600, 287.5));
        const FVector Focus = Base + Joint.TransformVectorNoScale(FVector(75, 0, 47.5));
        MountPhoto->SetActorLocationAndRotation(Eye, (Focus - Eye).Rotation());
        MountPhoto->GetCameraComponent()->SetConstraintAspectRatio(false);
        MountPhoto->GetCameraComponent()->SetFieldOfView(34.f);
        Controller.SetViewTarget(MountPhoto.Get());
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
    });
    const bool StackedTorsos = OffersLayouts({{ERegion::LeftTorso, "EBBM"}, {ERegion::RightTorso, "EBBM"}});
    if (!StackedTorsos) Do([] { LogSkippedLayouts(TEXT("the stacked TBR-N torso pairs")); });
    for (const auto* Lower : {&Armory::GaussRifle, &Armory::UltraAutoCannon10, &Armory::MachineGun})
        for (const auto* Upper : {&Armory::GaussRifle, &Armory::UltraAutoCannon10, &Armory::MachineGun})
        {
            if (!StackedTorsos || (Lower == &Armory::MachineGun && Upper == Lower)) continue;
            Do([this, Lower, Upper]
            {
                const bool Left = CheckStackedGuns(Pilot, ERegion::LeftTorso, *Lower, *Upper);
                const bool Right = CheckStackedGuns(Pilot, ERegion::RightTorso, *Lower, *Upper);
                Count = Left && Right;
            });
            const FString Label = FString::Printf(TEXT("both TBR-N torso pairs have a clear bore and positive full-mesh gap with %s below %s"),
                UTF8_TO_TCHAR(Lower->Id), UTF8_TO_TCHAR(Upper->Id));
            Expect(*Label, [this] { return Count == 1; });
            if (Photos && Lower == &Armory::GaussRifle && Upper == &Armory::UltraAutoCannon10)
                Capture(TEXT("HeavyFit-GaussLower.png"));
            if (Photos && Lower == &Armory::UltraAutoCannon10 && Upper == &Armory::GaussRifle)
                Capture(TEXT("HeavyFit-GaussUpper.png"));
        }
    if (Photos) Do([this]
    {
        Controller.SetViewTarget(&Pilot);
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = true;
        if (MountPhoto.IsValid()) MountPhoto->Destroy();
        MountPhoto.Reset();
    });
    Tap(EKeys::L);
    Do([this] { if (auto Lab = Pilot.GetMechLab()) { Lab->RestoreStarterFit(); Lab->ApplyDraft(); } });
}
