#pragma once

#include "Engine/DataAsset.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RangeMenuMusic.generated.h"

class UAudioComponent;
class USoundCue;
class USoundWave;

UCLASS(BlueprintType)
class URangeMenuPlaylist final : public UDataAsset
{
    GENERATED_BODY()

public:
    // Only the selected song should bring its streaming audio into memory.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Music") TArray<TSoftObjectPtr<USoundWave>> Tracks;
};

UCLASS()
class URangeMenuMusic final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    void Initialize(FSubsystemCollectionBase& Collection) override;
    void Deinitialize() override;
    void SetInMatch(bool bMatch);
    bool IsMusicEnabled() const { return bMusicEnabled; }
    int32 GetVolumePercent() const { return VolumePercent; }
    void SetVolumePercent(int32 Percent) { SetPlaybackSettings(bMusicEnabled, Percent); }
    void SetPlaybackSettings(bool bEnabled, int32 Percent);
    void SaveSettings() const;

private:
    void UpdatePlayback();
    USoundWave* ChooseSong() const;

    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Voice;
    UPROPERTY(Transient) TObjectPtr<USoundCue> Loop;
    TArray<TSoftObjectPtr<USoundWave>> Tracks;
    int32 VolumePercent = 35;
    bool bMusicEnabled = true;
    bool bInMatch = true;
};
