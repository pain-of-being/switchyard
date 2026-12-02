#include "RangeMissileLaunchAudit.h"
// The same two-process donor check can visit many owned bays per process. Travel uses the
// normal selected-mech deployment path and leaves the private pilot save intact for reload.
namespace
{
struct FStockRosterRun
{
    TArray<FString> Variants;
    TMap<FString, TMap<int32, int32>> Mouths;
    int32 Next = 0;
    bool bEnabled = false;
    bool bRequested = false;
    bool bFailed = false;
    bool bReload = false;
    double RepeatDeadline = 0.;

    FStockRosterRun()
    {
        FString Filename;
        bEnabled = FParse::Value(FCommandLine::Get(), TEXT("RangeRosterList="), Filename);
        bReload = FParse::Param(FCommandLine::Get(), TEXT("RangeStockCanaryReload"));
        if (bEnabled && (!FFileHelper::LoadFileToStringArray(Variants, *Filename) || Variants.IsEmpty()))
        {
            UE_LOG(LogTemp, Error, TEXT("Cannot read roster variants from %s"), *Filename);
            bFailed = true;
        }
        TArray<FString> Lines;
        if (bEnabled && FFileHelper::LoadFileToStringArray(Lines, *(Filename + TEXT(".tubes"))))
            for (const FString& Line : Lines)
            {
                TArray<FString> Fields;
                Line.ParseIntoArrayWS(Fields);
                if (Fields.Num() == 3)
                    Mouths.FindOrAdd(Fields[0]).Add(FCString::Atoi(*Fields[1]), FCString::Atoi(*Fields[2]));
            }
    }

    int32 DonorMouths(const FString& Variant, int32 Slot) const
    {
        const auto* Row = Mouths.Find(Variant);
        return Row ? Row->FindRef(Slot) : 0;
    }

    bool UsesBeaconMuzzle(const FString& Variant, int32 Slot, const Armory::FWeaponDefinition* Weapon) const
    {
        const auto* Row = Mouths.Find(Variant);
        const int32* Exported = Row ? Row->Find(Slot) : nullptr;
        return Weapon && Weapon->IsNARC() && Exported && *Exported == 0;
    }

    void Record(bool bSuccess)
    {
        UE_LOG(LogTemp, Display, TEXT("Stock roster %s | %s | %s"), bReload ? TEXT("Reload") : TEXT("Fly"),
            *Variants[Next], bSuccess ? TEXT("PASSED") : TEXT("FAILED"));
        bFailed |= !bSuccess;
        bRequested = false;
        ++Next;
    }

