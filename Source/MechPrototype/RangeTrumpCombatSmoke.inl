// Fresh October Canyon profile: -RangeSmoke -RangeTrumpCombat [-StandardAudio] [-DragonSlayer].
// The Victor uses the same surveyed PPC dead-zone lane as the weapon parity check.
#include "ActiveSound.h"
#include "AudioThread.h"

void FRangeControlSmoke::ScriptTrumpCombat()
{
    struct FReactionProof
    {
        TMap<FName, TSet<uint32>> Starts;
        TSet<FString> Waves;
        TSet<FString> WrongTrack;
        bool bRunning = true;
        int32 Count(FName Name) const
        {
            const auto* Seen = Starts.Find(Name);
            return Seen ? Seen->Num() : 0;
        }
    };
    const auto Mixer = MakeShared<FReactionProof>();
    const bool Alternate = RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump;
    Do([this, Mixer, Alternate]
    {
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        const TWeakObjectPtr<ARangeWalker> Walker(&Pilot);
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Walker, Mixer, Alternate](float)
        {
            if (!Mixer->bRunning || !Walker.IsValid()) return false;
            auto Device = Walker->GetWorld()->GetAudioDevice();
            if (!Device.IsValid()) return true;
            TArray<TPair<FName, uint32>> Playing;
            TSet<FString> Paths;
            const uint32 WorldID = Walker->GetWorld()->GetUniqueID();
            FAudioThread::RunCommandOnAudioThread([&Device, &Playing, &Paths, WorldID]
            {
                for (const FActiveSound* Voice : Device->GetActiveSounds())
                {
                    if (!Voice || Voice->bFinished || !Voice->GetSound() || Voice->GetWorldID() != WorldID) continue;
                    const FString Path = Voice->GetSound()->GetPathName();
                    Paths.Add(Path);
                    if (Path.StartsWith(TEXT("/Game/Switchyard/Audio/Trump/Reactions/")))
                        Playing.Emplace(Voice->GetSound()->GetFName(), Voice->GetPlayOrder());
                }
            });
            FAudioCommandFence Fence;
            Fence.BeginFence();
            Fence.Wait();
            for (const FString& Path : Paths)
            {
                if (Mixer->Waves.Contains(Path)) continue;
                Mixer->Waves.Add(Path);
                UE_LOG(LogTemp, Display, TEXT("Combat mixer wave | %s"), *Path);
                if (Path.StartsWith(TEXT("/Game/Switchyard/Audio/Trump/")) != Alternate)
                    Mixer->WrongTrack.Add(Path);
            }
            for (const auto& Start : Playing)
            {
                TSet<uint32>& Orders = Mixer->Starts.FindOrAdd(Start.Key);
                if (Orders.Contains(Start.Value)) continue;
                Orders.Add(Start.Value);
                UE_LOG(LogTemp, Display, TEXT("Combat reaction mixer | %s | play %u | count %d"),
                    *Start.Key.ToString(), Start.Value, Orders.Num());
            }
            return true;
        }));
    });
    Expect(TEXT("the requested reaction track and game mixer are active in the actual pilot"),
        [this, Alternate]
    {
        return Pilot.IsPlayerControlled() && Pilot.IsLocallyControlled() && Range.GetWorld()->GetAudioDevice().IsValid() &&
            (RangeClassicAudio::ActiveTrack() == RangeClassicAudio::ETrack::Trump) == Alternate;
    });
    if (Pilot.IsDragonSlayer())
    {
        ScriptWeaponFalloff();
        Expect(TEXT("a PPC inside 90 m reacts on both armor and bare structure, while the 91 m shot is quiet"),
            [Mixer, Alternate] { return Mixer->Count(TEXT("PPCTooClose")) == 2 * int32(Alternate); });
    }
    else
    {
        // Use real posed surfaces; the attacker/amount are controlled here to isolate attribution and linked loss.
        const auto ContactOn = [this](ERegion Region)
        {
            const FVector Center = Target.GetRegionCenter(Region);
            for (float Z : {0.f, -100.f, 100.f, 210.f})
                for (int32 Yaw = 0; Yaw < 360; Yaw += 30)
                {
                    const FVector End = Center + FVector(0., 0., Z);
                    const auto Hit = Range.TraceRange(End + FRotator(12.,Yaw,0.).Vector()*2400., End, &Pilot);
                    if (Hit.Walker == &Target && Hit.Region == Region && Hit.Surface) return Hit;
                }
            return FRangeContact{};
        };
        const auto HitSection = [this, ContactOn](ERegion Region, ARangeWalker* Shooter)
        {
            const auto Contact = ContactOn(Region);
            if (Contact.Walker) Target.ApplySurfaceDamage(Contact, 500.f, Shooter);
        };
        Do([this, HitSection]
        {
            Target.ResetTarget();
            HitSection(ERegion::RightArm, &Target);
        });
        Wait(.2f);
        Expect(TEXT("a nonplayer cause can destroy an armed target arm without announcing it"), [this, Mixer]
        {
            return Target.GetDamageModel().IsDisabled(ERegion::RightArm) && Mixer->Count(TEXT("ArmedArmLost")) == 0;
        });
        Do([this, HitSection] { Target.ResetTarget(); HitSection(ERegion::RightArm, &Pilot); });
        Expect(TEXT("the player's direct hit severs the armed right arm once"), [this, Mixer, Alternate]
        {
            return Target.GetDamageModel().IsDisabled(ERegion::RightArm) && Mixer->Count(TEXT("ArmedArmLost")) == int32(Alternate);
        });
        Do([this, HitSection] { HitSection(ERegion::LeftTorso, &Pilot); });
        Expect(TEXT("losing the left torso also announces its newly detached armed left arm"), [this, Mixer, Alternate]
        {
            return Target.GetDamageModel().IsDisabled(ERegion::LeftTorso) && Target.GetDamageModel().IsDisabled(ERegion::LeftArm) &&
                Mixer->Count(TEXT("ArmedArmLost")) == 2 * int32(Alternate);
        });
        Do([this]
        {
            FRangeContact Stump;
            Stump.Walker = &Target;
            Stump.Region = ERegion::RightArm;
            Stump.Facing = MechChassis::EArmorFacing::Front;
            Target.ApplySurfaceDamage(Stump, 1.f, &Pilot);
        });
        Wait(.2f);
        Expect(TEXT("a transferred follow-up on an arm already gone does not repeat it"), [Mixer, Alternate]
        {
            return Mixer->Count(TEXT("ArmedArmLost")) == 2 * int32(Alternate);
        });
        Tap(EKeys::F6);
        Repeat(EKeys::Right, 4);
        Tap(EKeys::BackSpace);
        Tap(EKeys::Five);
        Expect(TEXT("chain fire starts one twenty-missile rack and speaks once at its first tube"), [this, Mixer, Alternate]
        {
            return Arms().Groups.IsChained(5) && Arms().Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo - 20 &&
                Mixer->Count(TEXT("LRMSalvo")) == int32(Alternate);
        });
        Wait(.65f);
        Tap(EKeys::Five);
        Expect(TEXT("two separately triggered chain-fire racks speak twice"), [this, Mixer, Alternate]
        {
            return Arms().Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo - 40 &&
                Arms().Cycles[7].LastStart != Arms().Cycles[8].LastStart && Mixer->Count(TEXT("LRMSalvo")) == 2 * int32(Alternate);
        });
        Tap(EKeys::BackSpace);
        Repeat(EKeys::Left, 4);
        Tap(EKeys::F6);
        Tap(EKeys::Five);
        Expect(TEXT("the first tubes of a simultaneous forty start one reaction before the last tubes leave"), [this, Mixer, Alternate]
        {
            return Arms().Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo - 40 &&
                Arms().Cycles[7].LastStart == Arms().Cycles[8].LastStart && Arms().Cycles[7].MissilesLeft > 0 &&
                Mixer->Count(TEXT("LRMSalvo")) == 3 * int32(Alternate);
        }, 2.f);
        Expect(TEXT("the rest of that paired stream does not repeat the reaction"), [this, Mixer, Alternate]
        {
            return !Arms().Cycles[7].MissilesLeft && !Arms().Cycles[8].MissilesLeft &&
                Mixer->Count(TEXT("LRMSalvo")) == 3 * int32(Alternate);
        }, 3.f);
        for (int32 Episode = 1; Episode <= 2; ++Episode)
        {
            HeatOverride();
            Expect(TEXT("sustained CT heat damage announces once per override episode"), [Mixer, Alternate, Episode]
            {
                return Mixer->Count(TEXT("OverrideDamage")) == Episode * int32(Alternate);
            });
        }
        Do([this]
        {
            // Native eight-probe water strip from the Canyon stride reference, heading 45 degrees.
            const FVector Wet(103936.08, -9145.34, -372.48);
            Pilot.SetActorLocationAndRotation(Wet + FVector(0., 0., Pilot.ActualHalfHeight() + 125.),
                FRotator(0., 45., 0.), false, nullptr, ETeleportType::TeleportPhysics);
            Count = Pilot.GetChassisMesh()->GetFootfallSoundCount();
        });
        Wait(.75f);
        Expect(TEXT("stationary deployment over the water is quiet"), [Mixer] { return Mixer->Count(TEXT("WaterEntry")) == 0; });
        Press(EKeys::W);
        ExpectMotion(TEXT("multiple planted feet on the surveyed water strip announce entry only once"), [this, Mixer, Alternate]
        {
            return Pilot.GetSystems().bGrounded && Pilot.GetChassisMesh()->GetFootfallSoundCount() >= Count + 3 &&
                Mixer->Count(TEXT("WaterEntry")) == int32(Alternate);
        }, 5.f);
        Lift(EKeys::W);
        Tap(EKeys::X);
    }
    Expect(TEXT("every active sound in the combat world came from the selected soundtrack"), [Mixer]
    {
        return Mixer->Waves.Num() >= 4 && Mixer->WrongTrack.IsEmpty();
    });
    Do([Mixer] { Mixer->bRunning = false; });
}
