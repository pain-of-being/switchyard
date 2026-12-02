// -RangeSmoke -RangeCockpitAlerts [-ColdStart | -RangeGaussAmmo [-GaussAmmoExterior]] [-DragonSlayer] [-AuthoredAudio] on Canyon.
#include "ActiveSound.h"
#include "AudioThread.h"

namespace
{
struct FCockpitAlertMixerProbe
{
    TMap<FName, TSet<uint32>> Starts;
    TSet<FName> Playing;
    bool WrongSource = false;
    bool GaussVoiceOverlap = false;
    bool HeardHitConfirmation = false;
    bool Running = true;
    bool WasInCockpit = false;
    bool WasCritical = false;
    bool WasOverheated = false;
    int32 CriticalCrossings = 0;
    int32 EligibleCriticalVoices = 0;
    int32 VentCrossings = 0;
    double LastCriticalVoice = -4.;

    void ObserveHeat(const ARangeWalker& Pilot)
    {
        const bool InCockpit = Pilot.IsPilotListenerInCockpit() && !Pilot.GetHangar();
        const float Fraction = Pilot.GetHeatFraction();
        const bool Critical = Fraction > .8f;
        const bool Overheated = Fraction >= 1.f || Pilot.IsHeatShutdown();
        if (InCockpit && WasInCockpit)
        {
            if (Critical && !WasCritical)
            {
                ++CriticalCrossings;
                const double Now = Pilot.GetWorld()->GetTimeSeconds();
                if (Now - LastCriticalVoice >= 3.)
                {
                    LastCriticalVoice = Now;
                    ++EligibleCriticalVoices;
                }
                UE_LOG(LogTemp, Display, TEXT("Physical warning crossing %d | heat %.4f | eligible voices %d"),
                    CriticalCrossings, Fraction, EligibleCriticalVoices);
            }
            if (Overheated && !WasOverheated) ++VentCrossings;
        }
        WasInCockpit = InCockpit;
        WasCritical = Critical;
        WasOverheated = Overheated;
    }

