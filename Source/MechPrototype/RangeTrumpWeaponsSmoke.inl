// Physical group presses exercise alternate-track ordering and its per-discharge cues in the shipped game.
void FRangeControlSmoke::ScriptTrumpWeapons()
{
    const bool Alternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
    const auto EmitterAt = [this](int32 Mount)
    {
        return FindObject<UAudioComponent>(&Pilot, *(FString(TEXT("Fire_")) + UTF8_TO_TCHAR(TimberWolf::Hardpoints[Mount].Socket)));
    };
    const bool CheckDrop = FParse::Param(FCommandLine::Get(), TEXT("AC5Drop"));
    const bool CheckContacts = FParse::Param(FCommandLine::Get(), TEXT("AC5Contacts"));
    if (CheckDrop || CheckContacts || FParse::Param(FCommandLine::Get(), TEXT("AC5Audio")) ||
        FParse::Param(FCommandLine::Get(), TEXT("AC5Reload")))
    {
        const bool Reload = FParse::Param(FCommandLine::Get(), TEXT("AC5Reload"));
        if (!Reload)
        {
            Tap(EKeys::L);
            Expect(TEXT("Victor Mech Lab opens"), [this] { return Pilot.IsDragonSlayer() && Pilot.GetMechLab().IsValid(); });
            Do([this]
            {
                if (auto Lab = Pilot.GetMechLab()) Lab->SetSocketWeapon(ERegion::RightArm, 1, Armory::ISGaussRifle.Id);
            });
            Expect(TEXT("an overweight draft keeps Apply disabled and auditions the selected reaction"), [this, Alternate]
            {
                const auto Lab = Pilot.GetMechLab();
                const bool Speaking = Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false).Contains(TEXT("/Trump/Reactions/Overweight.Overweight"));
                return Lab && !Lab->GetDraft().IsDeployable() && !Lab->ApplyDraft() && Speaking == Alternate;
            });
            Do([this]
            {
                if (auto Lab = Pilot.GetMechLab())
                {
                    Lab->SetSocketWeapon(ERegion::RightArm, 0, "AutoCannon5");
                    Lab->SetSocketWeapon(ERegion::RightArm, 1, "AutoCannon5");
                    // Keep the battery and one shared full bin on a deployable test fit.
                    Lab->SetSocketWeapon(ERegion::LeftArm, 0, nullptr);
                    Lab->ApplyDraft();
                }
            });
        }
        const auto PairReady = [this]
        {
            return Pilot.IsDragonSlayer() && Arms().MountedWeapon(1) == TimberWolf::EWeapon::AC5 &&
                Arms().MountedWeapon(3) == TimberWolf::EWeapon::AC5 && Arms().Ammo(TimberWolf::EWeapon::AC5) == 30 &&
                Arms().Groups.Has(1,2) && Arms().Groups.Has(3,2) && !Pilot.GetMechLab() &&
                !Pilot.GetMuzzleLocation(1).Equals(Pilot.GetMuzzleLocation(3), 1.);
        };
        Expect(TEXT("both distinct physical Victor AC/5 stations and a shared 30-round bin deploy"), PairReady, 3.f);
        if (Reload) return;
        // The live-shell checks lock both barrels on a clear lane and stand the native target's plate on the sight line.
        const auto LockLane = [this](double Pitch)
        {
            ExpectMotion(TEXT("lock both barrels on a clear lane"), [this, Pitch]
            {
                if (!Pilot.IsArmLocked()) { Input(EKeys::G, IE_Pressed, 1.f); Input(EKeys::G, IE_Released, 0.f); }
                return SteerSight(FRotator(Pitch, Pilot.GetActorRotation().Yaw, 0.)) < .01 && Hand.IsSettled();
            }, 3.f);
        };
        const auto PlaceTarget = [this](double Distance)
        {
            Do([this, Distance]
            {
                Target.SetActorTickEnabled(false);
                const FVector Ray = Pilot.GetSightDirection();
                Target.SetActorRotation(FRotator(0., Ray.Rotation().Yaw + 180., 0.), ETeleportType::TeleportPhysics);
                const FVector Plate = Target.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis")) + Target.GetActorForwardVector() * 171.04;
                Target.AddActorWorldOffset(Pilot.GetSightOrigin() + Ray * Distance - Plate, false, nullptr, ETeleportType::TeleportPhysics);
            });
        };
        if (CheckContacts)
        {
            // Live shells into the native target, then into the ground. Each physical receipt must bring its own authored
            // wave into the mixer's active list, and the stereo master of both volleys is kept for listening.
            if (Alternate)
            {
                Expect(TEXT("the AC/5 contact check runs on the standard track"), [] { return false; }, .1f);
                return;
            }
            const auto Listed = [this](const TCHAR* Leaf)
            {
                return Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false).Contains(
                    FString::Printf(TEXT("/Game/Switchyard/Audio/%s.%s"), Leaf, Leaf));
            };
            struct FContactShot { double Before = 0.; double Start[2]{}; };
            const auto Shot = MakeShared<FContactShot>();
            const auto Volley = [this, Shot, EmitterAt, Listed](const TCHAR* Discharge)
            {
                // A contact wave already sounding could not be told from this volley's own.
                ExpectMotion(TEXT("both AC/5 stations are ready with no contact wave sounding"), [this, Listed]
                {
                    return Pilot.GetGroupReadiness(2).Ready == 2 && !Listed(TEXT("AC5Armor")) && !Listed(TEXT("AC5Terrain"));
                }, 6.f);
                Do([this, Shot]
                {
                    Shot->Before = Pilot.GetLastShot().Time;
                    for (int32 I = 0; I < 2; ++I) Shot->Start[I] = Arms().Cycles[I ? 3 : 1].LastStart;
                    Input(EKeys::Two, IE_Pressed, 1.f);
                    Input(EKeys::Two, IE_Released, 0.f);
                });
                ExpectMotion(Discharge, [this, Shot, EmitterAt, Listed]
                {
                    for (int32 I = 0; I < 2; ++I)
                    {
                        const int32 Mount = I ? 3 : 1;
                        const auto* Channel = EmitterAt(Mount);
                        if (Arms().Cycles[Mount].LastStart <= Shot->Start[I] || !Channel || !Channel->IsPlaying() || !Channel->Sound ||
                            Channel->Sound->GetPathName() != TEXT("/Game/Switchyard/Audio/AC5Fire.AC5Fire")) return false;
                    }
                    return Listed(TEXT("AC5Fire"));
                }, 1.f);
            };
            const auto Contact = [this, Shot, Listed](const TCHAR* Name, const TCHAR* Leaf, bool bArmor)
            {
                ExpectMotion(Name, [this, Shot, Listed, Leaf, bArmor]
                {
                    const auto& Hit = Pilot.GetLastShot();
                    if (Hit.Time <= Shot->Before || (Hit.Hardpoint != 1 && Hit.Hardpoint != 3) ||
                        (bArmor ? Hit.Victim.Get() != &Target : (!Hit.bHitWorld || Hit.Victim.IsValid())) || !Listed(Leaf)) return false;
                    UE_LOG(LogTemp, Display, TEXT("AC/5 contact | station %d | %s at %.1f m | %s"), Hit.Hardpoint,
                        bArmor ? *Hit.Bone.ToString() : TEXT("terrain"), FVector::Distance(Hit.Impact, Pilot.GetSightOrigin()) * .01, Leaf);
                    return true;
                }, 2.f);
            };

            LockLane(12.);
            PlaceTarget(15000.);
            Do([this] { if (auto Device = Range.GetWorld()->GetAudioDevice()) Device->StartRecording(nullptr, 10.f); });
            Volley(TEXT("the target volley plays AC5Fire on both stations and in the mixer"));
            Contact(TEXT("a live shell's receipt on the native target plays AC5Armor in the mixer"), TEXT("AC5Armor"), true);
            ExpectMotion(TEXT("lower both barrels onto open ground"), [this]
            {
                if (!Pilot.IsArmLocked()) { Input(EKeys::G, IE_Pressed, 1.f); Input(EKeys::G, IE_Released, 0.f); }
                if (SteerSight(FRotator(-12., Pilot.GetActorRotation().Yaw, 0.)) >= .01 || !Hand.IsSettled()) return false;
                const auto Ground = Pilot.GetAimContact(Range, false);
                return Ground.bWorld && !Ground.Walker;
            }, 3.f);
            Volley(TEXT("the ground volley plays AC5Fire on both stations and in the mixer"));
            Contact(TEXT("a live shell's receipt on the terrain plays AC5Terrain in the mixer"), TEXT("AC5Terrain"), false);
            Wait(1.f);
            Expect(TEXT("save the stereo master of both volleys"), [this]
            {
                FString Shots;
                if (!FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Shots)) Shots = FPaths::ProjectSavedDir() / TEXT("RangeSmoke");
                auto Device = Range.GetWorld()->GetAudioDevice();
                if (!Device) return false;
                float Channels = 0.f, Rate = 0.f, Peak = 0.f;
                const auto& Mix = Device->StopRecording(nullptr, Channels, Rate);
                if (Channels < 2.f || Rate <= 0.f || Mix.Num() < 2 * Channels * Rate) return false;
                TArray<int16> PCM;
                PCM.Reserve(Mix.Num());
                for (float Sample : Mix)
                {
                    Peak = FMath::Max(Peak, FMath::Abs(Sample));
                    PCM.Add(static_cast<int16>(FMath::RoundToInt(FMath::Clamp(Sample, -1.f, 1.f) * 32767.f)));
                }
                TArray<uint8> WAV;
                SerializeWaveFile(WAV, reinterpret_cast<const uint8*>(PCM.GetData()), PCM.Num() * sizeof(int16), FMath::RoundToInt(Channels), FMath::RoundToInt(Rate));
                const FString Path = Shots / TEXT("AC5Contacts-Mixer.wav");
                UE_LOG(LogTemp, Display, TEXT("AC/5 contacts mix | %s | %.2f s | %.0f Hz | %.0f channels | peak %.4f"),
                    *Path, Mix.Num() / (Channels * Rate), Rate, Channels, Peak);
                return Peak > .001f && IFileManager::Get().MakeDirectory(*Shots, true) && FFileHelper::SaveArrayToFile(WAV, *Path);
            }, .1f);
            return;
        }
        if (CheckDrop)
        {
            LockLane(12.);
            struct FDropShot { FVector Muzzle[2], Axis[2]; double Before = 0.; };
            auto Shot = MakeShared<FDropShot>();
            PlaceTarget(50000.);
            Do([this, Shot]
            {
                const auto Sight = Pilot.GetAimContact(Range, false);
                for (int32 I = 0; I < 2; ++I)
                {
                    Shot->Muzzle[I] = Pilot.GetMuzzleLocation(I ? 3 : 1);
                    Shot->Axis[I] = Sight.DirectionFrom(Shot->Muzzle[I], Pilot.GetSightDirection());
                }
                Shot->Before = Pilot.GetLastShot().Time;
                Input(EKeys::Two, IE_Pressed, 1.f);
                Input(EKeys::Two, IE_Released, 0.f);
            });
            ExpectMotion(TEXT("a fitted AC/5 strikes the native target below its straight release ray"), [this, Shot]
            {
                const auto& Hit = Pilot.GetLastShot();
                if (Hit.Time <= Shot->Before || Hit.Victim.Get() != &Target || (Hit.Hardpoint != 1 && Hit.Hardpoint != 3)) return false;
                const int32 I = Hit.Hardpoint == 3 ? 1 : 0;
                const FVector Delta = Hit.Impact - Shot->Muzzle[I], Axis = Shot->Axis[I];
                const double Travel = (Delta.X * Axis.X + Delta.Y * Axis.Y) / Axis.SizeSquared2D();
                const double Seconds = Travel / (Armory::AutoCannon5.Projectile.MetersPerSecond * 100.);
                const double Expected = 490. * Seconds * Seconds, Observed = Axis.Z * Travel - Delta.Z;
                UE_LOG(LogTemp, Display, TEXT("Live AC/5 | %.2f m | measured %.2f cm below launch ray | expected %.2f cm"), Travel * .01, Observed, Expected);
                return Travel > 49000. && Travel < 51000. && Expected > 20. && FMath::Abs(Observed - Expected) < 1.5;
            }, 1.5f);
            return;
        }
        struct FBurst
        {
            int32 Rounds = 30;
            int32 Pulls = 0;
            int32 LongVoices = 0;
            bool Correct = true;
        };
        const auto Burst = MakeShared<FBurst>();
        Press(EKeys::Two);
        ExpectMotion(TEXT("thirty live shells play one discharge cue each and only the final shell gets the drawn-out take"), [this, Burst, EmitterAt, Alternate]
        {
            const int32 Left = Arms().Ammo(TimberWolf::EWeapon::AC5);
            if (Left == Burst->Rounds) return Left == 0 && Burst->Correct && Burst->Pulls == 15 && Burst->LongVoices == (Alternate ? 1 : 0);
            Burst->Correct &= Burst->Rounds - Left == 2;
            Burst->Rounds = Left;
            ++Burst->Pulls;
            for (const int32 Mount : {1,3})
            {
                auto* Channel = EmitterAt(Mount);
                auto* Wave = Channel ? Cast<USoundWave>(Channel->Sound) : nullptr;
                const bool Last = Alternate && Left == 0 && Mount == 3;
                const FString Leaf = Last ? TEXT("AC5LastRound") : TEXT("AC5Fire");
                const FString Folder = Alternate ? TEXT("/Game/Switchyard/Audio/Trump/Reactions/") : TEXT("/Game/Switchyard/Audio/");
                Burst->Correct &= Wave && Channel->IsPlaying() && Wave->GetPathName() == Folder + Leaf + TEXT(".") + Leaf;
                if (Wave && Wave->GetFName() == TEXT("AC5LastRound")) ++Burst->LongVoices;
                UE_LOG(LogTemp, Display, TEXT("AC/5 audio | station %d | remaining %d | %s"), Mount, Left, *GetPathNameSafe(Wave));
            }
            return false;
        }, 30.f);
        Lift(EKeys::Two);
        return;
    }

    struct FLaserRun
    {
        TSet<FName> Heard[4];
        FName Previous[4];
        double Start[4]{};
    };
    const auto Record = MakeShared<FLaserRun>();
    for (int32 Group = 1; Group <= 2; ++Group)
    {
        const int32 Left = Group == 1 ? 0 : 2;
        for (int32 Pull = 0; Pull < 5; ++Pull)
        {
            // Wait for heat as well as recycle so a shutdown cannot masquerade as a repeated take.
            ExpectMotion(TEXT("paired lasers are ready and cool"), [this, Group] { return Pilot.GetGroupReadiness(Group).Ready == 2 && Arms().Heat < 20.; }, 25.f);
            Do([this, Left, Record] { for (int32 Mount : {Left,Left+1}) Record->Start[Mount] = Arms().Cycles[Mount].LastStart; });
            Tap(Group == 1 ? EKeys::One : EKeys::Two);
            ExpectMotion(TEXT("each mounted laser starts a single new burn"), [this, Left, Record]
            {
                return Arms().Cycles[Left].LastStart > Record->Start[Left] && Arms().Cycles[Left+1].LastStart > Record->Start[Left+1];
            });
            ExpectMotion(TEXT("both muzzles play their selected track and each alternate burn draws a fresh take"), [this, Record, Left, Pull, EmitterAt, Alternate]
            {
                const FString Active = Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false);
                FName Heard[2];
                for (int32 Side = 0; Side < 2; ++Side)
                {
                    const int32 Mount = Left + Side;
                    const auto* Channel = EmitterAt(Mount);
                    const auto* Wave = Channel ? Cast<USoundWave>(Channel->Sound) : nullptr;
                    if (!Wave || !Channel->IsPlaying()) return false;
                    const FString Base = ExpectedStockLaserPackage(TimberWolf::Hardpoints[Mount], *Arms().MountedWeapon(Mount));
                    const FString Package = Wave->GetOutermost()->GetName();
                    const bool bExpectedTake = Package == Base || (Alternate &&
                        (Package == Base + TEXT("_02") || Package == Base + TEXT("_03") || Package == Base + TEXT("_04")));
                    if (!Active.Contains(Wave->GetPathName()) || !bExpectedTake) return false;
                    Heard[Side] = Wave->GetFName();
                    if (Alternate && (Heard[Side] == Record->Previous[Mount] || (Pull < 4 && Record->Heard[Mount].Contains(Heard[Side])))) return false;
                }
                for (int32 Side = 0; Side < 2; ++Side)
                {
                    const int32 Mount = Left + Side;
                    Record->Previous[Mount] = Heard[Side];
                    Record->Heard[Mount].Add(Heard[Side]);
                    UE_LOG(LogTemp, Display, TEXT("Laser audio | pull %d | station %d | %s"), Pull + 1, Mount, *Heard[Side].ToString());
                }
                return true;
            }, .8f);
            ExpectMotion(TEXT("the same take remains on each emitter through mid-burn"), [this, Record, Left, EmitterAt]
            {
                const auto& Cycle = Arms().Cycles[Left];
                if (Arms().Time - Cycle.LastStart < .2 || Cycle.BurnLeft <= 0.) return false;
                for (int32 Mount : {Left, Left+1})
                {
                    const auto* Channel = EmitterAt(Mount);
                    if (!Channel || !Channel->Sound || Channel->Sound->GetFName() != Record->Previous[Mount]) return false;
                }
                return true;
            }, .8f);
        }
    }

    const auto Track = Alternate ? RangeClassicAudio::ETrack::Trump : RangeClassicAudio::ETrack::Standard;
    const auto Other = Alternate ? RangeClassicAudio::ETrack::Standard : RangeClassicAudio::ETrack::Trump;
    ExpectMotion(TEXT("both ER larges are ready for the live soundtrack switch"),
        [this] { return Pilot.GetGroupReadiness(1).Ready == 2 && Arms().Heat < 20.; }, 25.f);
    Tap(EKeys::One);
    ExpectMotion(TEXT("the two ER large burns reach the switch point"), [this, Record]
    {
        const auto& Cycle = Arms().Cycles[0];
        if (Cycle.BurnLeft <= .5 || Arms().Time - Cycle.LastStart < .18) return false;
        Record->Start[0] = Cycle.LastStart;
        return true;
    });
    Do([this, Other] { RangeClassicAudio::SaveTrack(Other, Range.GetWorld()); });
    ExpectMotion(TEXT("switching the audio track replaces both live burns without firing another shot"), [this, Record, EmitterAt, Other]
    {
        const FString Playing = Controller.ConsoleCommand(TEXT("au.Debug.ListWaves"), false);
        for (const int32 Mount : {0, 1})
        {
            const auto& Cycle = Arms().Cycles[Mount];
            const auto* Gun = EmitterAt(Mount);
            if (Cycle.LastStart != Record->Start[0] || Cycle.BurnLeft <= 0. || !Gun || !Gun->IsPlaying() ||
                !Gun->Sound || !Playing.Contains(Gun->Sound->GetPathName())) return false;
            if (Gun->Sound->GetPathName().StartsWith(TEXT("/Game/Switchyard/Audio/Trump/")) !=
                (Other == RangeClassicAudio::ETrack::Trump)) return false;
        }
        return true;
    }, 1.f);
    Do([this, Track] { RangeClassicAudio::SaveTrack(Track, Range.GetWorld()); });
}
