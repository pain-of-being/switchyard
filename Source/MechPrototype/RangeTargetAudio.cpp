#include "RangeWalker.h"
#include "RangeClassicAudio.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWave.h"

void ARangeWalker::PlayTargetCue(bool bVoice, FName Cue, float Gain)
{
    if (!IsPlayerControlled() || !IsLocallyControlled()) return;
    auto& Channel = bVoice ? TargetVoice : MissileTone;
    if (Cue.IsNone())
    {
        if (Channel) Channel->Stop();
        return;
    }
    auto& Wave = TargetSounds.FindOrAdd(Cue);
    if (!Wave)
    {
        const FString Name = Cue.ToString();
        if (bVoice) Wave = RangeClassicAudio::FindTrackVoice(RangeClassicAudio::ActiveTrack(), Name, TEXT("ClassicTargeting2017"));
        if (!Wave) Wave = RangeClassicAudio::FindWave(Name, TEXT("ClassicTargeting2017"));
        if (!Wave && RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Standard)
            Wave = LoadObject<USoundWave>(nullptr, *FString::Printf(TEXT("/Game/Switchyard/Audio/%s.%s"), *Name, *Name));
        if (!Wave) return;
    }
    if (!Channel)
    {
        Channel = NewObject<UAudioComponent>(this, bVoice ? TEXT("TargetCallout") : TEXT("MissileSeeker"));
        Channel->bAutoActivate = false;
        Channel->bStopWhenOwnerDestroyed = true;
        Channel->bAllowSpatialization = false;
        Channel->RegisterComponent();
    }
    Channel->Stop();
    if (bVoice && CockpitAlertVoice && CockpitAlertVoice->IsPlaying()) CockpitAlertVoice->Stop();
    Channel->SetSound(Wave);
    Channel->SetVolumeMultiplier(Gain);
    Channel->Play();
}

void ARangeWalker::PlayContactVoice(bool bSwitch)
{
    PlayTargetCue(true, bSwitch ? TEXT("NewTargetAcquired") : TEXT("TargetAcquired"), .32546f);
}

void ARangeWalker::UpdateLockSound(float Previous)
{
    if (LockFraction >= 1.f && Previous < 1.f)
        PlayTargetCue(false, TEXT("MissileAcquired"), .05623f);
    else if (Previous <= 0.f && LockFraction > 0.f)
        PlayTargetCue(false, TEXT("MissileAcquiring"), .03162f);
    else if (LockFraction < 1.f && Previous >= 1.f)
        PlayTargetCue(false, TEXT("MissileLost"), .05623f);
    else if (LockFraction <= 0.f && Previous > 0.f)
        PlayTargetCue(false, NAME_None, .05623f);
}
