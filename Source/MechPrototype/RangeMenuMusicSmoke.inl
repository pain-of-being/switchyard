// -RangeMenuMusic [-RangeMenuMusicReload | -RangeMenuMusicToggle | -RangeMenuMusicReloadOff].
struct FMenuMusicVoice
{
    int32 Count = 0;
    int32 AudibleWorldSources = 0;
    uint32 PlayOrder = 0;
    float Age = 0.f, Volume = 0.f;
    FName Song;
    bool bMusicLoop = false;
    bool bCurated = false;

    bool ContinuesFrom(const FMenuMusicVoice& Previous, float Gain) const
    {
        return Count == 1 && bMusicLoop && PlayOrder == Previous.PlayOrder && Song == Previous.Song &&
            Age > Previous.Age && FMath::IsNearlyEqual(Volume, Gain, .005f);
    }
};

FMenuMusicVoice ReadMenuMusic(const ARangeWalker& Pilot)
{
    FMenuMusicVoice Found;
    auto Device = Pilot.GetWorld()->GetAudioDevice();
    if (!Device.IsValid()) return Found;
    const uint32 WorldID = Pilot.GetWorld()->GetUniqueID();
    FAudioThread::RunCommandOnAudioThread([&Device, &Found, WorldID]
    {
        for (const auto& Pair : Device->GetWaveInstanceSourceMap())
        {
            const FWaveInstance* Wave = Pair.Key;
            if (Wave && Wave->ActiveSound && Wave->ActiveSound->GetWorldID() == WorldID && !Wave->ActiveSound->bIsMusic &&
                Pair.Value && !Pair.Value->IsPaused() && Wave->GetActualVolume() > .00001f)
                ++Found.AudibleWorldSources;
        }
        for (const FActiveSound* Voice : Device->GetActiveSounds())
        {
            if (!Voice || Voice->bFinished || !Voice->bIsMusic) continue;
            ++Found.Count;
            Found.PlayOrder = Voice->GetPlayOrder();
            Found.Age = Voice->PlaybackTime;
            Found.Volume = Voice->GetVolume();
            for (const auto& Pair : Voice->GetWaveInstances())
            {
                const auto* Instance = Pair.Value;
                if (!Instance || !Instance->WaveData) continue;
                Found.Song = Instance->WaveData->GetFName();
                Found.bCurated = Instance->WaveData->GetPathName().StartsWith(TEXT("/Game/LocalPlaytests/MenuMusic/"));
                Found.bMusicLoop = Voice->bIsUISound && Instance->WaveData->NumChannels == 2 && Instance->LoopingMode == LOOP_Forever;
            }
        }
    });
    FAudioCommandFence Fence;
    Fence.BeginFence();
    Fence.Wait();
    return Found;
}

