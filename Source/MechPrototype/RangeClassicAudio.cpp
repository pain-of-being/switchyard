#include "RangeClassicAudio.h"
#include "RangeArena.h"
#include "RangeGaussPreview.h"
#include "RangeWalker.h"
#include "WeaponDefinitions.h"

#include "ActiveSound.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Sound/SoundWave.h"

namespace
{
constexpr TCHAR AudioSettingsSection[] = TEXT("Switchyard.Audio");
constexpr TCHAR AudioTrackKey[] = TEXT("AlternateAudioTrack");
TOptional<RangeClassicAudio::ETrack> SessionOverride;

bool ClassicRecordingsEnabled()
{
    return !IsRunningCommandlet() && !IsRunningDedicatedServer() && !FParse::Param(FCommandLine::Get(), TEXT("AuthoredAudio"));
}

// Stable donor IDs also cover Clan/IS variants that share a spoken cue.
const TCHAR* OctoberVoice(int32 Item)
{
    switch (Item)
    {
    case 1058: return TEXT("Rotary2");
    case 1059: return TEXT("Rotary5");
    case 1242: return TEXT("LightMG");
    case 1061: case 1243: return TEXT("HeavyMG");
    case 1050: case 1200: return TEXT("LB2");
    case 1201: return TEXT("LB5");
    case 1202: return TEXT("LB10");
    case 1203: return TEXT("LB20");
    case 1041: case 1042: case 1043: case 1044:
    case 1222: case 1223: case 1224: case 1225: return TEXT("ArtemisLRM");
    case 1039: case 1040: case 1230: case 1231: return TEXT("ArtemisSRM");
    case 1250: case 1251: case 1252: return TEXT("ATM");
    case 1067: return TEXT("MRM");
    case 1029: case 1235: return TEXT("Narc");
    case 1037: case 1236: return TEXT("Tag");
    default: return nullptr;
    }
}

// Impacts, missile launches and footfalls can outlive the component that started them.
void StopWorldAudio(UWorld& World)
{
    auto Device = World.GetAudioDevice();
    if (!Device.IsValid()) return;
    const uint32 WorldID = World.GetUniqueID();
    FAudioThread::RunCommandOnAudioThread([Device, WorldID]() mutable
    {
        for (FActiveSound* Voice : Device->GetActiveSounds())
            if (Voice && !Voice->bIsMusic && Voice->GetWorldID() == WorldID) Device->AddSoundToStop(Voice);
    });
}
}

RangeClassicAudio::ETrack RangeClassicAudio::ActiveTrack()
{
    if (SessionOverride.IsSet()) return *SessionOverride;
    const TCHAR* Args = FCommandLine::Get();
    if (FParse::Param(Args, TEXT("StandardAudio")) || FParse::Param(Args, TEXT("AuthoredAudio")) ||
        FParse::Param(Args, TEXT("ClassicLaserMix"))) return ETrack::Standard;

    // The old -TrumpAudio shortcut and a plain launch now share the pilot's preference.
    ETrack Preferred = ETrack::Trump;
    FString Saved;
    if (GConfig && !GGameUserSettingsIni.IsEmpty() &&
        GConfig->GetString(AudioSettingsSection, AudioTrackKey, Saved, GGameUserSettingsIni))
    {
        if (Saved.Equals(TEXT("Standard"), ESearchCase::IgnoreCase)) Preferred = ETrack::Standard;
        else if (Saved.Equals(TEXT("Trump"), ESearchCase::IgnoreCase)) Preferred = ETrack::Trump;
    }
    return TrackAvailable(Preferred) ? Preferred : ETrack::Standard;
}