    void Sample(FAudioDevice& Device)
    {
        struct FSample { FName Name; FString Path; uint32 Order; };
        TArray<FSample> Snapshot;
        FAudioThread::RunCommandOnAudioThread([&Device, &Snapshot]
        {
            for (const FActiveSound* Active : Device.GetActiveSounds())
            {
                if (!Active || Active->bFinished || !Active->GetSound()) continue;
                Snapshot.Add({Active->GetSound()->GetFName(), Active->GetSound()->GetPathName(), Active->GetPlayOrder()});
            }
        });
        FAudioCommandFence Fence;
        Fence.BeginFence();
        Fence.Wait();

        const bool Classic = RangeClassicAudio::IsEnabled();
        Playing.Reset();
        for (auto Sound : Snapshot)
        {
            // Preserve semantic cue counters when the optional pack uses MWO event IDs.
            const USoundWave* Ella = nullptr;
            for (const TCHAR* Cue : {TEXT("TargetAcquired"), TEXT("NewTargetAcquired"), TEXT("GaussAmmoLow"),
                TEXT("GaussAmmoEmpty"), TEXT("HeatCritical"), TEXT("OverrideEngaged"), TEXT("SystemsOffline"), TEXT("ReactorOnline"),
                TEXT("SensorsOnline"), TEXT("WeaponsOnline"), TEXT("AllSystemsNominal")})
                if (const auto* Candidate = RangeClassicAudio::FindBettyWave(Cue); Candidate && Candidate->GetPathName() == Sound.Path)
                {
                    Ella = Candidate;
                    Sound.Name = FName(Cue);
                    break;
                }
            if (Sound.Path.Contains(TEXT("HitConfirm")) || Sound.Path.Contains(TEXT("HitMarker"))) HeardHitConfirmation = true;
            const bool Target = Sound.Name == TEXT("TargetAcquired") || Sound.Name == TEXT("NewTargetAcquired");
            if (!Target && Sound.Name != TEXT("GaussAmmoLow") && Sound.Name != TEXT("GaussAmmoEmpty") &&
                Sound.Name != TEXT("HeatCritical") && Sound.Name != TEXT("HeatWarning") &&
                Sound.Name != TEXT("OverheatVent") && Sound.Name != TEXT("OverrideEngaged") &&
                Sound.Name != TEXT("SystemsOffline") && Sound.Name != TEXT("ReactorOnline") &&
                Sound.Name != TEXT("SensorsOnline") && Sound.Name != TEXT("WeaponsOnline") &&
                Sound.Name != TEXT("AllSystemsNominal")) continue;
            const TCHAR* Folder = Target ? TEXT("ClassicTargeting2017") : TEXT("ClassicCockpit2017");
            const auto* Alternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump
                ? RangeClassicAudio::FindTrackWave(RangeClassicAudio::ETrack::Trump, Sound.Name.ToString(), Folder) : nullptr;
            const TCHAR* Expected = Classic ? (Target ? TEXT("/Game/LocalPlaytests/ClassicTargeting2017/") :
                TEXT("/Game/LocalPlaytests/ClassicCockpit2017/")) : TEXT("/Game/Switchyard/Audio/");
            WrongSource |= Alternate ? Sound.Path != Alternate->GetPathName() : !Ella && !Sound.Path.StartsWith(Expected);
            Playing.Add(Sound.Name);
            auto& Orders = Starts.FindOrAdd(Sound.Name);
            if (Orders.Contains(Sound.Order)) continue;
            Orders.Add(Sound.Order);
            UE_LOG(LogTemp, Display, TEXT("Cockpit mixer | %s | play %u | count %d"), *Sound.Path, Sound.Order, Orders.Num());
        }
        if (Playing.Contains(TEXT("GaussAmmoLow")) || Playing.Contains(TEXT("GaussAmmoEmpty")))
            GaussVoiceOverlap |= Playing.Num() > 1 &&
                (Playing.Contains(TEXT("OverrideEngaged")) || Playing.Contains(TEXT("TargetAcquired")) ||
                 Playing.Contains(TEXT("NewTargetAcquired")) || (Playing.Contains(TEXT("GaussAmmoLow")) && Playing.Contains(TEXT("GaussAmmoEmpty"))));
    }

    int32 Count(FName Name) const
    {
        const auto* Orders = Starts.Find(Name);
        return Orders ? Orders->Num() : 0;
    }

    uint32 FirstPlay(FName Name) const
    {
        const auto* Orders = Starts.Find(Name);
        uint32 First = MAX_uint32;
        if (Orders) for (const uint32 Order : *Orders) First = FMath::Min(First, Order);
        return First;
    }
};
}