void FHangarInventorySmoke::ScriptMenuMusic()
{
    const bool bReload = FParse::Param(FCommandLine::Get(), TEXT("RangeMenuMusicReload"));
    const bool bToggle = FParse::Param(FCommandLine::Get(), TEXT("RangeMenuMusicToggle"));
    const bool bRequireCurated = FParse::Param(FCommandLine::Get(), TEXT("RequireMenuPlaylist"));
    const auto Opening = MakeShared<FMenuMusicVoice>();
    const auto Deployed = MakeShared<FMenuMusicVoice>();
    FString Shots;
    FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Shots);
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeMenuMusicReloadOff")))
    {
        Step(TEXT("a fresh process opens the hangar silent with Off and its saved 50 percent"), [this](ARangeWalker& Pilot)
        {
            const auto* Music = UGameInstance::GetSubsystem<URangeMenuMusic>(Pilot.GetGameInstance());
            return FPlatformTime::Seconds() - Start > 1. && Pilot.GetHangar() && !Music->IsMusicEnabled() &&
                Music->GetVolumePercent() == 50 && ReadMenuMusic(Pilot).Count == 0;
        });
        Button(TEXT("SETTINGS"));
        Button(TEXT("AUDIO"));
        Click(TEXT("Audio.MenuMusicEnabled"));
        Step(TEXT("On starts one fresh song at the remembered 50 percent"), [bRequireCurated](ARangeWalker& Pilot)
        {
            const auto Voice = ReadMenuMusic(Pilot);
            return Voice.Count == 1 && Voice.bMusicLoop && (!bRequireCurated || Voice.bCurated) &&
                FMath::IsNearlyEqual(Voice.Volume, .50f, .005f) && Voice.Age < 1.5f;
        });
        Button(TEXT("APPLY"));
        return;
    }
    Step(TEXT("the paused hangar loops one stereo song at the saved level"), [Opening, bReload, bToggle, bRequireCurated, Shots](ARangeWalker& Pilot)
    {
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        *Opening = ReadMenuMusic(Pilot);
        if (!Pilot.GetHangar() || !UGameplayStatics::IsGamePaused(&Pilot) || Opening->Count != 1 || !Opening->bMusicLoop || (bRequireCurated && !Opening->bCurated) ||
            !FMath::IsNearlyEqual(Opening->Volume, bReload ? .5f : .35f, .005f) || Opening->Age < .2f) return false;
        UE_LOG(LogTemp, Display, TEXT("Menu music | home voice %u age %.3f gain %.2f song %s"), Opening->PlayOrder, Opening->Age, Opening->Volume, *Opening->Song.ToString());
        if (!bReload && !bToggle && !Shots.IsEmpty()) Pilot.GetWorld()->GetAudioDevice()->StartRecording(nullptr, 30.f);
        return true;
    });
    if (bReload) return;
    if (bToggle)
    {
        Button(TEXT("SETTINGS"));
        Button(TEXT("AUDIO"));
        Click(TEXT("Audio.MenuMusicVolume"));
        Step(TEXT("changing gain keeps the same song playing at 50 percent"), [Opening](ARangeWalker& Pilot)
        {
            const auto Voice = ReadMenuMusic(Pilot);
            return Voice.Count == 1 && Voice.PlayOrder == Opening->PlayOrder && FMath::IsNearlyEqual(Voice.Volume, .5f, .005f);
        });
        Click(TEXT("Audio.MenuMusicEnabled"));
        Step(TEXT("Off releases the voice and retains 50 percent"), [](ARangeWalker& Pilot)
        {
            const auto* Music = UGameInstance::GetSubsystem<URangeMenuMusic>(Pilot.GetGameInstance());
            return !Music->IsMusicEnabled() && Music->GetVolumePercent() == 50 && ReadMenuMusic(Pilot).Count == 0;
        });
        Capture(TEXT("MenuMusic-Off.png"));
        Button(TEXT("BACK"));
        Step(TEXT("Back restores the same song at 35 percent"), [Opening](ARangeWalker& Pilot)
        {
            const auto Voice = ReadMenuMusic(Pilot);
            return Voice.Count == 1 && Voice.bMusicLoop && Voice.Song == Opening->Song &&
                FMath::IsNearlyEqual(Voice.Volume, .35f, .005f);
        });
        Button(TEXT("SETTINGS"));
        Button(TEXT("AUDIO"));
        Click(TEXT("Audio.MenuMusicEnabled"));
        Click(TEXT("Audio.MenuMusicVolume"));
        Button(TEXT("APPLY"));
        Button(TEXT("LOADOUT"));
        Step(TEXT("a level edited while Off is saved and Mech Lab stays silent"), [](ARangeWalker& Pilot)
        {
            const auto Voice = ReadMenuMusic(Pilot);
            int32 Stored = 0;
            bool bEnabled = true;
            return Pilot.GetMechLab() && Voice.Count == 0 && Voice.AudibleWorldSources == 0 &&
                GConfig->GetBool(TEXT("Switchyard.Audio"), TEXT("MenuMusicEnabled"), bEnabled, GGameUserSettingsIni) && !bEnabled &&
                GConfig->GetInt(TEXT("Switchyard.Audio"), TEXT("MenuMusicVolumePercent"), Stored, GGameUserSettingsIni) && Stored == 50;
        });
        return;
    }
    Button(TEXT("LOADOUT"));
    Step(TEXT("the same voice advances while the Mech Lab is paused"), [Opening](ARangeWalker& Pilot)
    {
        const auto Voice = ReadMenuMusic(Pilot);
        if (!Pilot.GetMechLab() || !UGameplayStatics::IsGamePaused(&Pilot) || Voice.Count != 1 || Voice.AudibleWorldSources != 0 ||
            Voice.PlayOrder != Opening->PlayOrder || Voice.Song != Opening->Song || Voice.Age < Opening->Age + 4.f) return false;
        UE_LOG(LogTemp, Display, TEXT("Menu music | loadout voice %u age %.3f"), Voice.PlayOrder, Voice.Age);
        return true;
    });
    Button(TEXT("SETTINGS"));
    Button(TEXT("AUDIO"));
    Capture(TEXT("MenuMusic-Settings.png"));
    Step(TEXT("mute the music using the visible slider"), [](ARangeWalker& Pilot)
    {
        return UseLabPointer(Pilot.GetHangar(), TEXT("Audio.MenuMusicVolume"), nullptr, .002);
    });
    Step(TEXT("mute releases the music voice"), [](ARangeWalker& Pilot) { return ReadMenuMusic(Pilot).Count == 0; });
    Button(TEXT("BACK"));
    Step(TEXT("Back restores the selected song and previous music level"), [Opening](ARangeWalker& Pilot)
    {
        const auto Voice = ReadMenuMusic(Pilot);
        if (Voice.Count != 1 || !Voice.bMusicLoop || Voice.Song != Opening->Song ||
            !FMath::IsNearlyEqual(Voice.Volume, .35f, .005f)) return false;
        *Opening = Voice;
        return true;
    });
    Button(TEXT("SETTINGS"));
    Button(TEXT("AUDIO"));
    Click(TEXT("Audio.MenuMusicVolume"));
    Button(TEXT("APPLY"));
    Step(TEXT("Apply saves the slider level and sends it to the mixer"), [](ARangeWalker& Pilot)
    {
        int32 Stored = 0;
        return GConfig->GetInt(TEXT("Switchyard.Audio"), TEXT("MenuMusicVolumePercent"), Stored, GGameUserSettingsIni) &&
            Stored == 50 && FMath::IsNearlyEqual(ReadMenuMusic(Pilot).Volume, .50f, .005f);
    });
    Button(TEXT("TESTING GROUNDS"));
    Step(TEXT("deployment lowers the continuing song to a quarter of the saved gain"), [Opening, Deployed](ARangeWalker& Pilot)
    {
        const auto Voice = ReadMenuMusic(Pilot);
        if (Pilot.GetHangar() || UGameplayStatics::IsGamePaused(&Pilot) || Voice.AudibleWorldSources == 0 ||
            !Voice.ContinuesFrom(*Opening, .125f)) return false;
        *Deployed = Voice;
        return true;
    });
    Step(TEXT("press Escape in the cockpit"), [](ARangeWalker& Pilot)
    {
        auto* PC = CastChecked<APlayerController>(Pilot.GetController());
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.f));
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Released, 0.f));
        return true;
    });
    Step(TEXT("the pause menu keeps the song at match volume"), [Deployed](ARangeWalker& Pilot)
    {
        const auto Voice = ReadMenuMusic(Pilot);
        if (!Pilot.GetPauseMenu() || !Voice.ContinuesFrom(*Deployed, .125f)) return false;
        UE_LOG(LogTemp, Display, TEXT("Menu music | pause voice %u age %.3f song %s"), Voice.PlayOrder, Voice.Age, *Voice.Song.ToString());
        *Deployed = Voice;
        TapHangarKey(EKeys::L);
        return true;
    });
    Step(TEXT("the cockpit Mech Lab keeps the same song at match volume"), [Deployed](ARangeWalker& Pilot)
    {
        const auto Voice = ReadMenuMusic(Pilot);
        return Pilot.GetMechLab() && Voice.AudibleWorldSources == 0 && Voice.ContinuesFrom(*Deployed, .125f) &&
            Voice.Age > Deployed->Age + 5.f;
    });
    if (!Shots.IsEmpty())
        Step(TEXT("save the stereo master mixer capture"), [Shots](ARangeWalker& Pilot)
        {
            float Channels = 0.f, Rate = 0.f;
            const auto& Mix = Pilot.GetWorld()->GetAudioDevice()->StopRecording(nullptr, Channels, Rate);
            if (Channels < 2.f || Rate <= 0.f || Mix.Num() < 4 * Channels * Rate) return false;
            TArray<int16> PCM;
            PCM.Reserve(Mix.Num());
            for (float Sample : Mix) PCM.Add(static_cast<int16>(FMath::RoundToInt(FMath::Clamp(Sample, -1.f, 1.f) * 32767.f)));
            TArray<uint8> WAV;
            SerializeWaveFile(WAV, reinterpret_cast<const uint8*>(PCM.GetData()), PCM.Num() * sizeof(int16), FMath::RoundToInt(Channels), FMath::RoundToInt(Rate));
            return FFileHelper::SaveArrayToFile(WAV, *(Shots / TEXT("MenuMusic-Mixer.wav")));
        });
    Step(TEXT("travel back to the hangar"), [this](ARangeWalker& Pilot)
    {
        SourceWorld = Pilot.GetWorld();
        const FName Map(*UWorld::RemovePIEPrefix(Pilot.GetWorld()->GetPackage()->GetName()));
        UGameplayStatics::OpenLevel(&Pilot, Map, true, TEXT("Hangar"));
        return true;
    });
    Step(TEXT("returning to the hangar restores full gain on the same voice after travel"), [this, Deployed](ARangeWalker& Pilot)
    {
        return Pilot.GetWorld() != SourceWorld.Get() && Pilot.GetHangar() && ReadMenuMusic(Pilot).ContinuesFrom(*Deployed, .50f);
    });
    if (FParse::Param(FCommandLine::Get(), TEXT("MeasureMenuSilence")))
    {
        Button(TEXT("LOADOUT"));
        Step(TEXT("mute only the music in the Mech Lab"), [](ARangeWalker& Pilot)
        {
            auto* Music = UGameInstance::GetSubsystem<URangeMenuMusic>(Pilot.GetGameInstance());
            Music->SetPlaybackSettings(false, Music->GetVolumePercent());
            return true;
        });
        Step(TEXT("record the Mech Lab after the music fade"), [this](ARangeWalker& Pilot)
        {
            if (FPlatformTime::Seconds() - Start < .8 || ReadMenuMusic(Pilot).Count != 0) return false;
            Pilot.GetWorld()->GetAudioDevice()->StartRecording(nullptr, 2.f);
            return true;
        });
        Step(TEXT("muted Mech Lab produces a silent stereo master"), [this](ARangeWalker& Pilot)
        {
            if (FPlatformTime::Seconds() - Start < 1.) return false;
            float Channels = 0.f, Rate = 0.f, Peak = 0.f;
            const auto& Mix = Pilot.GetWorld()->GetAudioDevice()->StopRecording(nullptr, Channels, Rate);
            for (float Sample : Mix) Peak = FMath::Max(Peak, FMath::Abs(Sample));
            UE_LOG(LogTemp, Display, TEXT("Mech Lab silence | %d samples | %.0f Hz | %.0f channels | peak %.8f"), Mix.Num(), Rate, Channels, Peak);
            return Pilot.GetMechLab() && Channels >= 2.f && Rate > 0.f && Mix.Num() >= .5f * Channels * Rate && Peak < .0001f;
        });
    }
}
