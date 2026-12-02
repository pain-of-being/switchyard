#pragma once

#include "CoreMinimal.h"

class UWorld;
class USoundWave;
namespace Armory { struct FWeaponDefinition; }

namespace RangeClassicAudio
{
    enum class ETrack : uint8
    {
        Standard = 0,
        Trump = 1
    };

    ETrack ActiveTrack();
    void SaveTrack(ETrack Track, UWorld* World = nullptr);
    const TCHAR* TrackLabel(ETrack Track);
    bool TrackAvailable(ETrack Track);

    // Private recordings and alternate audio tracks are resolved at play time, after the world has initialized.
    USoundWave* FindTrackWave(ETrack Track, const FString& Name, const TCHAR* Folder = TEXT("ClassicAudio2017"));
    USoundWave* FindWave(const FString& Name, const TCHAR* Folder = TEXT("ClassicAudio2017"));
    // Raw Ella asset lookup. Gameplay and previews use FindTrackVoice to honor the pilot's track.
    USoundWave* FindBettyWave(const FString& Name);
    // Selected alternate voice first; Standard (Ella, original, authored) fills missing cues.
    USoundWave* FindTrackVoice(ETrack Track, const FString& Name, const TCHAR* Folder);
    void PlayReaction(UObject* WorldContext, FName Name);
    USoundWave* WeaponWave(const Armory::FWeaponDefinition& Weapon, const TCHAR* Phase, USoundWave* Fallback = nullptr);
    bool SpeaksOncePerRack(const Armory::FWeaponDefinition& Weapon);
    bool IsEnabled();
}
