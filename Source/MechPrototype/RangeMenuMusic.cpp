#include "RangeMenuMusic.h"

#include "Components/AudioComponent.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Math/RandomStream.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundWave.h"

namespace
{
constexpr TCHAR MenuAudioSection[] = TEXT("Switchyard.Audio");
constexpr TCHAR MusicVolumeKey[] = TEXT("MenuMusicVolumePercent");
constexpr TCHAR MusicEnabledKey[] = TEXT("MenuMusicEnabled");
constexpr float MatchGain = .25f;
constexpr float FadeSeconds = .35f;
}

void URangeMenuMusic::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (GConfig)
    {
        GConfig->GetInt(MenuAudioSection, MusicVolumeKey, VolumePercent, GGameUserSettingsIni);
        GConfig->GetBool(MenuAudioSection, MusicEnabledKey, bMusicEnabled, GGameUserSettingsIni);
    }
    VolumePercent = FMath::Clamp(VolumePercent, 0, 100);
    const FSoftObjectPath PlaylistAsset(TEXT("/Game/LocalPlaytests/MenuMusic/DA_MenuPlaylist.DA_MenuPlaylist"));
    if (FPackageName::DoesPackageExist(PlaylistAsset.GetLongPackageName()))
        if (const auto* Playlist = Cast<URangeMenuPlaylist>(PlaylistAsset.TryLoad())) Tracks = Playlist->Tracks;
}

void URangeMenuMusic::SetInMatch(bool bMatch)
{
    if (bInMatch == bMatch && IsValid(Voice) && Voice->IsPlaying()) return;
    bInMatch = bMatch;
    UpdatePlayback();
}

void URangeMenuMusic::SetPlaybackSettings(bool bEnabled, int32 Percent)
{
    Percent = FMath::Clamp(Percent, 0, 100);
    if (bMusicEnabled == bEnabled && VolumePercent == Percent) return;
    bMusicEnabled = bEnabled;
    VolumePercent = Percent;
    UpdatePlayback();
}

void URangeMenuMusic::SaveSettings() const
{
    if (!GConfig) return;
    GConfig->SetInt(MenuAudioSection, MusicVolumeKey, VolumePercent, GGameUserSettingsIni);
    GConfig->SetBool(MenuAudioSection, MusicEnabledKey, bMusicEnabled, GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

USoundWave* URangeMenuMusic::ChooseSong() const
{
    const FRandomStream Random(static_cast<int32>(FGuid::NewGuid().A));
    const int32 First = Random.RandHelper(Tracks.Num());
    for (int32 Offset = 0; Offset < Tracks.Num(); ++Offset)
    {
        if (auto* Song = Tracks[(First + Offset) % Tracks.Num()].LoadSynchronous(); Song && Song->Duration > 0.f)
            return Song;
    }
    return LoadObject<USoundWave>(nullptr, TEXT("/Game/Switchyard/Audio/Music/HangarScore.HangarScore"));
}

void URangeMenuMusic::UpdatePlayback()
{
    const bool bPlaying = IsValid(Voice) && Voice->IsPlaying() && Voice->GetPlayState() != EAudioComponentPlayState::FadingOut;
    if (!bMusicEnabled || VolumePercent == 0)
    {
        if (bPlaying) Voice->FadeOut(FadeSeconds, 0.f);
        return;
    }
    const float Volume = VolumePercent / 100.f;
    const float Gain = bInMatch ? MatchGain : 1.f;
    if (bPlaying)
    {
        Voice->SetVolumeMultiplier(Volume);
        Voice->AdjustVolume(FadeSeconds, Gain);
        return;
    }
    if (!Loop)
    {
        USoundWave* Song = ChooseSong();
        if (!Song) return;
        Loop = NewObject<USoundCue>(this);
        auto* Player = NewObject<USoundNodeWavePlayer>(Loop);
        Player->SetSoundWave(Song);
        Player->bLooping = true;
        Loop->FirstNode = Player;
        Loop->Duration = Player->GetDuration();
        Loop->VolumeMultiplier = 1.f;
        Loop->SoundClassObject = Song->GetSoundClass();
        Loop->CacheAggregateValues();
        UE_LOG(LogTemp, Display, TEXT("Background music selected | %s | %.3f seconds"), *Song->GetName(), Song->Duration);
    }
    if (IsValid(Voice)) Voice->Stop();
    // Keep the same UI voice on the audio device when the gameplay world is replaced.
    Voice = UGameplayStatics::CreateSound2D(GetGameInstance(), Loop, Volume, 1.f, 0.f, nullptr, true, true);
    if (!Voice) return;
    Voice->bIsMusic = true;
    Voice->FadeIn(.18f, Gain);
}

void URangeMenuMusic::Deinitialize()
{
    if (IsValid(Voice)) Voice->Stop();
    Voice = nullptr;
    Loop = nullptr;
    Super::Deinitialize();
}