void FRangeControlSmoke::ScriptCockpitAlerts()
{
    const auto Audio = MakeShared<FCockpitAlertMixerProbe>();
    Do([this,Audio]
    {
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        UE_LOG(LogTemp, Display, TEXT("Cockpit alert drill | chassis %s | classic %d"),
            Pilot.GetChassisLabel(), RangeClassicAudio::IsEnabled());
        const TWeakObjectPtr<ARangeWalker> Walker(&Pilot);
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Walker, Audio](float)
        {
            if (!Audio->Running || !Walker.IsValid()) return false;
            Audio->ObserveHeat(*Walker.Get());
            auto Device = Walker->GetWorld()->GetAudioDevice();
            if (Device.IsValid()) Audio->Sample(*Device.GetAudioDevice());
            return true;
        }));
    });
    const auto Heard = [this,Audio](const TCHAR* Name, int32 Count)
    {
        Expect(Name, [Audio,Name,Count] { return Audio->Count(Name) == Count; }, 4.f);
    };
    // A restart after the cold drop is silent. Give the voice time to have started before counting.
    const auto Silent = [this,Audio](const TCHAR* Description)
    {
        Wait(2.5f);
        Expect(Description, [Audio] { return Audio->Count(TEXT("ReactorOnline")) == 0; }, 0.f);
    };
    if (FParse::Param(FCommandLine::Get(), TEXT("ColdStart")))
    {
        Expect(TEXT("the drop starts cold with the legs locked"), [this]
        {
            return Pilot.GetSystems().Power == ERangePower::Starting && Pilot.IsStartupMovementLocked();
        });
        Press(EKeys::W);
        Heard(TEXT("ReactorOnline"), 1);
        Expect(TEXT("the whole mech stays locked while Ella reads the report"), [this]
        {
            return Pilot.GetSystems().Power == ERangePower::Online && Pilot.IsStartupMovementLocked() &&
                FMath::Abs(Pilot.GetSpeed()) < 1.f && !Pilot.CanOperateWeapons();
        }, 0.f);
        Heard(TEXT("SensorsOnline"), 1);
        Heard(TEXT("WeaponsOnline"), 1);
        Heard(TEXT("AllSystemsNominal"), 1);
        Expect(TEXT("the report runs reactor, sensors, weapons, all systems nominal"), [Audio]
        {
            return Audio->FirstPlay(TEXT("ReactorOnline")) < Audio->FirstPlay(TEXT("SensorsOnline")) &&
                Audio->FirstPlay(TEXT("SensorsOnline")) < Audio->FirstPlay(TEXT("WeaponsOnline")) &&
                Audio->FirstPlay(TEXT("WeaponsOnline")) < Audio->FirstPlay(TEXT("AllSystemsNominal"));
        }, 0.f);
        Expect(TEXT("the held throttle moves the mech and the weapons come up once the report ends"), [this]
        {
            return !Pilot.IsStartupMovementLocked() && Pilot.GetSpeed() > 100.f && Pilot.CanOperateWeapons();
        }, 5.f);
        Lift(EKeys::W);
        Tap(EKeys::X);
        Tap(EKeys::P); Heard(TEXT("SystemsOffline"), 1);
        Expect(TEXT("manual power-down reaches offline"), [this] { return Pilot.GetSystems().Power == ERangePower::Offline; }, 4.f);
        Tap(EKeys::P);
        Expect(TEXT("the reactor restarts"), [this] { return Pilot.GetSystems().Power == ERangePower::Online; }, 4.f);
        Wait(2.5f);
        Expect(TEXT("a later restart is silent and leaves the legs free"), [this,Audio]
        {
            return Audio->Count(TEXT("ReactorOnline")) == 1 && Audio->Count(TEXT("SensorsOnline")) == 1 &&
                Audio->Count(TEXT("AllSystemsNominal")) == 1 && !Pilot.IsStartupMovementLocked() && !Audio->WrongSource;
        }, 0.f);
        Do([Audio] { Audio->Running = false; });
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("RangeGaussAmmo")))
    {
        const bool Victor = Pilot.IsDragonSlayer();
        const bool Exterior = FParse::Param(FCommandLine::Get(), TEXT("GaussAmmoExterior"));
        const auto Rifle = Victor ? TimberWolf::EWeapon::ISGauss : TimberWolf::EWeapon::ClanGauss;
        const FKey Trigger = Victor ? EKeys::Two : EKeys::Four;
        const int32 Capacity = Victor ? 24 : 10;
        const int32 Mount = Victor ? 1 : 0;
        if (!Victor)
        {
            Tap(EKeys::L);
            Expect(TEXT("the Timber Wolf opens its MechLab"), [this] { return Pilot.GetMechLab().IsValid(); });
            Do([this]
            {
                const auto Lab = Pilot.GetMechLab();
                if (!Lab) return;
                for (const auto Region : Armory::FittingSections)
                    for (int32 Socket = 0; Socket < Armory::MountCount(Region); ++Socket)
                        Lab->SetSocketWeapon(Region, Socket, nullptr);
                Lab->SetSectionVersion(ERegion::LeftArm, "B");
                Lab->SetSocketWeapon(ERegion::LeftArm, 0, Armory::GaussRifle.Id);
                Lab->ApplyDraft();
            });
        }
        Expect(TEXT("the fitted Gauss is ready with its complete reserve"), [this,Rifle,Capacity,Mount]
        {
            return !Pilot.GetHangar() && Arms().MountedWeapon(Mount) == Rifle && Arms().Ammo(Rifle) == Capacity;
        }, 5.f);
        if (Exterior)
        {
            Tap(EKeys::F3);
            Expect(TEXT("the pilot uses the exterior camera"), [this] { return Sys().bThirdPerson; });
        }
        // Cancelling the charge must leave the reserve and both speech counters intact.
        Press(Trigger);
        ExpectMotion(TEXT("the initial test charge starts"), [this,Mount] { return Arms().Cycles[Mount].ChargeStart >= 0.; });
        Lift(Trigger);
        ExpectMotion(TEXT("an early release cancels without a round or a warning"), [this,Audio,Mount,Capacity,Rifle]
        {
            return Arms().Cycles[Mount].ChargeStart < 0. && Arms().Ammo(Rifle) == Capacity &&
                !Audio->Count(TEXT("GaussAmmoLow")) && !Audio->Count(TEXT("GaussAmmoEmpty"));
        });
        for (int32 Left = Capacity - 1; Left >= 0; --Left)
        {
            ExpectMotion(TEXT("the rifle has cooled for the next charge"), [this,Mount]
            {
                return Arms().Time >= Arms().Cycles[Mount].ReadyAt && Pilot.CanOperateWeapons();
            }, 8.f);
            Press(Trigger);
            ExpectMotion(TEXT("the pilot reaches a full charge"), [this,Mount] { return Arms().Cycles[Mount].bAtFullCharge; }, 2.f);
            if (Left == Capacity / 4 && !Exterior) Tap(EKeys::O);
            Lift(Trigger);
            ExpectMotion(TEXT("a charged release spends exactly one round"), [this,Rifle,Left] { return Arms().Ammo(Rifle) == Left; });
            if (Left == Capacity / 4 && !Exterior)
            {
                Expect(TEXT("override speech has priority over the simultaneous low-ammo warning"), [Audio]
                {
                    return Audio->Playing.Contains(TEXT("OverrideEngaged")) && Audio->Count(TEXT("GaussAmmoLow")) == 0;
                }, 3.f);
                Heard(TEXT("GaussAmmoLow"), 1);
            }
            if (!Left && !Exterior) Heard(TEXT("GaussAmmoEmpty"), 1);
            Expect(TEXT("the mixer matches the remaining Gauss reserve"), [Audio,Left,Capacity,Exterior]
            {
                const int32 Low = !Exterior && Left <= Capacity / 4 ? 1 : 0;
                const int32 Empty = !Exterior && Left == 0 ? 1 : 0;
                return Audio->Count(TEXT("GaussAmmoLow")) == Low && Audio->Count(TEXT("GaussAmmoEmpty")) == Empty &&
                    !(Audio->Playing.Contains(TEXT("OverrideEngaged")) && Audio->Playing.Contains(TEXT("GaussAmmoLow")));
            }, 0.f);
            Do([this,Audio,Left]
            {
                UE_LOG(LogTemp, Display, TEXT("Gauss ammo mixer | %s | reserve %d | low %d | empty %d"),
                    Pilot.GetChassisLabel(), Left, Audio->Count(TEXT("GaussAmmoLow")), Audio->Count(TEXT("GaussAmmoEmpty")));
            });
        }
        ExpectMotion(TEXT("the empty rifle finishes its firing cooldown"), [this,Mount]
        {
            return Arms().Time >= Arms().Cycles[Mount].ReadyAt && Pilot.CanOperateWeapons();
        }, 8.f);
        Press(Trigger);
        Wait(1.25f);
        Lift(Trigger);
        Expect(TEXT("a dry trigger on a cooled rifle cannot charge or fire"), [this,Mount,Rifle]
        {
            return Arms().Cycles[Mount].ChargeStart < 0. && Arms().Ammo(Rifle) == 0;
        });
        Tap(EKeys::F6);
        Wait(.25f);
        Expect(TEXT("dry fire and a full rearm keep each cue count and use the selected audio source"), [this,Audio,Capacity,Rifle,Exterior]
        {
            const int32 Expected = Exterior ? 0 : 1;
            return Arms().Ammo(Rifle) == Capacity && Audio->Count(TEXT("GaussAmmoLow")) == Expected &&
                Audio->Count(TEXT("GaussAmmoEmpty")) == Expected && !Audio->WrongSource && !Audio->GaussVoiceOverlap;
        }, 2.f);
        Do([Audio] { Audio->Running = false; });
        return;
    }
    const auto FireTo = [this](float Fraction)
    {
        const auto NextTap = MakeShared<double>(0.);
        Expect(TEXT("actual cockpit fire reaches requested heat"), [this,Fraction,NextTap]
        {
            if (Pilot.GetHeatFraction() >= Fraction || (Fraction >= 1.f && Pilot.IsHeatShutdown())) return true;
            if (WorldTime() >= *NextTap)
            {
                Input(EKeys::Backslash, IE_Pressed, 1.f);
                Input(EKeys::Backslash, IE_Released, 0.f);
                *NextTap = WorldTime() + .22;
            }
            return false;
        }, 38.f);
    };

    Expect(TEXT("a cold deployed cockpit has a mixer and silent alert channels"), [this,Audio]
    {
        return Range.GetWorld()->GetAudioDevice().IsValid() && Pilot.IsPilotListenerInCockpit() &&
            Pilot.IsDragonSlayer() == FParse::Param(FCommandLine::Get(), TEXT("DragonSlayer")) &&
            !Pilot.IsOverridingHeat() && Pilot.GetHeatFraction() < .1f && Audio->Starts.IsEmpty();
    });
    Tap(EKeys::O); Heard(TEXT("OverrideEngaged"), 1);
    Wait(1.8f);
    const auto BeforeHold = MakeShared<FIntPoint>(0, 0);
    FireTo(.87f);
    Expect(TEXT("the first firing sequence reached the warning line and tone"), [Audio]
    {
        return Audio->Count(TEXT("HeatCritical")) >= 1 && Audio->Count(TEXT("HeatWarning")) >= 1;
    });
    Do([Audio,BeforeHold] { *BeforeHold = FIntPoint(Audio->Count(TEXT("HeatCritical")), Audio->Count(TEXT("HeatWarning"))); });
    Wait(.22f);
    Expect(TEXT("a continuous interval above the threshold does not start either sound again"), [this,Audio,BeforeHold]
    {
        return Pilot.GetHeatFraction() > .8f && Audio->Count(TEXT("HeatCritical")) == BeforeHold->X &&
            Audio->Count(TEXT("HeatWarning")) == BeforeHold->Y;
    });
    Expect(TEXT("the firing stop lets the actual sinks rearm the warning"), [this] { return Pilot.GetHeatFraction() < .65f; }, 24.f);
    FireTo(.805f);
    Expect(TEXT("the second firing sequence starts a new critical voice"), [Audio,BeforeHold]
        { return Audio->Count(TEXT("HeatCritical")) > BeforeHold->X; }, 4.f);
    Expect(TEXT("the second firing sequence starts a new warning tone"), [Audio,BeforeHold]
        { return Audio->Count(TEXT("HeatWarning")) > BeforeHold->Y; }, 4.f);
    FireTo(1.015f);
    Expect(TEXT("vent is audible while shutdown override still leaves weapons operational"), [this,Audio]
    {
        return Audio->Count(TEXT("OverheatVent")) > 0 && Pilot.IsOverridingHeat() && !Pilot.IsHeatShutdown() && Pilot.CanOperateWeapons();
    }, 3.f);
    Tap(EKeys::O);
    Expect(TEXT("O-off at full heat returns to automatic shutdown"), [this]
    {
        return !Pilot.IsOverridingHeat() && Pilot.IsHeatShutdown() && !Pilot.CanOperateWeapons();
    });
    Heard(TEXT("SystemsOffline"),1);
    Expect(TEXT("cooling releases the actual shutdown latch"), [this] { return !Pilot.IsHeatShutdown() && Pilot.CanOperateWeapons(); }, 25.f);
    Silent(TEXT("a reactor recovering from a heat shutdown restarts silently"));
    Tap(EKeys::F3);
    Expect(TEXT("exterior mutes the cockpit computer"), [this] { return !Pilot.IsPilotListenerInCockpit(); });
    Tap(EKeys::O); Wait(.3f); Tap(EKeys::F3);
    Expect(TEXT("return to the cockpit with override already engaged is quiet"), [this,Audio]
    {
        return Pilot.IsPilotListenerInCockpit() && Pilot.IsOverridingHeat() && Audio->Count(TEXT("OverrideEngaged")) == 1;
    });
    Tap(EKeys::O); Wait(.22f);
    Expect(TEXT("disarming protection at low heat does not announce a shutdown"), [this,Audio]
    {
        return !Pilot.IsOverridingHeat() && Audio->Count(TEXT("SystemsOffline")) == 1 && Audio->Count(TEXT("OverrideEngaged")) == 1;
    });
    Tap(EKeys::P); Heard(TEXT("SystemsOffline"),2);
    Expect(TEXT("manual power-down reaches offline"), [this] { return Pilot.GetSystems().Power == ERangePower::Offline; });
    Tap(EKeys::P);
    Silent(TEXT("a manual restart is silent"));
    Do([this]
    {
        const FVector Offset = Target.GetRegionCenter(ERegion::Hull) - Target.GetActorLocation();
        Target.SetActorLocation(Pilot.GetSightOrigin() + Pilot.GetSightDirection()*14000. - Offset);
    });
    Tap(EKeys::O); Heard(TEXT("OverrideEngaged"),2);
    Tap(EKeys::R);
    Expect(TEXT("target speech takes the voice immediately and uses its original source"), [Audio]
    {
        return (Audio->Playing.Contains(TEXT("TargetAcquired")) || Audio->Playing.Contains(TEXT("NewTargetAcquired"))) &&
            !Audio->Playing.Contains(TEXT("OverrideEngaged"));
    }, 2.f);
    Expect(TEXT("all six mixer paths select the proper source and hit confirmation stays silent"), [Audio]
    {
        return !Audio->WrongSource && !Audio->HeardHitConfirmation &&
            Audio->CriticalCrossings >= 2 && Audio->Count(TEXT("HeatWarning")) == Audio->CriticalCrossings &&
            Audio->Count(TEXT("HeatCritical")) == Audio->EligibleCriticalVoices &&
            Audio->VentCrossings >= 1 && Audio->Count(TEXT("OverheatVent")) == Audio->VentCrossings &&
            Audio->Count(TEXT("SystemsOffline")) == 2 && Audio->Count(TEXT("ReactorOnline")) == 0 &&
            Audio->Count(TEXT("OverrideEngaged")) == 2;
    });
    Tap(EKeys::O);
    Wait(4.1f);
    FireTo(1.f);
    Expect(TEXT("the separate hot restart begins inside the actual shutdown latch"), [this]
        { return !Pilot.IsOverridingHeat() && Pilot.IsHeatShutdown() && !Pilot.CanOperateWeapons(); }, 2.f);
    Heard(TEXT("SystemsOffline"), 3);
    Tap(EKeys::O);
    Expect(TEXT("O releases the still-hot latch and restores the reactor"), [this]
        { return Pilot.IsOverridingHeat() && !Pilot.IsHeatShutdown() && Pilot.CanOperateWeapons(); });
    Heard(TEXT("OverrideEngaged"), 3);
    Wait(.45f);
    Expect(TEXT("the emergency restart confirms the pilot command once"), [Audio]
        { return Audio->Count(TEXT("ReactorOnline")) == 0 && Audio->Count(TEXT("OverrideEngaged")) == 3 &&
            !Audio->WrongSource && !Audio->HeardHitConfirmation; });
    Do([Audio] { Audio->Running = false; });
}
