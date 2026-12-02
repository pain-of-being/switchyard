// The two physical arm emitters exercise both firing paths on the portable, shipped rig.
// Only the fixture's technology changes for IS fits. No pilot settings or loadouts are saved.
void FRangeControlSmoke::StartApprovedLasers(TFunction<bool(const Armory::FLoadout&)> Install)
{
    using TimberWolf::EWeapon;
    struct FSlot
    {
        EWeapon Weapon;
        int32 Item;
        const TCHAR* Wave;
        int32 Frames;
    };
    static constexpr FSlot Slots[] = {
        {EWeapon::ISSmall, 1003, TEXT("IS_Standard_Laser_Small"), 86788},
        {EWeapon::ISMedium, 1001, TEXT("IS_Standard_Laser_Medium"), 115848},
        {EWeapon::ISLarge, 1008, TEXT("IS_Standard_Laser_Large"), 145960},
        {EWeapon::ISERSmallLaser, 1045, TEXT("IS_ER_Laser_Small"), 86788},
        {EWeapon::ISERMedium, 1046, TEXT("IS_ER_Laser_Medium"), 115848},
        {EWeapon::ISERLarge, 1005, TEXT("IS_Standard_Laser_Large"), 145960},
        {EWeapon::ClanERSmall, 1211, TEXT("Clan_ER_Laser_Small"), 101172},
        {EWeapon::ERMedium, 1212, TEXT("Clan_ER_Laser_Medium"), 135048},
        {EWeapon::ERLarge, 1213, TEXT("Clan_ER_Laser_Large"), 170150}
    };
    static constexpr auto InnerSpherePorts = []
    {
        auto Profile = Armory::TimberWolfProfile;
        Profile.Technology = Armory::EFaction::InnerSphere;
        return Profile;
    }();
    const auto Device = Range.GetWorld()->GetAudioDevice();
    if (!Device.IsValid() || RangeClassicAudio::ActiveTrack() != RangeClassicAudio::ETrack::Standard ||
        FParse::Param(FCommandLine::Get(), TEXT("ClassicLaserMix")))
    {
        UE_LOG(LogTemp, Error, TEXT("Approved laser smoke requires an audio mixer and the ordinary Standard track"));
        Done(false);
        return;
    }
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    const auto Channel = [this](int32 Side)
    {
        return FindObject<UAudioComponent>(&Pilot, *(FString(TEXT("Fire_")) + UTF8_TO_TCHAR(TimberWolf::Hardpoints[Side].Socket)));
    };
    const auto MixerClock = [Device] { return Device.GetAudioDevice()->GetAudioClock(); };
    for (const FSlot Slot : Slots)
    {
        const auto& Def = TimberWolf::WeaponDefinition(Slot.Weapon);
        Armory::FLoadout Fit(Def.Faction == Armory::EFaction::Clan ? Armory::TimberWolfProfile : InnerSpherePorts);
        const bool Valid = Def.ClientItemId == Slot.Item && Fit.SetWeapon(0, Def.Id) && Fit.SetWeapon(1, Def.Id);
        const double Duration = Slot.Frames / 48000.;
        const FString Package = FString(TEXT("/Game/Switchyard/Audio/")) + Slot.Wave;
        const auto Label = [Slot](const TCHAR* Check)
        {
            return FString::Printf(TEXT("approved laser %d (%s): %s"), Slot.Item, Slot.Wave, Check);
        };
        Do([Install, Fit, Valid, this] { Count = Valid && Install(Fit) ? 1 : 0; });
        Expect(*Label(TEXT("both mounts hold the approved full-length wave")), [this, Slot, Channel, Package, Duration]
        {
            if (!Count) return false;
            for (int32 Side : {0, 1})
            {
                const auto* Emitter = Channel(Side);
                const auto* Wave = Emitter ? Cast<USoundWave>(Emitter->Sound) : nullptr;
                if (Arms().MountedWeapon(Side) != Slot.Weapon || !Wave || Wave->GetOutermost()->GetName() != Package ||
                    !FMath::IsNearlyEqual(static_cast<double>(Wave->Duration), Duration, .002) || Wave->bLooping ||
                    !Emitter->bCanPlayMultipleInstances || Emitter->PitchMultiplier != 1.f) return false;
            }
            return true;
        });
        Do([this, MixerClock]
        {
            Mark = MixerClock();
            Input(EKeys::Backslash, IE_Pressed, 1.f);
            Input(EKeys::Backslash, IE_Released, 0.f);
        });
        Expect(*Label(TEXT("both physical muzzles fire")), [this, Channel]
        {
            for (int32 Side : {0, 1})
                if (Arms().Cycles[Side].BurnLeft <= 0. || !Channel(Side) || !Channel(Side)->IsPlaying()) return false;
            return true;
        });
        Expect(*Label(TEXT("both releases reach the end after damage and the visible beams stop")), [this, Channel, MixerClock, Duration]
        {
            if (MixerClock() - Mark < Duration - .18) return false;
            FVector Start, End;
            for (int32 Side : {0, 1})
                if (Arms().Cycles[Side].BurnLeft > 0. || Pilot.GetActiveBeamSegment(Side, Start, End) ||
                    !Channel(Side) || !Channel(Side)->IsPlaying()) return false;
            return true;
        }, Duration + 1.);
        Expect(*Label(TEXT("both one-shots finish naturally")), [Channel, MixerClock, this, Duration, Slot]
        {
            for (int32 Side : {0, 1})
                if (!Channel(Side) || Channel(Side)->IsPlaying()) return false;
            const double Elapsed = MixerClock() - Mark;
            UE_LOG(LogTemp, Display, TEXT("Approved laser | item %d | both arms | %s | %.3f s playback, %.3f s master"),
                Slot.Item, Slot.Wave, Elapsed, Duration);
            return Elapsed >= Duration - .18 && Elapsed <= Duration + .65;
        }, 1.f);
    }
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FRangeControlSmoke::Tick));
}