    bool Select(ARangeWalker& Walker, const FString& Current)
    {
        while (Variants.IsValidIndex(Next))
        {
            if (Current == Variants[Next]) return true;
            if (!bRequested)
            {
                const FName Id(*Variants[Next]);
                const auto Inventory = RangeMechInventory::Load();
                const auto* Owned = Inventory.Owned.FindByPredicate([Id](const auto& Bay) { return Bay.ChassisId == Id; });
                if (Owned && RangeMechInventory::SelectOwned(Owned->Id))
                {
                    bRequested = true;
                    UGameplayStatics::OpenLevel(&Walker, FName(*Walker.GetWorld()->GetOutermost()->GetName()), true, TEXT("Deploy"));
                    return false;
                }
            }
            UE_LOG(LogTemp, Warning, TEXT("Could not deploy roster variant %s (currently %s)"), *Variants[Next], *Current);
            Record(false);
        }
        FPlatformMisc::RequestExitWithStatus(false, bFailed ? 1 : 0);
        return false;
    }
};
}
// Measured points on the original fitted faces. Probe the same patch equipped, empty and rewound.
void FRangeSmokeCheck::CheckStockBatch()
{
    const auto& Arsenal = Pilot.GetArsenal();
    const auto& Fit = Arsenal.GetLoadout();
    auto* Mesh = Pilot.GetChassisMesh();
    const FString Variant(UTF8_TO_TCHAR(Fit.Chassis().StockLabel));
    static FStockRosterRun Roster;
    if (Roster.bEnabled && !Roster.Select(Pilot, Variant)) return;
    const auto PressAlpha = [&]()
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeRosterMouthAudit")))
            RangeMissileLaunchAudit::Begin(&Pilot);
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeRosterAudio")))
        {
            // Capture the actual mixer while the stock group fires, including short rotary and MG ticks.
            const TWeakObjectPtr<APlayerController> PC(Pilot.GetWorld()->GetFirstPlayerController());
            FApp::SetUnfocusedVolumeMultiplier(1.f);
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
                [PC, Variant, Elapsed = 0.f, Heard = TSet<FString>{}](float Delta) mutable
                {
                    if (!PC.IsValid()) return false;
                    TArray<FString> Lines;
                    PC->ConsoleCommand(TEXT("au.Debug.ListWaves"), false).ParseIntoArrayLines(Lines);
                    for (const FString& Line : Lines)
                    {
                        const int32 Start = Line.Find(TEXT("/Game/Switchyard/Audio/Trump/OctoberWeapons/"));
                        if (Start == INDEX_NONE) continue;
                        FString Path, Owner;
                        if (!Line.Mid(Start).Split(TEXT(" "), &Path, &Owner)) Path = Line.Mid(Start);
                        if (Heard.Contains(Path)) continue;
                        Heard.Add(Path);
                        UE_LOG(LogTemp, Display, TEXT("Stock weapon mixer | %s | %s"), *Variant, *Path);
                    }
                    Elapsed += Delta;
                    return Elapsed < 2.f;
                }));
        }
        Input(EKeys::Backslash, IE_Pressed, 1.f);
    };
    const auto CompleteStock = [&](bool Success)
    {
        if (Roster.bEnabled)
        {
            Roster.Record(Success);
            Roster.Select(Pilot, Variant);
        }
        else FPlatformMisc::RequestExitWithStatus(false, Success ? 0 : 1);
    };
    if (Fit.IsDragonSlayer())
    {
        const int32 Step = StockPortStep++;
        const int32 Station = Step / 4;
        switch (Step % 4)
        {
        case 0:
            Tap(EKeys::L);
            break;
        case 1:
        {
            const auto Lab = Pilot.GetMechLab();
            bool Edited = Lab.IsValid();
            if (Lab)
            {
                Edited &= Lab->SetFittedEngine(Armory::DragonSlayerStock.GetEngine());
                Edited &= Lab->SetSocketWeapon(ERegion::LeftArm,0,nullptr);
                Edited &= Lab->SetSocketWeapon(ERegion::RightTorso,0,nullptr);
                Edited &= Lab->SetSocketWeapon(ERegion::RightTorso,1,nullptr);
                for (int Local : {0,1})
                {
                    Edited &= Lab->SetSocketWeapon(ERegion::RightArm,Local,Local == Station ? Armory::AutoCannon10.Id : nullptr);
                    Edited &= Lab->SetSocketWeapon(ERegion::LeftTorso,Local,Armory::ISLRM15.Id);
                }
                const auto& Draft = Lab->GetDraft();
                UE_LOG(LogTemp, Display, TEXT("Victor station %d draft | edits %d, %.2f t, slots fit %d"),
                    Station, Edited, Draft.TotalTons(), Draft.CriticalFit().bFits);
                Edited &= Lab->ApplyDraft();
            }
            Check(Edited,TEXT("Mech Lab applies one AC/10 and both LRM15s to the Victor"));
            break;
        }
        case 2:
            for (const auto& Seat : DragonSlayer::ImportedStations)
            {
                const int Slot = Seat.Mount;
                if (Slot != Armory::MountIndex(ERegion::RightArm, Station) &&
                    Seat.Item != 1028) continue;
                const auto* Model = Pilot.GetFittedModel(Slot);
                const auto Frame = Mesh->GetBindToPose(FName(Seat.Bone)) * Mesh->GetComponentTransform();
                const FVector Aim = Frame.TransformVectorNoScale(Seat.Rotation.GetAxisX());
                Check(DragonSlayer::ImportedStation(Fit,Slot) == &Seat && Model && Model->GetStaticMesh() &&
                    Model->GetStaticMesh()->GetFName() == FName(Seat.Mesh) && Model->DoesSocketExist(RangeWeaponArt::Exit) &&
                    FVector::Dist(Pilot.GetMuzzleLocation(Slot),Frame.TransformPosition(Seat.Tip)) < .1 &&
                    Model->GetForwardVector().Equals(Aim,.001), TEXT("posed Victor donor and its firing axes match the native station"));
                if (Model && Seat.Item == 1028)
                    for (int Tube = 0; Tube < 15; ++Tube)
                        Check(Model->DoesSocketExist(RangeWeaponArt::Tube(Tube)), TEXT("transplanted Victor launcher carries all fifteen mouths"));
            }
            Tap(EKeys::Backslash);
            break;
        default:
            Check(Arsenal.RemainingAmmo(Armory::EAmmo::AC10) == 19 && Arsenal.RemainingAmmo(Armory::EAmmo::LRM) == 150,
                TEXT("the fitted Victor cannon and both racks expend one shell and thirty missiles on alpha"));
            if (Station == 0) break;
            UE_LOG(LogTemp,Display,TEXT("Stock chassis batch | %s | %s"),*Variant,bPassed ? TEXT("PASSED") : TEXT("FAILED"));
            FPlatformMisc::RequestExitWithStatus(false,bPassed ? 0 : 1);
            return;
        }
        // Opening the Mech Lab pauses world timers. Poll its real UI on the application ticker.
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Self = AsShared()](float)
        {
            Self->CheckStockBatch();
            return false;
        }), .65f);
        return;
    }
    const auto* Art = RangeStockPort::Find(Fit);
    if (!Art)
    {
        UE_LOG(LogTemp, Error, TEXT("Stock batch could not deploy its selected chassis"));
        CompleteStock(false);
        return;
    }
    const bool Canary = FParse::Param(FCommandLine::Get(), TEXT("RangeStockCanary"));
    const auto& FactoryFit = Armory::FactoryFit(Fit);
    if (Variant == TEXT("SNV-BR") && StockPortStep == 0)
        Check(Fit.GetEngine() == Armory::FEngine{Armory::EEngineType::Standard, 270} &&
            Fit.JumpJetCount() == 3 && Fit.JumpJetLayout()[MechChassis::ToIndex(ERegion::Hull)] == 1 &&
            Fit.JumpJetLayout()[MechChassis::ToIndex(ERegion::LeftTorso)] == 1 &&
            Fit.JumpJetLayout()[MechChassis::ToIndex(ERegion::RightTorso)] == 1 &&
            Fit.MaxJumpJets() == 3 && Fit.GetSinkCount() == 17 && Fit.UsesDoubleSinks() && Fit.IsDeployable(),
            TEXT("the Boiler carries its Standard 270, three factory jets and seventeen double sinks"));
    bool HasStreak = false;
    double Hold = .1;
    int First = INDEX_NONE, Last = INDEX_NONE;
    for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
        if (FactoryFit.WeaponAt(Slot))
        {
            if (First == INDEX_NONE) First = Slot;
            Last = Slot;
            if (const auto* Weapon = Fit.WeaponAt(Slot))
            {
                Hold = FMath::Max(Hold, FMath::Max(Weapon->Projectile.Charge, Weapon->Projectile.SpinUp) + .1);
                if (Weapon->Projectile.Shells > 1)
                    Hold = FMath::Max(Hold, (Weapon->Projectile.Shells - 1) * Weapon->Projectile.ShellDelay + .05);
                HasStreak |= Weapon->Missile.bNeedsLock;
            }
        }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeStockCanaryReload")))
    {
        FString Requested;
        const bool Named = Roster.bEnabled || (FParse::Value(FCommandLine::Get(), TEXT("PilotChassis="), Requested) && Variant == Requested);
        const bool ChangedStation = First != Last;
        if (First == INDEX_NONE)
        {
            Check(Named && FactoryFit.Chassis().StationCount == 0 && Fit.WeaponCount() == 0 && Fit.IsDeployable(),
                TEXT("the saved unarmed escort returns to its native cockpit with zero stations"));
        }
        else Check(Named && First != INDEX_NONE && (!ChangedStation || !Fit.WeaponAt(Last)) &&
            Fit.WeaponCount() + int(ChangedStation) == FactoryFit.WeaponCount() && Arsenal.Groups.Members[First] == (1u << 5),
            TEXT("a new pilot process restored the removed station and the surviving gun's sixth firing group"));
        if (Variant == TEXT("ADR-CN"))
            Check(!Fit.AmmoIsAutomatic(Armory::EAmmo::MachineGunHalf) &&
                Fit.AmmoBins(ERegion::RightTorso, Armory::EAmmo::MachineGunHalf) == 1 &&
                Arsenal.MGRounds[ERegion::LeftTorso] == 2200 && Arsenal.MGRounds[ERegion::RightTorso] == 3300,
                TEXT("a new pilot process restores the moved half-ton MG bin and refills both torso feeds"));
        UE_LOG(LogTemp, Display, TEXT("Stock canary reload %s | %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), *Variant);
        CompleteStock(bPassed);
        return;
    }
    if (Roster.bEnabled && StockPortStep == 11)
    {
        bool Ready = Pilot.GetMissilesInFlight() == 0;
        for (int32 Slot = 0; Slot < Armory::SocketCount; ++Slot)
            if (Roster.DonorMouths(Variant, Slot) > 0 && Arsenal.Cycles[Slot].ReadyAt > Arsenal.Time)
                Ready = false;
        if (!Ready && Arsenal.Time < Roster.RepeatDeadline)
        {
            After(.20f, &FRangeSmokeCheck::CheckStockBatch);
            return;
        }
        Check(Ready, TEXT("the first salvo cleared and the racks recycled before measuring the second"));
        PressAlpha();
        StockPortStep = 12;
        After(.1f, &FRangeSmokeCheck::CheckStockBatch);
        return;
    }
    if (StockPortStep == 13)
    {
        Check(Pilot.GetSelectedContact() == &Target && Pilot.GetMissileLockFraction() >= 1.f,
            TEXT("the fitted Streak rack acquired its live contact before the alpha"));
        StockPortStep = 1;
        PressAlpha();
        After(float(Hold), &FRangeSmokeCheck::CheckStockBatch);
        return;
    }
    const bool bHoldTrigger = Roster.bEnabled || HasStreak || Hold > .1;
    if (bHoldTrigger && (StockPortStep == 1 || StockPortStep == 12))
    {
        if (StockPortStep == 1)
            for (int32 Slot = 0; Slot < Armory::SocketCount; ++Slot)
            {
                const auto* Gun = Fit.WeaponAt(Slot);
                if (!Gun || Gun->Projectile.Shells <= 1) continue;
                const auto& Cycle = Arsenal.Cycles[Slot];
                const double Span = Cycle.LastEmission - Cycle.LastStart;
                Check(Cycle.LastStart >= 0. && !Cycle.ShellsLeft &&
                    FMath::Abs(Span - (Gun->Projectile.Shells - 1) * Gun->Projectile.ShellDelay) < .009,
                    TEXT("the Ultra cannon discharged the complete burst at its donor cadence"));
                UE_LOG(LogTemp, Display, TEXT("Stock Ultra volley | %s | station %d | %d shells in %.3f s"),
                    *Variant, Slot, Gun->Projectile.Shells, Span);
            }
        const bool SecondSalvo = StockPortStep == 12;
        bool RepeatForOversize = false;
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeRosterMouthAudit")))
        {
            int32 Tested = 0;
            for (int32 Slot = 0; Slot < Armory::SocketCount; ++Slot)
            {
                const auto* Weapon = Fit.WeaponAt(Slot);
                const bool BeaconMuzzle = Roster.UsesBeaconMuzzle(Variant, Slot, Weapon);
                const int32 MouthCount = BeaconMuzzle ? 1 : Roster.DonorMouths(Variant, Slot);
                if (!Weapon || !MouthCount) continue;
                TArray<int32> Counts;
                Counts.SetNumZeroed(MouthCount);
                int32 Sampled = 0;
                for (const auto& Missile : RangeMissileLaunchAudit::Departures)
                {
                    if (Missile.Hardpoint != Slot) continue;
                    ++Sampled;
                    Check(Counts.IsValidIndex(Missile.Tube), TEXT("live missile uses an existing native mouth"));
                    if (!Counts.IsValidIndex(Missile.Tube)) continue;
                    ++Counts[Missile.Tube];
                    const FName Exit = BeaconMuzzle ? RangeStockPort::Port(Slot) : RangeStockPort::Tube(Slot, Missile.Tube);
                    Check(FVector::Dist(Missile.Start, Mesh->GetSocketLocation(Exit)) < .5,
                        TEXT("live missile left its own posed donor mouth"));
                }
                // The next trigger starts at the first unused physical mouth of an oversized rack.
                const int32 Offset = SecondSalvo ? Weapon->Missile.Salvo % MouthCount : 0;
                if (Weapon->Missile.VolleySize >= Weapon->Missile.Salvo)
                    for (int32 Tube = 0; Tube < MouthCount; ++Tube)
                    {
                        const int32 Ordinal = (Tube + MouthCount - Offset) % MouthCount;
                        Check(Counts[Tube] == (Weapon->Missile.Salvo + MouthCount - 1 - Ordinal) / MouthCount,
                            TEXT("each volley continues through the measured physical donor mouths"));
                    }
                RepeatForOversize |= MouthCount > Weapon->Missile.Salvo;
                Check(Sampled > 0, TEXT("the native firing trial captured live rack departures"));
                UE_LOG(LogTemp, Display, TEXT("Stock roster mouths | %s | station %d | %d mouths | %d missiles sampled | first tube %d"),
                    *Variant, Slot, MouthCount, Sampled, Offset);
                ++Tested;
            }
            Check(Tested > 0, TEXT("the dedicated rack trial sampled at least one installed missile launcher"));
        }
        RangeMissileLaunchAudit::ObservedPilot = nullptr;
        Input(EKeys::Backslash, IE_Released, 0.f);
        if (RepeatForOversize && !SecondSalvo)
        {
            Roster.RepeatDeadline = Arsenal.Time + 20.;
            StockPortStep = 11;
            After(.25f, &FRangeSmokeCheck::CheckStockBatch);
            return;
        }
        // The arsenal samples released charge triggers on its next step.
        StockPortStep = 10;
        After(.1f, &FRangeSmokeCheck::CheckStockBatch);
        return;
    }
    if (bHoldTrigger && StockPortStep == 10) StockPortStep = 1;
    switch (StockPortStep++)
    {
    case 0:
    {
        if (Canary)
        {
            FString Requested;
            Check(Roster.bEnabled || (FParse::Value(FCommandLine::Get(), TEXT("PilotChassis="), Requested) && Requested == Variant),
                TEXT("startup selected the requested donor"));
            Check(Mesh->DoesSocketExist(RangeStockPort::Eye) &&
                FVector::Dist(Mesh->GetSocketLocation(RangeStockPort::Eye),Pilot.GetSightOrigin()) < 2.,
                TEXT("the pilot sight is seated at the authored cockpit eye"));
            const auto* Hull = LoadObject<URangeNativeHitModel>(nullptr, Art->HitModel);
            TSet<int32> Contacts;
            if (Hull)
            {
                for (const auto& Piece : Hull->Parts)
                {
                    if (Contacts.Contains(Piece.Region) || Piece.Bone.ToString().StartsWith(TEXT("Port_"))) continue;
                    const auto Posed = Mesh->GetBindToPose(Piece.Bone) * Mesh->GetComponentTransform();
                    for (int T = 0; T + 2 < Piece.Indices.Num(); T += 3)
                    {
                        const FVector A = Posed.TransformPosition(Piece.Points[Piece.Indices[T]]);
                        const FVector B = Posed.TransformPosition(Piece.Points[Piece.Indices[T + 1]]);
                        const FVector C = Posed.TransformPosition(Piece.Points[Piece.Indices[T + 2]]);
                        const FVector At = (A + B + C) / 3.;
                        const FVector Along = FVector::CrossProduct(B - A, C - A).GetSafeNormal() * 2.;
                        FTimberWolfSurfaceHit Hit;
                        if (Pilot.IntersectBody(At + Along, At - Along, Hit) && int32(Hit.Region) == Piece.Region &&
                            Hit.Bone == Piece.Bone && FVector::Dist(Hit.Point, At) < .2)
                        {
                            Contacts.Add(Piece.Region);
                            break;
                        }
                    }
                }
            }
            UE_LOG(LogTemp, Display, TEXT("Stock canary donor armor | %s | %d/8 regions"), *Variant, Contacts.Num());
            Check(Contacts.Num() == int(MechChassis::RegionCount), TEXT("live fire traces resolve every posed donor body region"));
        }
        // The bay uses the same default fit as a newly acquired chassis.
        const auto& Factory = Armory::FactoryFit(Fit);
        const double FactoryTons = Factory.SameChassis(Armory::StalkerStock) ? 78.5 : Factory.SameChassis(Armory::CenturionStock) ? 46. :
            Factory.SameChassis(Armory::CatapultStock) ? 58.5 : Factory.SameChassis(Armory::TrebuchetStock) ? 44. :
            Factory.SameChassis(Armory::LocustStock) ? 17. : -1.;
        Check(Fit.IsDeployable() && Pilot.HasRangeArt() && Pilot.IsNativeCockpitVisible() &&
            (FactoryTons < 0. || FMath::IsNearlyEqual(Factory.TotalTons(), FactoryTons, 1.e-6)) && Fit.WeaponCount() == Factory.WeaponCount() &&
            FMath::IsNearlyEqual(Fit.TotalTons(), Armory::DefaultBayFit(Factory).TotalTons(), 1.e-6),
            TEXT("stock bay deploys the complete native cockpit and its factory equipment"));
        Armory::FLoadout Received;
        TimberWolf::FGroupSetup ReceivedGroups;
        if (Fit.Chassis().TrainingOnly)
        {
            Check(Fit.Armor(ERegion::Cockpit) == 300 && Fit.Armor(ERegion::Hull) == 280 &&
                Fit.Armor(ERegion::Hull, true) == 280 && RangeDuelFit::Pack(Fit, Arsenal.Groups).IsEmpty(),
                TEXT("mission armor survives deployment and cannot enter a duel packet"));
            auto Wire = RangeDuelFit::Pack(Armory::TimberWolfStock, Arsenal.Groups);
            const int Id = Armory::FactoryIndex(Fit);
            Wire[1] = static_cast<uint8>(Id & 255);
            Wire[4] = static_cast<uint8>(Id >> 8);
            Check(!RangeDuelFit::Unpack(Wire, Received, ReceivedGroups), TEXT("authority rejects a forged mission chassis ID"));
        }
        else Check(RangeDuelFit::Unpack(RangeDuelFit::Pack(Fit,Arsenal.Groups), Received, ReceivedGroups) &&
            Received.SameChassis(Fit) && Received.WeaponCount() == Fit.WeaponCount() &&
            Received.GetEngine() == Fit.GetEngine() && ReceivedGroups.Members == Arsenal.Groups.Members, TEXT("authority reconstructs all fitted stations and groups"));
        if (Fit.SameChassis(Armory::BCTF3DCStock))
        {
            auto Edited = Factory;
            const auto Ammo = Armory::EAmmo::AC20;
            Check(Factory.CriticalFit().bFits &&
                Factory.AmmoBins(ERegion::Cockpit, Ammo) == 1 && !Edited.SetAmmoBins(ERegion::Cockpit, Ammo, 2) &&
                Edited.SetAmmoBins(ERegion::Cockpit, Ammo, 0) && Edited.SetAmmoBins(ERegion::RightTorso, Ammo, 1) && RangeDuelFit::Unpack(
                    RangeDuelFit::Pack(Edited, Arsenal.Groups), Received, ReceivedGroups) &&
                Received.AmmoBins(ERegion::Cockpit, Ammo) == 0 && Received.AmmoBins(ERegion::RightTorso, Ammo) == 1 &&
                Received.AmmoBins(ERegion::RightLeg, Ammo) == 2, TEXT("3D(C) moves its head bin alongside the right-torso AC/20 and laser in the duel fit"));
        }
        if (Fit.SameChassis(Armory::BCTF3DStock))
            Check(Received.BinCapacity(Armory::EAmmo::LB10X) == 23 && Received.BinCapacity(Armory::EAmmo::UltraAC5) == 40 &&
                Received.AmmoBins(ERegion::LeftTorso, Armory::EAmmo::LB10X) == 2 &&
                Received.AmmoBins(ERegion::RightTorso, Armory::EAmmo::UltraAC5) == 1,
                TEXT("authority preserves separate LB 10-X and UAC/5 factory feeds"));
        if (Variant == TEXT("ADR-CN"))
            Check(Fit.AmmoTons() == 2.5 && Fit.AmmoBins(ERegion::LeftTorso, Armory::EAmmo::MachineGun) == 1 &&
                Fit.AmmoBins(ERegion::LeftTorso, Armory::EAmmo::MachineGunHalf) == 1 &&
                Fit.AmmoBins(ERegion::RightTorso, Armory::EAmmo::MachineGun) == 1 &&
                Arsenal.MGRounds[ERegion::LeftTorso] == 3300 && Arsenal.MGRounds[ERegion::RightTorso] == 2200,
                TEXT("three donor MG bins provide 5500 rounds at 2.5 tons across both torsos"));
        struct FEdge { const char* Fit; int Slot; FVector Point, Out; double Lead = 80.; };
        const FEdge Edges[] = {
            {"STK-3F",7,{293.992,-235.078,1148.169},{.8,-.6,0.}},
            {"STK-3F",0,{-47.335,-370.176,1520.604},{1.,-.000008,0.},8.},
            {"CN9-A",1,{382.690,470.722,1073.879},{.999617,.020545,.018519}},
            {"CN9-A",16,{196.827,-13.616,997.141},{.141962,0.,-.989872}},
            {"CPLT-C1",0,{41.829,-399.061,1125.546},{.999996,.000001,-.002836}},
            {"TBT-5N",8,{89.561,179.414,1145.131},{.999996,-.001342,.002565}},
            {"LCT-1E",0,Canary ? FVector(-42.924,-248.734,691.712) : FVector(3.682,-253.503,690.650),{0.,-1.,0.},Canary ? 2. : 35.},
            {"LCT-1E",3,Canary ? FVector(-23.296,243.020,743.409) : FVector(13.518,253.535,730.513),{0.,1.,0.},Canary ? 2. : 35.}
        };
        for (const auto& Edge : Edges)
        {
            if (!Armory::SameId(Edge.Fit, Fit.Chassis().Id)) continue;
            const FName Gun(*FString::Printf(TEXT("Port_%d_Gun"),Edge.Slot));
            const auto At = Mesh->GetBindToPose(Gun) * Mesh->GetComponentTransform();
            const FVector Point = At.TransformPosition(Edge.Point);
            const FVector Out = At.TransformVectorNoScale(Edge.Out).GetSafeNormal();
            const FVector Start = Point + Out * Edge.Lead, End = Point - Out * 2.;
            FTimberWolfSurfaceHit Full, Empty, Old;
            FRangeDuelHistory History;
            History.Capture(Pilot,1.);
            const bool Contact = Pilot.IntersectBody(Start, End, Full);
            auto Unfitted = Fit;
            Unfitted.SetWeapon(Edge.Slot,nullptr);
            Mesh->SetMountLayout(Unfitted);
            const bool StillHit = Pilot.IntersectBody(Start, End, Empty);
            if (Variant == TEXT("CPLT-C1"))
            {
                const FName Door(TEXT("Port_0_Cover"));
                const auto DoorFrame = Mesh->GetBindToPose(Door) * Mesh->GetComponentTransform();
                const FVector DoorPoint = DoorFrame.TransformPosition(FVector(48.531,-325.839,1140.262));
                const FVector D = DoorFrame.TransformVectorNoScale(FVector(.999986,-.000034,-.005241));
                FTimberWolfSurfaceHit Blank;
                Check(Pilot.IntersectBody(DoorPoint + D * 10., DoorPoint - D * 2., Blank) &&
                    Blank.Bone == Door && FVector::Dist(Blank.Point, DoorPoint) < .3,
                    TEXT("empty Catapult rack door intercepts a shot on its own armor"));
            }
            History.Capture(Pilot,1.05);
            const bool Historical = History.Trace(Pilot, Start, End, 1., 1., Old);
            if (Fit.SameChassis(Armory::LocustStock))
            {
                auto Refit = Fit;
                const bool Swapped = Refit.SetWeapon(Edge.Slot, Edge.Slot == 0 ? Armory::ISSmallLaser.Id : Armory::ISMediumLaser.Id);
                Mesh->SetMountLayout(Refit);
                FTimberWolfSurfaceHit RefitHit;
                Check(Swapped && RangeStockPort::UsesStockGun(Refit,Edge.Slot) &&
                    Pilot.IntersectBody(Start,End,RefitHit) && RefitHit.Bone == Gun && FVector::Dist(RefitHit.Point,Point) < .3,
                    TEXT("swapping standard lasers preserves the original Locust housing and its shootable surface"));
            }
            Mesh->SetMountLayout(Fit);
            const double Error = FVector::Dist(Point,Full.Point);
            const bool OnPart = Contact && Full.Bone == Gun && Full.Region == Fit.RegionForMount(Edge.Slot) && Error < .3;
            const bool Removed = !StillHit || Empty.Bone != Gun;
            const bool Rewound = Historical && Old.Bone == Gun && FVector::Dist(Old.Point,Point) < .3;
            UE_LOG(LogTemp,Display,TEXT("Fitted armor edge | %s mount=%d hit=%s error=%.3f cm removed=%d rewind=%d"),
                *Variant,Edge.Slot,*Full.Bone.ToString(),Error,Removed,Rewound);
            Check(OnPart && Removed && Rewound, TEXT("equipped and historical shots use the measured fitting, an empty station sheds it"));
        }
        for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
        {
            const auto* Weapon = Fit.WeaponAt(Slot);
            if (!Weapon) continue;
            Check(Received.WeaponAt(Slot) == Weapon && Mesh->DoesSocketExist(RangeStockPort::Port(Slot)) && Pilot.GetMuzzleLocation(Slot).Equals(
                Mesh->GetSocketLocation(RangeStockPort::Port(Slot)),.1), TEXT("stock muzzle and replicated gun match the archive station"));
            const int32 MouthCount = Roster.bEnabled ? Roster.DonorMouths(Variant, Slot) : Weapon->Missile.Salvo;
            if (Roster.bEnabled && Weapon->Missile.Salvo > 0)
                Check((MouthCount > 0 || Roster.UsesBeaconMuzzle(Variant, Slot, Weapon)) &&
                    !Mesh->DoesSocketExist(RangeStockPort::Tube(Slot, MouthCount)),
                    TEXT("the native rack contains exactly its exported donor mouths"));
            for (int Tube = 0; Tube < MouthCount; ++Tube)
                Check(Mesh->DoesSocketExist(RangeStockPort::Tube(Slot,Tube)), TEXT("missile has its physical mouth"));
        }
        if (Fit.IsStalker())
        {
            // These cuts land well apart on the physical proxy and the visible mesh.
            // Exercise the game’s registered, complex-traced fitting component after cooking.
            struct FProxyCut { int Mount; const TCHAR* Name; FVector Start, Direction; double Distance; };
            const FProxyCut Cuts[] = {
                {7,TEXT("SM_LRM15"),{-62.182,72.675,128.773},{0,0,-1},53.132},
                {8,TEXT("SM_LRM15_R"),{-75.883,-59.887,47.329},{1,0,0},50.},
                {7,TEXT("SM_AutoCannon10"),{-670.775,-1.855,-45.558},{1,0,0},185.425}
            };
            for (const auto& Cut : Cuts)
            {
                auto* Model = Pilot.GetFittedModel(Cut.Mount);
                auto Draft = Fit;
                Draft.SetWeapon(Cut.Mount, Armory::ISLRM15.Id);
                const auto Donor = RangeWeaponArt::ResolveFittedModel(*Mesh,Draft,Cut.Mount);
                UStaticMesh* Gun = FCString::Strcmp(Cut.Name,TEXT("SM_AutoCannon10")) == 0 ?
                    LoadObject<UStaticMesh>(nullptr,TEXT("/Game/LocalPlaytests/StockWeapons/SM_AutoCannon10.SM_AutoCannon10")) : Donor.Mesh;
                Check(Model && Gun && Gun->GetFName() == FName(Cut.Name), TEXT("standalone donor resolves for the side of the mount"));
                if (!Model || !Gun) continue;
                UStaticMesh* Before = Model->GetStaticMesh();
                const auto PreviousSeat = Model->GetRelativeTransform();
                const auto PreviousCollision = Model->GetCollisionEnabled();
                Model->SetStaticMesh(Gun);
                Model->SetRelativeTransform(Donor.Seat);
                Model->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                const auto Frame = Model->GetComponentTransform();
                const FVector Start = Frame.TransformPosition(Cut.Start);
                FHitResult Contact;
                const bool Found = Model->LineTraceComponent(Contact,Start,
                    Frame.TransformPosition(Cut.Start + Cut.Direction * 800.),FCollisionQueryParams(SCENE_QUERY_STAT(StockFittedProxy),true));
                Model->SetStaticMesh(Before);
                Model->SetRelativeTransform(PreviousSeat);
                Model->SetCollisionEnabled(PreviousCollision);
                UE_LOG(LogTemp,Display,TEXT("Cooked fitting | %s | trace=%.3f cm archive=%.3f cm"),Cut.Name,
                    Found ? double(Contact.Distance) : -1., Cut.Distance);
                Check(Found && FMath::Abs(Contact.Distance - Cut.Distance) < .5,
                    TEXT("transplanted donor answers the original physics surface in the game"));
            }
        }
        if (!Roster.bEnabled) Capture(*(Variant + TEXT("-Cockpit.png")));
        if (bHoldTrigger)
        {
            for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
                if (Fit.WeaponAt(Slot))
                {
                    const FName Port = RangeStockPort::Port(Slot);
                    Check(Mesh->DoesSocketExist(Port) && FVector::Dist(Pilot.GetMuzzleLocation(Slot), Mesh->GetSocketLocation(Port)) < .3,
                        TEXT("each weapon fires from its posed donor port"));
                }
            // Mixed Gauss + laser alphas can legitimately shut down before the charged rifle
            // releases. This is a station-firing check; use the real pilot override to keep power.
            if (Hold > .1 && !Pilot.IsOverridingHeat()) Tap(EKeys::O);
            if (HasStreak)
            {
                Target.ResetTarget();
                const FVector Goal = Pilot.GetSightOrigin() + Pilot.GetWeaponAimDirection() * 11000.;
                Target.AddActorWorldOffset(Goal - Target.GetRegionCenter(ERegion::Hull));
                if (Pilot.GetSelectedContact() != &Target) Tap(EKeys::R);
                StockPortStep = 13;
                After(2.30f, &FRangeSmokeCheck::CheckStockBatch);
                return;
            }
            PressAlpha();
            After(float(Hold), &FRangeSmokeCheck::CheckStockBatch);
            return;
        }
        for (const FKey& Key : {EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five}) Tap(Key);
        After(FParse::Param(FCommandLine::Get(),TEXT("StockAudioCheck")) ? .20f : .65f,&FRangeSmokeCheck::CheckStockBatch);
        return;
    }
    case 1:
    {
        int Fired = 0;
        for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
            if (Fit.WeaponAt(Slot) && Arsenal.Cycles[Slot].ReadyAt > 0.) ++Fired;
        Check(Fired == int(Fit.WeaponCount()), TEXT("each factory group fires its installed guns"));
        if (Roster.bEnabled)
        {
            UE_LOG(LogTemp, Display, TEXT("Stock deployment | %s | %d guns fired | %.1f tons"), *Variant, Fired, Fit.TotalTons());
            if (FactoryFit.Chassis().StationCount == 0)
            {
                StockPortWalkStart = Pilot.GetActorLocation();
                Tap(EKeys::NumPadZero);
                After(2.f, &FRangeSmokeCheck::CheckStockBatch);
                return;
            }
            break;
        }
        if (FParse::Param(FCommandLine::Get(),TEXT("StockAudioCheck")))
        {
            const bool Alternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
            for (int Slot = 0; Slot < Armory::SocketCount; ++Slot)
            {
                const auto* Def = Fit.WeaponAt(Slot);
                if (!Def) continue;
                FString Name;
                switch (Def->ClientItemId)
                {
                case 1003: Name = TEXT("IS_Standard_Laser_Small"); break;
                case 1001: Name = TEXT("IS_Standard_Laser_Medium"); break;
                case 1008: Name = TEXT("IS_Standard_Laser_Large"); break;
                case 1020: Name = TEXT("AC10Fire"); break;
                default: continue;
                }
                const auto& Mount = TimberWolf::Hardpoints[Slot];
                const bool Laser = Def->Delivery == Armory::EDelivery::Beam;
                const FString Socket(UTF8_TO_TCHAR(Mount.Socket));
                const auto* Emitter = FindObject<UAudioComponent>(&Pilot, *(TEXT("Fire_") + Socket));
                const FString SoundPath = Emitter ? GetPathNameSafe(Emitter->Sound) : FString();
                const FString Expected = Alternate ? TEXT("/Game/Switchyard/Audio/Trump/") : TEXT("/Game/Switchyard/Audio/") + Name + TEXT(".") + Name;
                const bool Playing = Emitter && Emitter->IsPlaying();
                UE_LOG(LogTemp,Display,TEXT("Stock voice | %s | %s | playing=%d"),*Socket,*SoundPath,Playing);
                Check(Playing && (Alternate ? SoundPath.StartsWith(Expected) : SoundPath == Expected),
                    TEXT("the firing mount plays the live sound selected for its weapon, side and profile"));
                if (!Laser)
                {
                    const auto* Plate = Pilot.GetImpactEffects()->GetArmorSound(*Def);
                    Check(Plate && (Alternate ? Plate->GetPathName().StartsWith(Expected) : Plate->GetFName() == TEXT("AC10Armor")),
                        TEXT("the AC/10 armor cue follows the selected profile"));
                }
            }
        }
        Input(EKeys::SpaceBar, IE_Pressed, 1.f);
        const auto& Frame = Mesh->GetComponentTransform();
        const double Scale = Fit.SameChassis(Armory::LocustStock) ? .64 : 1.;
        const FVector Focus = Frame.TransformPosition(FVector(0.,0.,780.) * Scale);
        const FVector At = Frame.TransformPosition(FVector(3250.,2050.,1620.) * Scale);
        if (auto* Camera = Pilot.GetWorld()->SpawnActor<ACameraActor>(At,(Focus-At).Rotation()))
        {
            Camera->GetCameraComponent()->SetFieldOfView(48.f);
            Controller.SetViewTarget(Camera);
        }
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
        UE_LOG(LogTemp,Display,TEXT("Stock deployment | %s | %d guns fired | %.1f tons"),*Variant,Fired,Fit.TotalTons());
        After(.3f,&FRangeSmokeCheck::CheckStockBatch);
        return;
    }
    case 2:
        if (Roster.bEnabled && FactoryFit.Chassis().StationCount == 0)
        {
            Check(Pilot.GetSpeed() > 0.f && FVector::Dist2D(StockPortWalkStart, Pilot.GetActorLocation()) > 100.,
                TEXT("the unarmed escort drives forward from the bay"));
            Tap(EKeys::NumPadFive);
            break;
        }
        Check(Pilot.GetSystems().bJets == Pilot.HasJumpJets() && (Pilot.HasJumpJets() ? Pilot.GetSystems().Fuel < 1.f :
            Pilot.GetSystems().Fuel == 1.f), TEXT("factory jets respond and consume fuel only on fitted chassis"));
        Input(EKeys::SpaceBar, IE_Released, 0.f);
        Capture(*(Variant + TEXT("-Exterior.png")));
        After(.25f,&FRangeSmokeCheck::CheckStockBatch);
        return;
    case 3:
        if (Fit.SameChassis(Armory::LocustStock))
        {
            Controller.SetViewTarget(&Pilot);
            StockPortWalkStart = Pilot.GetActorLocation();
            Tap(EKeys::NumPadZero);
            After(3.0f,&FRangeSmokeCheck::CheckStockBatch);
            return;
        }
        break;
    case 4:
    {
        const double Kmh = Pilot.GetSpeed() * .036;
        const double Meters = FVector::Dist2D(StockPortWalkStart,Pilot.GetActorLocation()) * .01;
        UE_LOG(LogTemp,Display,TEXT("Locust sprint | %.2f km/h | %.2f m | footfalls %d/%d"),Kmh,Meters,
            Mesh->GetFootfallCount(0),Mesh->GetFootfallCount(1));
        Check(FMath::Abs(Kmh - 139.32) < .35 && Meters > 50. && Mesh->GetFootfallCount(0) + Mesh->GetFootfallCount(1) > 0,
            TEXT("the XLR 160 Locust reaches its classic fully-skilled speed on Canyon and plants its native feet"));
        break;
    }
    default:
        break;
    }
    if (Canary && First != INDEX_NONE && (Last != First || Roster.bEnabled))
    {
        const auto Id = RangeMechInventory::Load().ActiveId;
        auto Edited = Fit;
        if (Variant == TEXT("ADR-CN"))
        {
            const auto Half = Armory::EAmmo::MachineGunHalf;
            const auto Free = Edited.CriticalFit().FreeSlots;
            Armory::FLoadout Received;
            TimberWolf::FGroupSetup ReceivedGroups;
            Check(Edited.SetAmmoBins(ERegion::LeftTorso, Half, 0) && Edited.AmmoTons() == 2. &&
                Edited.CriticalFit().FreeSlots == Free + 1 && Edited.SetAmmoBins(ERegion::RightTorso, Half, 1) &&
                Edited.AmmoTons() == 2.5 && Edited.CriticalFit().FreeSlots == Free &&
                RangeDuelFit::Unpack(RangeDuelFit::Pack(Edited, Arsenal.Groups), Received, ReceivedGroups) &&
                Received.AmmoBins(ERegion::LeftTorso, Half) == 0 && Received.AmmoBins(ERegion::RightTorso, Half) == 1,
                TEXT("a half-ton MG bin moves one critical slot and retains its new section on the Duel wire"));
        }
        auto ChangedGroups = Arsenal.Groups;
        ChangedGroups.Members[First] = 1u << 5;
        Check((First == Last || Edited.SetWeapon(Last, nullptr)) && RangeMechInventory::EquipFit(Id, Edited) &&
            RangeMechInventory::SaveGroups(Id, Edited, ChangedGroups), TEXT("persist a changed station and a custom firing group"));
    }
    UE_LOG(LogTemp,Display,TEXT("Stock chassis batch | %s | %s"),*Variant,bPassed ? TEXT("PASSED") : TEXT("FAILED"));
    CompleteStock(bPassed);
}

// One pass through the normal Canyon bay, optics, fit, weapons and physical surface.
void FRangeSmokeCheck::CheckStockPort()
{
    auto* Skin = Pilot.GetChassisMesh();
    const auto& Arsenal = Pilot.GetArsenal();
    const auto& Fit = Arsenal.GetLoadout();
    switch (StockPortStep++)
    {
    case 0:
    {
        Check(Pilot.IsStalker() && Pilot.HasRangeArt() && Pilot.IsNativeCockpitVisible() &&
            Fit.WeaponCount() == 10 && Armory::StalkerStock.TotalTons() == 78.5 &&
            FMath::IsNearlyEqual(Fit.TotalTons(), Armory::DefaultBayFit(Armory::StalkerStock).TotalTons(), 1.e-6),
            TEXT("stock Stalker bay deploys the complete original cockpit and its XLR 255 fit"));
        if (!bPassed) break;
        Armory::FLoadout Decoded;
        TimberWolf::FGroupSetup Groups;
        auto Wire = RangeDuelFit::Pack(Fit, Arsenal.Groups);
        Check(RangeDuelFit::Unpack(Wire,Decoded,Groups) && Decoded.SameChassis(Fit) && Decoded.WeaponCount() == 10 &&
            Decoded.WeaponAt(15) == Fit.WeaponAt(15) && Groups.Members == Arsenal.Groups.Members,
            TEXT("the online fit preserves every group and both high-numbered missile stations"));
        Wire[4] = 255;
        Check(!RangeDuelFit::Unpack(Wire,Decoded,Groups), TEXT("unknown chassis identifiers are rejected"));
        const auto& Previous = Armory::DragonSlayerStock;
        Wire = RangeDuelFit::Pack(Previous, TimberWolf::FGroupSetup::ForLoadout(Previous));
        Wire.RemoveAt(4); // Version 6 adds the high byte of the roster index.
        constexpr int32 StationOffset = 4 + Armory::FittingSections.size() + 2 * MechChassis::RegionCount;
        auto Legacy = Wire;
        Legacy[0] = 5;
        Legacy.RemoveAt(StationOffset + 2 * 17, 2 * (Armory::SocketCount - 17));
        Legacy.RemoveAt(StationOffset + 2 * 17 + 1 + 8 * (1 + MechChassis::RegionCount),
            (RangeDuelFit::V6AmmoFamilies - 8) * (1 + MechChassis::RegionCount));
        Check(RangeDuelFit::Unpack(Legacy, Decoded, Groups) && Decoded.SameChassis(Previous) &&
            Decoded.WeaponCount() == Previous.WeaponCount(), TEXT("a saved 17-station XLR duel payload retains the previous Victor fit"));
        Wire[0] = 1;
        Wire[2] = 1; // v1-v4 name the engine 0 STD, 1 IS XL, 2 Clan XL; the archived Victor flew IS XL.
        Wire.RemoveAt(4 + Armory::FittingSections.size() + 2 * MechChassis::RegionCount + 2 * 14, 2 * (Armory::SocketCount - 14));
        // Drop the v4 upgrade pair, then the ammo families v1 did not carry.
        Wire.SetNum(Wire.Num() - 2 - int(RangeDuelFit::V6AmmoFamilies - 7) * (1 + int(MechChassis::RegionCount)));
        Check(RangeDuelFit::Unpack(Wire,Decoded,Groups) && Decoded.SameChassis(Previous) && Decoded.WeaponCount() == 5,
            TEXT("the prior 14-station Victor fit still decodes"));
        const auto& Pose = Skin->GetComponentTransform();
        const FVector Eye = Skin->GetSocketLocation(TEXT("Port_Eye"));
        Check(FVector::Dist(Eye,Pilot.GetSightOrigin()) < 2., TEXT("pilot is seated at the donor eye"));
        bool bPorts = true;
        for (const int32 I : {0,1,2,3,4,6,7,8,14,15})
        {
            const FVector Tip = Pilot.GetMuzzleLocation(I);
            bPorts &= Tip.Equals(Skin->GetSocketLocation(FName(*FString::Printf(TEXT("Port_%d"),I))), .1);
            if (I < 4) bPorts &= Pose.InverseTransformPosition(Tip).Z > Pose.InverseTransformPosition(Eye).Z + 80.;
            if (I == 4 || I == 6) bPorts &= Pose.InverseTransformPosition(Tip).Z < Pose.InverseTransformPosition(Eye).Z - 190.;
            const int32 Tubes = Fit.WeaponAt(I)->Missile.Salvo;
            for (int32 T = 0; T < Tubes; ++T)
                bPorts &= Skin->DoesSocketExist(FName(*FString::Printf(TEXT("Port_%d_Tube_%02d"),I,T)));
        }
        Check(bPorts, TEXT("all ten muzzle tips, high arm lasers, low torso lasers and 32 tube mouths are in the posed mesh"));
        const FVector Center = Pilot.GetRegionCenter(ERegion::Hull);
        const FVector Ray = Pose.GetUnitAxis(EAxis::X) * 2200.;
        FTimberWolfSurfaceHit Front, Rear;
        Check(Skin->TraceSurface(Center + Ray,Center - Ray, Front) && Skin->TraceSurface(Center - Ray,Center + Ray, Rear) &&
            Front.Region == ERegion::Hull && Rear.Region == ERegion::Hull && Front.Facing == MechChassis::EArmorFacing::Front &&
            Rear.Facing == MechChassis::EArmorFacing::Rear, TEXT("native centre torso accepts separate front and rear contacts"));
        Capture(TEXT("Stalker-Cockpit.png"));
        Target.AddActorWorldOffset(Pilot.GetSightOrigin() + Pilot.GetSightDirection() * 8500. - Target.GetRegionCenter(ERegion::Hull));
        Tap(EKeys::One);
        break;
    }
    case 1:
    {
        FVector A, B, C, D;
        const bool First = Pilot.GetActiveBeamSegment(0,A,B);
        const bool Second = Pilot.GetActiveBeamSegment(2,C,D);
        const auto& Hit = Pilot.GetLastShot();
        UE_LOG(LogTemp, Display, TEXT("Stock port left group | beams=%d/%d spacing=%.1f cm | hit=%s | %.1f m"),
            First, Second, First && Second ? FVector::Dist(A,C) : 0., *GetNameSafe(Hit.Victim.Get()), FVector::Dist(Hit.Impact,Pilot.GetMuzzleLocation(0)) * .01);
        Check(First && Second && FVector::Dist(A,C)>30. && Hit.Victim.Get() == &Target, TEXT("left arm group burns from two distinct measured tips into the range target"));
        Tap(EKeys::Two);
        break;
    }
    case 2:
    {
        FVector A, B, C, D;
        Check(Pilot.GetActiveBeamSegment(1,A,B) && Pilot.GetActiveBeamSegment(3,C,D), TEXT("right arm group burns from both right stations"));
        Tap(EKeys::Four);
        break;
    }
    case 3:
    {
        FVector A, B, C, D;
        Check(Pilot.GetActiveBeamSegment(4,A,B) && Pilot.GetActiveBeamSegment(6,C,D), TEXT("both torso large lasers fire from their lower stations"));
        Tap(EKeys::Three);
        Tap(EKeys::Five);
        Input(EKeys::SpaceBar, IE_Pressed, 1.f);
        break;
    }
    case 4:
    {
        Check(Arsenal.Ammo(TimberWolf::EWeapon::SRM6) == 188 && Arsenal.Ammo(TimberWolf::EWeapon::ISLRM10) == 340 &&
            Pilot.GetMissilesInFlight() > 0, TEXT("both SRM6s and both LRM10s spend their own ammunition and launch"));
        Check(!Pilot.GetSystems().bJets && Pilot.GetSystems().Fuel == 1.f, TEXT("the stock Stalker has no jump jets"));
        Input(EKeys::SpaceBar, IE_Released, 0.f);
        const auto& Frame = Skin->GetComponentTransform();
        const FVector Focus = Frame.TransformPosition(FVector(0.,0.,830.));
        const FVector At = Frame.TransformPosition(FVector(3300.,2200.,1700.));
        if (auto* Camera = Pilot.GetWorld()->SpawnActor<ACameraActor>(At,(Focus-At).Rotation()))
        {
            Camera->GetCameraComponent()->SetFieldOfView(49.f);
            Controller.SetViewTarget(Camera);
        }
        if (auto* HUD = Controller.GetHUD()) HUD->bShowHUD = false;
        break;
    }
    case 5:
        Capture(TEXT("Stalker-Exterior.png"));
        break;
    case 6:
        Controller.SetViewTarget(&Pilot);
        StockPortWalkStart = Pilot.GetActorLocation();
        Input(EKeys::W, IE_Pressed, 1.f);
        break;
    case 7:
    {
        Input(EKeys::W, IE_Released, 0.f);
        Check(FVector::Dist2D(StockPortWalkStart,Pilot.GetActorLocation()) > 100. && Pilot.GetSpeed() > 100.f &&
            Skin->GetGaitWeight() > .15f && Skin->GetFootfallCount(0) + Skin->GetFootfallCount(1) > 0,
            TEXT("the stock engine drives both native leg chains across Canyon"));
        const int32 Gun = Skin->GetBoneIndex(TEXT("Port_14_Gun")), Cover = Skin->GetBoneIndex(TEXT("Port_14_Cover"));
        auto Draft = Fit;
        Draft.SetWeapon(14, nullptr);
        Skin->SetMountLayout(Draft);
        const bool Empty = Gun != INDEX_NONE && Cover != INDEX_NONE && !Skin->IsBoneDrawn(Gun) && Skin->IsBoneDrawn(Cover);
        Skin->SetMountLayout(Fit);
        Check(Empty && Skin->IsBoneDrawn(Gun) && !Skin->IsBoneDrawn(Cover), TEXT("removing and restoring the arm rack swaps the donor gun and its cover"));
        break;
    }
    default:
        UE_LOG(LogTemp, Display, TEXT("Stock Stalker Canyon port %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"));
        FPlatformMisc::RequestExitWithStatus(false,bPassed ? 0 : 1);
        return;
    }
    if (!bPassed && StockPortStep == 1) StockPortStep = 8;
    After(StockPortStep == 7 ? 2.f : StockPortStep == 5 ? .65f : .16f, &FRangeSmokeCheck::CheckStockPort);
}