void RangeClassicAudio::SaveTrack(ETrack Track, UWorld* World)
{
    if (Track == ETrack::Trump && !TrackAvailable(ETrack::Trump)) Track = ETrack::Standard;
    const bool bChanged = Track != ActiveTrack();
    SessionOverride = Track;
    if (GConfig && !GGameUserSettingsIni.IsEmpty())
    {
        GConfig->SetString(AudioSettingsSection, AudioTrackKey, Track == ETrack::Trump ? TEXT("Trump") : TEXT("Standard"), GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
    if (World && bChanged)
    {
        StopWorldAudio(*World);
        for (TActorIterator<ARangeWalker> It(World); It; ++It)
            It->RefreshAudioTrack();
        for (TActorIterator<ARangeArena> It(World); It; ++It)
            It->RefreshAudioTrack();
        for (TActorIterator<ARangeGaussPreview> It(World); It; ++It)
            It->RefreshAudioTrack();
    }
}

const TCHAR* RangeClassicAudio::TrackLabel(ETrack Track)
{
    switch (Track)
    {
        case ETrack::Trump: return TEXT("Donald Trump");
        default: return TEXT("Standard");
    }
}

bool RangeClassicAudio::TrackAvailable(ETrack Track)
{
    if (Track == ETrack::Standard) return true;
    return FPackageName::DoesPackageExist(TEXT("/Game/Switchyard/Audio/Trump/ClassicCockpit2017/ReactorOnline"));
}

bool RangeClassicAudio::IsEnabled()
{
    if (IsRunningCommandlet() || IsRunningDedicatedServer()) return false;
    return ActiveTrack() == ETrack::Trump || ClassicRecordingsEnabled();
}

USoundWave* RangeClassicAudio::FindTrackWave(ETrack Track, const FString& Name, const TCHAR* Folder)
{
    if (IsRunningCommandlet() || IsRunningDedicatedServer()) return nullptr;
    if (Track == ETrack::Standard && !ClassicRecordingsEnabled()) return nullptr;
    const TCHAR* Root = Track == ETrack::Trump ? TEXT("/Game/Switchyard/Audio/Trump") : TEXT("/Game/LocalPlaytests");
    const FString Package = FString::Printf(TEXT("%s/%s/%s"), Root, Folder, *Name);
    if (!FPackageName::DoesPackageExist(Package)) return nullptr;
    return LoadObject<USoundWave>(nullptr, *(Package + TEXT(".") + Name), nullptr, LOAD_NoWarn);
}

USoundWave* RangeClassicAudio::FindWave(const FString& Name, const TCHAR* Folder)
{
    return FindTrackWave(ActiveTrack(), Name, Folder);
}

USoundWave* RangeClassicAudio::FindBettyWave(const FString& Name)
{
    if (IsRunningCommandlet() || IsRunningDedicatedServer()) return nullptr;
    struct FAlias { const TCHAR* Cue; const TCHAR* Event; };
    static constexpr FAlias Aliases[] = {
        {TEXT("HeatCritical"), TEXT("BB_Mech_Heat_Critical")},
        {TEXT("OverrideEngaged"), TEXT("BB_Mech_Override_Engaged")},
        {TEXT("SystemsOffline"), TEXT("BB_Mech_System_Offline")},
        {TEXT("ReactorOnline"), TEXT("BB_Mech_Reactor_Online")},
        {TEXT("SensorsOnline"), TEXT("BB_Mech_Sensors_Online")},
        {TEXT("WeaponsOnline"), TEXT("BB_Mech_Weapons_Online")},
        {TEXT("AllSystemsNominal"), TEXT("BB_Mech_All_Systems_Nominal")},
        {TEXT("GaussAmmoLow"), TEXT("BB_GaussRifle_Ammo_Low")},
        {TEXT("GaussAmmoEmpty"), TEXT("BB_GaussRifle_Ammo_Empty")},
        {TEXT("TargetAcquired"), TEXT("BB_Target_Acquired")},
        {TEXT("NewTargetAcquired"), TEXT("BB_New_Target_Acquired")}
    };
    FString Event = Name;
    for (const auto& Alias : Aliases) if (Name == Alias.Cue) { Event = Alias.Event; break; }
    if (!Event.StartsWith(TEXT("BB_"))) return nullptr;
    // Prefer Ella as heard through the cabin speaker (ArtSource/Audio/ella_cockpit.py) when it is installed.
    const FString Cabin = TEXT("/Game/LocalPlaytests/BettyEllaCockpit/") + Event;
    if (FPackageName::DoesPackageExist(Cabin))
        if (auto* Voice = LoadObject<USoundWave>(nullptr, *(Cabin + TEXT(".") + Event), nullptr, LOAD_NoWarn)) return Voice;
    const FString Package = TEXT("/Game/LocalPlaytests/BettyElla/") + Event;
    return FPackageName::DoesPackageExist(Package)
        ? LoadObject<USoundWave>(nullptr, *(Package + TEXT(".") + Event), nullptr, LOAD_NoWarn) : nullptr;
}

USoundWave* RangeClassicAudio::FindTrackVoice(ETrack Track, const FString& Name, const TCHAR* Folder)
{
    if (IsRunningCommandlet() || IsRunningDedicatedServer()) return nullptr;
    if (Track != ETrack::Standard)
        if (auto* Voice = FindTrackWave(Track, Name, Folder)) return Voice;
    // An incomplete alternate pack falls back to the same voice as Standard.
    // -AuthoredAudio auditions the original prototype recordings, so Ella stays out.
    if (ClassicRecordingsEnabled())
        if (auto* Voice = FindBettyWave(Name)) return Voice;
    if (auto* Voice = FindTrackWave(ETrack::Standard, Name, Folder)) return Voice;
    const FString Package = TEXT("/Game/Switchyard/Audio/") + Name;
    return FPackageName::DoesPackageExist(Package)
        ? LoadObject<USoundWave>(nullptr, *(Package + TEXT(".") + Name), nullptr, LOAD_NoWarn) : nullptr;
}

void RangeClassicAudio::PlayReaction(UObject* WorldContext, FName Name)
{
    UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
    if (!World || World->GetNetMode() == NM_DedicatedServer || ActiveTrack() != ETrack::Trump) return;
    USoundWave* Wave = FindTrackWave(ETrack::Trump, Name.ToString(), TEXT("Reactions"));
    if (!Wave) return;
    UGameplayStatics::PlaySound2D(World, Wave, .36f, 1.f, 0.f, nullptr, nullptr, /*bIsUISound=*/false);
    UE_LOG(LogTemp, Verbose, TEXT("Alternate audio reaction | %s"), *Name.ToString());
}

bool RangeClassicAudio::SpeaksOncePerRack(const Armory::FWeaponDefinition& Weapon)
{
    return Weapon.Delivery == Armory::EDelivery::Missile && OctoberVoice(Weapon.ClientItemId) &&
        ActiveTrack() == ETrack::Trump;
}

USoundWave* RangeClassicAudio::WeaponWave(const Armory::FWeaponDefinition& Weapon, const TCHAR* Phase, USoundWave* Fallback)
{
    struct FVoice { const char* Id; const TCHAR* Stem; };
    static constexpr FVoice Voices[] = {
        {Armory::MachineGun.Id, TEXT("ClanMG")}, {Armory::ISMachineGun.Id, TEXT("ClanMG")}, {Armory::LRM20.Id, TEXT("ClanLRM")},
        {Armory::ISLRM10.Id, TEXT("ClanLRM")},
        {Armory::ISSmallPulse.Id, TEXT("ISMediumPulse")},
        {Armory::ClanSmallPulse.Id, TEXT("ISMediumPulse")},
        {Armory::ISLRM20.Id, TEXT("ClanLRM")},
        {Armory::ISLRM5.Id, TEXT("ClanLRM")},
        {Armory::ISSRM2.Id, TEXT("ISSRM")},
        {Armory::ClanLRM5.Id, TEXT("ClanLRM")},
        {Armory::ClanLRM10.Id, TEXT("ClanLRM")},
        {Armory::ClanLRM15.Id, TEXT("ClanLRM")},
        {Armory::ClanSRM2.Id, TEXT("ISSRM")},
        {Armory::ClanSRM4.Id, TEXT("ISSRM")},
        {Armory::ClanSRM6.Id, TEXT("ISSRM")},
        {Armory::PPC.Id, TEXT("ISPPC")}, {Armory::ISERPPC.Id, TEXT("ISPPC")},
        {Armory::ERPPC.Id, TEXT("ISPPC")}, {Armory::LightPPC.Id, TEXT("ISPPC")}, {Armory::HeavyPPC.Id, TEXT("ISPPC")}, {Armory::SnubPPC.Id, TEXT("ISPPC")}, {Armory::ISMediumPulseLaser.Id, TEXT("ISMediumPulse")},
        {Armory::StreakSRM2.Id, TEXT("ISSRM")}, {Armory::StreakSRM4.Id, TEXT("ISSRM")}, {Armory::StreakSRM6.Id, TEXT("ISSRM")},
        {Armory::ClanStreakSRM2.Id, TEXT("ISSRM")}, {Armory::ClanStreakSRM4.Id, TEXT("ISSRM")}, {Armory::ClanStreakSRM6.Id, TEXT("ISSRM")},
        {Armory::ISSRM6.Id, TEXT("ISSRM")}, {Armory::ISSRM4.Id, TEXT("ISSRM")},
        {Armory::ISGaussRifle.Id, TEXT("ISGauss")},
        {Armory::GaussRifle.Id, TEXT("ClanGauss")}
    };
    const ETrack Track = ActiveTrack();
    if (Track == ETrack::Trump)
        if (const TCHAR* Voice = OctoberVoice(Weapon.ClientItemId))
        {
            const TCHAR* Cue = Voice;
            if (FCString::Strcmp(Phase, TEXT("Armor")) == 0) Cue = TEXT("ArmorTap");
            else if (FCString::Strcmp(Phase, TEXT("Terrain")) == 0) Cue = TEXT("GroundTap");
            return FindTrackWave(Track, Cue, TEXT("OctoberWeapons"));
        }
    if (Track == ETrack::Trump && (Armory::SameId(Weapon.Id, Armory::AutoCannon10.Id) || Armory::SameId(Weapon.Id, Armory::AutoCannon20.Id) ||
        Armory::SameId(Weapon.Id, Armory::ISLB10X.Id) || Weapon.Projectile.ExtraShots > 0))
        return FindTrackWave(Track, FString(TEXT("ISGauss")) + Phase);
    // The alternate AC/5 has a dedicated report and uses the Gauss impact reactions.
    if (Track == ETrack::Trump && Armory::SameId(Weapon.Id, Armory::AutoCannon5.Id) &&
        (FCString::Strcmp(Phase, TEXT("Armor")) == 0 || FCString::Strcmp(Phase, TEXT("Terrain")) == 0))
        return FindTrackWave(Track, FString(TEXT("ISGauss")) + Phase);
    for (const FVoice& Voice : Voices)
        if (Armory::SameId(Weapon.Id, Voice.Id))
            if (auto* Sound = FindTrackWave(Track, FString(Voice.Stem) + Phase)) return Sound;
    return Track == ETrack::Standard ? Fallback : nullptr;
}
