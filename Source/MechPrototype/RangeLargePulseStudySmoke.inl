// Run on imported Canyon once per stock chassis, with -RangeSmoke -RangeLargePulseStudy and optionally -DragonSlayer.
void FRangeControlSmoke::ScriptLargePulseStudy()
{
    struct FFiringLane
    {
        FTransform Original;
        bool WasTicking = false;
        FRotator Aim = FRotator::ZeroRotator;
        bool Clear = false;
    };
    const bool Victor = FParse::Param(FCommandLine::Get(), TEXT("DragonSlayer"));
    const bool Shoulder = FParse::Param(FCommandLine::Get(), TEXT("RangeLargePulseShoulder"));
    const bool Dry = FParse::Param(FCommandLine::Get(), TEXT("AuthoredAudio"));
    const auto Seat = [Shoulder](int Local) { return Shoulder ? Armory::MountIndex(ERegion::RightTorso, Local) : 0; };
    const FName VoiceName(Victor ? TEXT("ISLargePulseFire") : TEXT("ClanLargePulseFire"));
    const auto Component = [this](const TCHAR* Prefix, int Slot)
    {
        return Pilot.GetDefaultSubobjectByName(FName(*FString::Printf(TEXT("%s_%s"), Prefix, UTF8_TO_TCHAR(TimberWolf::Hardpoints[Slot].Socket))));
    };
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeLargePulseUnavailable")))
    {
        Expect(TEXT("an intact stock chassis flies when a saved large pulse fit lacks its external content"), [this, Victor]
        {
            const auto Saved = RangeMechInventory::Load().Active().Fit;
            const auto& Stock = Victor ? Armory::DragonSlayerStock : Armory::TimberWolfStock;
            return !RangeLargePulseStudy::Installed() && RangeLargePulseStudy::IsPulse(Saved.WeaponAt(0)) &&
                Armory::SameId(Arms().GetLoadout().ItemIdAt(0), Stock.ItemIdAt(0)) && Pilot.HasRangeArt();
        });
        Tap(EKeys::L);
        Expect(TEXT("the warehouse hides unavailable lasers while preserving the recorded owned fit"), [this, Victor]
        {
            const auto Lab = Pilot.GetMechLab();
            return Lab && !FindLabControl(Lab, Victor ? TEXT("Lab.Warehouse.Weapon.LargePulseLaser") :
                TEXT("Lab.Warehouse.Weapon.ClanLargePulseLaser")) &&
                RangeLargePulseStudy::IsPulse(RangeMechInventory::Load().Active().Fit.WeaponAt(0));
        });
        return;
    }
    if (FParse::Param(FCommandLine::Get(),TEXT("RangeLargePulseReload")))
    {
        Expect(TEXT("every previously applied laser reloads its saved ID and measured model in a new process"), [this, Victor, Shoulder, Seat]
        {
            const auto& Fit = Arms().GetLoadout();
            const auto Stored = RangeMechInventory::Load().Active().Fit;
            for (int Local = 0; Local < (Shoulder ? 3 : 1); ++Local)
            {
                const int Slot = Seat(Local);
                const auto* Gun = Fit.WeaponAt(Slot);
                const auto* Donor = RangeLargePulseStudy::Station(Fit, Slot);
                const UStaticMesh* Mesh = Pilot.GetFittedModel(Slot)->GetStaticMesh();
                if (!Gun || Gun->ClientItemId != (Victor ? 1010 : 1216) || !Donor || !Mesh ||
                    Mesh->GetName() != UTF8_TO_TCHAR(Donor->Model) || !Armory::SameId(Stored.ItemIdAt(Slot), Gun->Id))
                    return false;
            }
            return !Shoulder || (Fit.GetPreset(ERegion::RightTorso) == Armory::EPreset::EEE &&
                Stored.GetPreset(ERegion::RightTorso) == Armory::EPreset::EEE);
        });
        return;
    }
    ExpectMotion(TEXT("every selectable large pulse seat resolves the measured client mesh, pose and physical exit"), [this, Victor]
    {
        auto* Skin = Pilot.GetChassisMesh();
        const auto Base = Arms().GetLoadout();
        const auto& Gun = Victor ? Armory::LargePulseIS : Armory::LargePulseClan;
        TSet<FName> Seen;
        bool bCorrect = true;
        double MaxError = 0.;
        const auto Inspect = [&](const Armory::FLoadout& PodFit)
        {
            for (int32 Slot = 0; Slot < Armory::SocketCount; ++Slot)
            {
                auto Trial = PodFit;
                if (!Trial.SetWeapon(Slot, Gun.Id)) continue;
                const auto* Donor = RangeLargePulseStudy::Station(Trial, Slot);
                if (!Donor) { bCorrect = false; continue; }
                const FName Expected(UTF8_TO_TCHAR(Donor->Model));
                if (Seen.Contains(Expected)) continue;
                Skin->SetMountLayout(Trial);
                const auto Fitted = RangeWeaponArt::ResolveFittedModel(*Skin, Trial, Slot);
                if (!Fitted.Mesh || Fitted.Mesh->GetFName() != Expected) { bCorrect = false; continue; }
                const auto* Exit = Fitted.Mesh->FindSocket(TEXT("Exit"));
                if (!Exit || !Exit->RelativeLocation.IsNearlyZero(.001)) { bCorrect = false; continue; }
                const FName Locator(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Slot].Socket));
                const FVector Tip = Skin->GetComponentTransform().TransformPosition(
                    Skin->GetBindToPose(Skin->GetMountPoseBone(Locator)).TransformPosition(Donor->Tip));
                MaxError = FMath::Max(MaxError, FVector::Distance(Tip, Skin->GetSocketLocation(Locator)));
                Seen.Add(Expected);
            }
        };
        Inspect(Base);
        if (!Victor)
            for (const auto& Pod : Armory::PodLayouts)
            {
                auto Trial = Base;
                if (Trial.SetPreset(Pod.Section, Pod.Preset)) Inspect(Trial);
            }
        Skin->SetMountLayout(Base);
        UE_LOG(LogTemp, Display, TEXT("Large pulse native seats | %d distinct donors | max posed tip error %.6f cm"), Seen.Num(), MaxError);
        return bCorrect && Seen.Num() == (Victor ? 3 : 13) && MaxError < .01;
    });
    Tap(EKeys::L);
    Expect(TEXT("the 2017 large pulse fit is editable in the actual Mech Lab"),[this]{return Pilot.GetMechLab().IsValid();},3.f);
    if (Shoulder)
    {
        Do([this]
        {
            const auto Lab = Pilot.GetMechLab();
            if (!Lab) return;
            for (const auto Region : Armory::FittingSections)
                for (int Local = 0; Local < Armory::MountCount(Region); ++Local)
                    Lab->SetSocketWeapon(Region, Local, nullptr);
            Lab->SetSectionVersion(ERegion::RightTorso, "EEE");
        });
    }
    else if (!Victor)
    {
        Wait(.35f);
        Do([this] { Count = UseLabPointer(Pilot.GetMechLab(), TEXT("Lab.Socket.RightArm.0"), TEXT("Lab.Warehouse.Return")); });
        Expect(TEXT("dragging the original right arm laser out of the Timber Wolf frees its mass"), [this]
        {
            const auto Lab = Pilot.GetMechLab();
            return Count && Lab && !Lab->GetDraft().WeaponAt(Armory::MountIndex(ERegion::RightArm, 0));
        });
    }
    for (int Local = 0; Local < (Shoulder ? 3 : 1); ++Local)
    {
        Wait(.35f);
        Do([this, Victor, Shoulder, Local]
        {
            const TCHAR* Source = Victor ? TEXT("Lab.Warehouse.Weapon.LargePulseLaser") : TEXT("Lab.Warehouse.Weapon.ClanLargePulseLaser");
            const FString To = Shoulder ? FString::Printf(TEXT("Lab.Socket.RightTorso.%d"), Local) : FString(TEXT("Lab.Socket.LeftArm.0"));
            Count = UseLabPointer(Pilot.GetMechLab(), Source, *To);
        });
        Expect(TEXT("the warehouse drop attaches the exact donor and exit to the draft preview"), [this, Victor, Seat, Local]
        {
            const auto Lab = Pilot.GetMechLab();
            if (!Count || !Lab || !Lab->GetDraft().IsDeployable()) return false;
            const int Slot = Seat(Local);
            const auto* D = RangeLargePulseStudy::Station(Lab->GetDraft(), Slot);
            const auto View = LiveHangarView(Pilot);
            const auto* Model = View ? View->GetFittedModel(Slot) : nullptr;
            return D && Model && Model->IsVisible() && Model->GetStaticMesh() && Model->GetStaticMesh()->GetName() == UTF8_TO_TCHAR(D->Model) &&
                Model->GetStaticMesh()->FindSocket(TEXT("Exit")) && Lab->GetDraft().WeaponAt(Slot)->ClientItemId == (Victor ? 1010 : 1216);
        }, 2.f);
    }
    Do([Victor]
    {
        FString Directory;
        if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, Victor ? TEXT("LargePulse-VictorBay.png") : TEXT("LargePulse-TimberBay.png")), true, false);
    });
    Wait(.35f);
    Do([this] { Count = UseLabPointer(Pilot.GetMechLab(), TEXT("Lab.Apply")); });
    Expect(TEXT("Apply installs each native barrel and its fire emitter at the measured helper"), [this, Victor, Shoulder, Seat, VoiceName, Dry, Component]
    {
        const auto& Fit = Arms().GetLoadout();
        const auto Stored = RangeMechInventory::Load().Active().Fit;
        const auto* Skin = Pilot.GetChassisMesh();
        if (!Count) return false;
        for (int Local = 0; Local < (Shoulder ? 3 : 1); ++Local)
        {
            const int Slot = Seat(Local);
            const auto* Donor = RangeLargePulseStudy::Station(Fit, Slot);
            const auto* Model = Pilot.GetFittedModel(Slot);
            const auto* Beam = Cast<UStaticMeshComponent>(Component(TEXT("Beam"), Slot));
            const auto* Emitter = Cast<UAudioComponent>(Component(TEXT("Fire"), Slot));
            if (!Donor || !Model || !Model->GetStaticMesh() || !Model->IsVisible() || !Armory::SameId(Stored.ItemIdAt(Slot), Fit.ItemIdAt(Slot)) ||
                !Beam || !Beam->GetStaticMesh() || Beam->GetStaticMesh()->GetFName() != TEXT("SM_OctoberBeam") || !Beam->GetMaterial(0) ||
                Beam->GetMaterial(0)->GetName() != (Victor ? TEXT("M_LPLBeamIS") : TEXT("M_LPLBeamClan")) ||
                !Emitter || !Emitter->Sound || Emitter->Sound->GetFName() != VoiceName ||
                !Emitter->Sound->GetPathName().StartsWith(Dry ? TEXT("/Game/Switchyard/Audio/") : TEXT("/Game/LocalPlaytests/LargePulse2017/"))) return false;
            const FName Socket(UTF8_TO_TCHAR(TimberWolf::Hardpoints[Slot].Socket));
            const FVector Tip = Skin->GetComponentTransform().TransformPosition(Skin->GetBindToPose(Skin->GetMountPoseBone(Socket)).TransformPosition(Donor->Tip));
            const double MuzzleError = FVector::Dist(Tip, Pilot.GetMuzzleLocation(Slot));
            UE_LOG(LogTemp, Display, TEXT("Large pulse fit | %s | %s | native tip %s, posed error %.5f cm | fire %s"),
                UTF8_TO_TCHAR(Fit.ItemIdAt(Slot)), *Model->GetStaticMesh()->GetName(), *Donor->Tip.ToString(), MuzzleError, *Emitter->Sound->GetPathName());
            if (MuzzleError >= .1 || FVector::Distance(Emitter->GetComponentLocation(), Tip) >= .1) return false;
        }
        if (Dry)
            for (const TCHAR* Wave : {TEXT("ClanLargePulseFire"), TEXT("ISLargePulseFire")})
                if (FindObject<USoundWave>(nullptr, *FString::Printf(TEXT("/Game/LocalPlaytests/LargePulse2017/%s.%s"), Wave, Wave))) return false;
        return true;
    }, 1.f);
    const auto Lane = MakeShared<FFiringLane>();
    const auto Pulse = [this](FKey Key)
    {
        Input(Key, IE_Pressed, 1.f);
        Input(Key, IE_Released, 0.f);
    };
    Do([this, Lane, Seat, Pulse]
    {
        Lane->Original = Target.GetActorTransform();
        Lane->WasTicking = Target.IsActorTickEnabled();
        Target.SetActorTickEnabled(false);
        Target.SetActorLocation(Pilot.GetActorLocation() + FVector(0., 200000., 0.));
        if (!Pilot.IsArmLocked()) Pulse(EKeys::G);
        const FVector Eye = Pilot.GetSightOrigin();
        const double Length = 90000.;
        for (double Yaw : {0., 25., -25., 50., -50.})
            for (double PitchAngle : {8., 16., 24.})
            {
                Lane->Aim = FRotator(PitchAngle, Pilot.GetActorRotation().Yaw + Yaw, 0.);
                const FVector End = Eye + Lane->Aim.Vector() * Length;
                if (!Range.TraceRange(Eye, End, &Pilot).HasSurface() &&
                    !Range.TraceRange(Pilot.GetMuzzleLocation(Seat(0)), End, &Pilot).HasSurface())
                {
                    Lane->Clear = true;
                    return;
                }
            }
    });
    ExpectMotion(TEXT("the fitted group and a clear Canyon lane are available"), [this, Lane, Victor, Shoulder, Seat]
    {
        const auto Weapon = Arms().MountedWeapon(Seat(0));
        return Range.GetWorld()->GetMapName().Contains(TEXT("CanyonNetwork2017")) && Lane->Clear &&
            Pilot.IsDragonSlayer() == Victor && Pilot.HasRangeArt() && Target.GetChassisMesh()->GetSkinnedAsset() &&
            Pilot.IsArmLocked() && Weapon && *Weapon == (Victor ? TimberWolf::EWeapon::LargePulseIS : TimberWolf::EWeapon::LargePulseClan) &&
            Arms().Groups.Has(Seat(0), 1) && Pilot.GetGroupReadiness(1).Assigned == (Shoulder ? 3 : 1);
    });
    ExpectMotion(TEXT("the cockpit and its left arm settle on the firing lane"), [this, Lane]
    {
        return SteerSight(Lane->Aim) < .015 && Hand.IsSettled();
    }, 3.f);

    const int PullCount = Shoulder ? 3 : 2;
    for (int CaseIndex = 0; CaseIndex < PullCount; ++CaseIndex)
    {
        const int Slot = Seat(Shoulder ? CaseIndex : 0);
        const double Meters = CaseIndex == 0 ? (Victor ? 200. : 400.) :
            CaseIndex == 1 ? (Victor ? 547.5 : 720.) : 500.;
        if (Shoulder)
            ExpectMotion(TEXT("cockpit group controls isolate this right shoulder emitter"), [this, Slot, Seat, Pulse]
            {
                if (Pilot.GetGroupCursorGroup() != 1) { Pulse(EKeys::Right); return false; }
                for (int Local = 0; Local < 3; ++Local)
                {
                    const int Other = Seat(Local);
                    if (Arms().Groups.Has(Other, 1) == (Other == Slot)) continue;
                    Pulse(Pilot.GetGroupCursorMount() == Other ? EKeys::RightControl : EKeys::Down);
                    return false;
                }
                return Pilot.GetGroupReadiness(1).Assigned == 1 && Arms().Groups.Has(Slot, 1);
            }, 3.f);
        Do([this, Meters, Slot]
        {
            Target.ResetTarget();
            const FVector Eye = Pilot.GetSightOrigin(), Axis = Pilot.GetSightDirection(), Muzzle = Pilot.GetMuzzleLocation(Slot);
            const FRotator Facing(0., Axis.Rotation().Yaw + 180., 0.);
            Target.SetActorRotation(Facing, ETeleportType::TeleportPhysics);
            const FVector Plate = Target.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis")) + Target.GetActorForwardVector() * 171.04;
            const FVector Goal = Eye + Axis * Meters * 100.;
            Target.AddActorWorldOffset(Goal - Plate, false, nullptr, ETeleportType::TeleportPhysics);
            // Calibrate against the skin and muzzle. The pilot eye and the target origin both have different ranges.
            for (int32 Pass = 0; Pass < 3; ++Pass)
            {
                const auto Sight = Pilot.GetAimContact(Range, false);
                const auto Hit = Range.TraceBeam(Muzzle, Axis, 160000., Sight, &Pilot);
                if (Hit.Walker != &Target) break;
                const double Remaining = Meters * 100. - FVector::Distance(Muzzle, Hit.Point);
                if (FMath::Abs(Remaining) < .1) break;
                Target.AddActorWorldOffset(Axis * Remaining, false, nullptr, ETeleportType::TeleportPhysics);
            }
        });
        ExpectMotion(TEXT("the native front CT is at the surveyed muzzle distance with a ready weapon and clear reticle"), [this, Meters, Slot]
        {
            const auto Sight = Pilot.GetAimContact(Range, false);
            const FVector Muzzle = Pilot.GetMuzzleLocation(Slot);
            const auto Hit = Range.TraceBeam(Muzzle, Pilot.GetSightDirection(), 160000., Sight, &Pilot);
            return Sight.Walker == &Target && Hit.Walker == &Target && Hit.Region == ERegion::Hull && !Hit.bProtected &&
                Hit.Facing == MechChassis::EArmorFacing::Front && !Hit.Bone.IsNone() &&
                FMath::Abs(FVector::Dist(Muzzle, Hit.Point) * .01 - Meters) <= .25 &&
                Pilot.GetGroupReadiness(1).Ready == 1 && Pilot.GetHitConfirmation(true) == 0.f && Pilot.GetHitConfirmation(false) == 0.f;
        }, 7.f);
        struct FPull
        {
            double Front = 0., AllHealth = 0., Score = 0., BeforeCycle = 0., PreviousShot = 0.;
            double Nearest = 1.e9, Farthest = 0.;
            FVector Launch = FVector::ZeroVector;
            int32 Contacts = 0, Lit = 0, Dark = 0;
            bool ShotSaved=false;
            FString RecordPath;
            bool Heard = false, Started = false, BeamSeen = false, Clean = true, ArmConfirmed = false, TorsoConfirmed = false;
        };
        const auto Pull = MakeShared<FPull>();
        Steps.Add({TEXT("observe a single physical firing-group tap through impact and reticle recovery"), [this, Pull, Pulse, Meters, Victor, Slot]
        {
            if ((Victor?Meters==200.:Meters==400.) && FParse::Value(FCommandLine::Get(),TEXT("PulseRecording="),Pull->RecordPath))
                if (const auto Device=Range.GetWorld()->GetAudioDevice();Device.IsValid())
                {
                    FApp::SetUnfocusedVolumeMultiplier(1.f);
                    Device.GetAudioDevice()->StartRecording(nullptr,3.f);
                }
            Pull->Front = Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
            Pull->AllHealth = SectionHealth(Target);
            Pull->Score = Sys().DamageDealt;
            Pull->BeforeCycle = Arms().Cycles[Slot].LastStart;
            Pull->PreviousShot = Pilot.GetLastShot().Time;
            Pull->Launch = Pilot.GetMuzzleLocation(Slot);
            Pulse(EKeys::One);
        }, [this, Pull, Victor, Slot, VoiceName, Dry, Component]
        {
            if (!Pull->Started && Arms().Cycles[Slot].LastStart > Pull->BeforeCycle)
            {
                Pull->Started = true;
                Pull->Launch = Pilot.GetMuzzleLocation(Slot);
            }
            const auto* Speaker=Cast<UAudioComponent>(Component(TEXT("Fire"), Slot));
            Pull->Heard |= Speaker && Speaker->IsPlaying() && Speaker->Sound &&
                Speaker->Sound->GetFName() == VoiceName && Speaker->Sound->GetPathName().StartsWith(Dry ? TEXT("/Game/Switchyard/Audio/") : TEXT("/Game/LocalPlaytests/LargePulse2017/"));
            FVector From, To;
            const bool Lit=Pilot.GetActiveBeamSegment(Slot,From,To);
            Pull->BeamSeen |= Lit;
            if (Lit && !Pull->ShotSaved && WorldTime()-StepWorldStart>.21)
            {
                FString Folder;
                if (FParse::Value(FCommandLine::Get(),TEXT("RangeShots="),Folder))
                {
                    FScreenshotRequest::RequestScreenshot(FPaths::Combine(Folder,Victor?TEXT("LargePulse-VictorBeam.png"):TEXT("LargePulse-TimberBeam.png")),false,false);
                    Pull->ShotSaved=true;
                }
            }
            if (Arms().Cycles[Slot].BurnLeft > 0.)
            {
                if (Lit) ++Pull->Lit; else ++Pull->Dark;
            }
            Pull->ArmConfirmed |= Pilot.GetHitConfirmation(true) > 0.f;
            Pull->TorsoConfirmed |= Pilot.GetHitConfirmation(false) > 0.f;
            const auto& Shot = Pilot.GetLastShot();
            if (Shot.Time > Pull->PreviousShot)
            {
                Pull->PreviousShot = Shot.Time;
                ++Pull->Contacts;
                Pull->Clean &= Shot.Hardpoint == Slot && Shot.Victim.Get() == &Target && Shot.bHitChassis && !Shot.bHitWorld &&
                    Shot.Damage.Region == ERegion::Hull && Shot.Facing == MechChassis::EArmorFacing::Front && !Shot.Bone.IsNone();
                const double Travel = FVector::Dist(Pilot.GetMuzzleLocation(Slot), Shot.Impact) * .01;
                Pull->Nearest = FMath::Min(Pull->Nearest, Travel);
                Pull->Farthest = FMath::Max(Pull->Farthest, Travel);
            }
            if (WorldTime() - StepWorldStart < (Victor ? 1.3 : 1.8)) return false;
            if (!Pull->RecordPath.IsEmpty())
                if (const auto Device=Range.GetWorld()->GetAudioDevice();Device.IsValid())
                {
                    float Channels=0., Rate=0.;
                    const auto& Mix=Device.GetAudioDevice()->StopRecording(nullptr,Channels,Rate);
                    TArray<int16> Pcm;Pcm.Reserve(Mix.Num());
                    for (const auto Sample: Mix) Pcm.Add(static_cast<int16>(FMath::RoundToInt(FMath::Clamp(Sample,-1.f,1.f)*32767.f)));
                    if (Pcm.Num() && Channels>0. && Rate>0.)
                    {
                        TArray<uint8> Wave;
                        SerializeWaveFile(Wave,reinterpret_cast<const uint8*>(Pcm.GetData()),Pcm.Num()*sizeof(int16),FMath::RoundToInt(Channels),FMath::RoundToInt(Rate));
                        FFileHelper::SaveArrayToFile(Wave,*Pull->RecordPath);
                        UE_LOG(LogTemp,Display,TEXT("Large pulse native capture | %.0f channels at %.0f Hz, %d samples"),Channels,Rate,Pcm.Num());
                    }
                }
            return true;
        }, 2.5f, true, true});
        ExpectMotion(TEXT("one weapon hits the native plate at the measured range and confirms only delivered armor damage"),
            [this, Pull, Meters, Victor, Slot, Shoulder]
        {
            // October 2017 curves retain full damage through 365 m (IS) and 600 m (Clan).
            const double Expected = Victor ? 10.*FMath::Min(1.,(730.-Meters)/365.) : 12.*FMath::Min(1.,(840.-Meters)/240.);
            const double Removed = Pull->Front - Target.GetDamageModel().GetHealth(ERegion::Hull).FrontArmor;
            UE_LOG(LogTemp, Display, TEXT("Weapon falloff | %s %.1f m | muzzle to armor %.3f..%.3f m, %d contacts | CT front %.4f -> %.4f, delivered %.4f of %.4f expected | arm/torso confirm %d/%d"),
                Victor ? TEXT("IS large pulse") : TEXT("Clan large pulse"), Meters, Pull->Nearest, Pull->Farthest, Pull->Contacts,
                Pull->Front, Pull->Front - Removed, Removed, Expected, Pull->ArmConfirmed, Pull->TorsoConfirmed);
            UE_LOG(LogTemp,Display,TEXT("Large pulse exposure | mount %d fire active %d; lit/dark burn frames %d/%d"),Slot,Pull->Heard,Pull->Lit,Pull->Dark);
            return Pull->Lit>=3 && Pull->Dark>=3 && Pull->Heard && Pull->Started && Pull->BeamSeen && Pull->Contacts >= 2 &&
                Pull->Clean && FMath::Abs(Pull->Nearest - Meters) <= .25 && FMath::Abs(Pull->Farthest - Meters) <= .25 &&
                FMath::Abs(Removed - Expected) < .015 && FMath::Abs(Pull->AllHealth - SectionHealth(Target) - Removed) < .002 &&
                FMath::Abs(Sys().DamageDealt - Pull->Score - Removed) < .002 && Pull->ArmConfirmed == !Shoulder && Pull->TorsoConfirmed == Shoulder;
        }, 0.f);
    }
    Do([this, Lane, Pulse]
    {
        Target.SetActorTransform(Lane->Original, false, nullptr, ETeleportType::TeleportPhysics);
        Target.SetActorTickEnabled(Lane->WasTicking);
    });
}
