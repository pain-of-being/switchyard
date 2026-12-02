// -RangeSmoke -RangeTrackEnvironment [-AuthoredAudio] [-DragonSlayer] on October Canyon with an isolated profile.
#include "ActiveSound.h"
#include "AudioThread.h"
#include "Misc/PackageName.h"

void FRangeControlSmoke::ScriptTrackEnvironment()
{
    using RangeClassicAudio::ETrack;
    struct FEnvironmentMixer
    {
        TSet<FString> Heard;
        TSet<FString> Playing;
        TSet<FString> Leaks;
        bool bAlternate = false, bDry = false, bRunning = true;
        double From = 0.;

        bool HeardStep() const
        {
            for (const FString& Name : Heard) if (Name.StartsWith(TEXT("Step")) || Name.StartsWith(TEXT("Footfall"))) return true;
            return false;
        }
        bool HeardOutsideStep() const
        {
            for (const FString& Name : Heard) if (Name.StartsWith(TEXT("Step")) && Name.Contains(TEXT("Outside"))) return true;
            return false;
        }
        void Sample(FAudioDevice& Device, double Now)
        {
            TArray<FString> Paths;
            FAudioThread::RunCommandOnAudioThread([&Device, &Paths]
            {
                for (const FActiveSound* Sound : Device.GetActiveSounds())
                    if (Sound && !Sound->bFinished && Sound->GetSound()) Paths.Add(Sound->GetSound()->GetPathName());
            });
            FAudioCommandFence Fence;
            Fence.BeginFence();
            Fence.Wait();
            Playing.Reset();
            for (const auto& Path : Paths)
            {
                if (!Path.StartsWith(TEXT("/Game/"))) continue;
                const FString Name = FPackageName::ObjectPathToObjectName(Path);
                const bool Environment = Name.StartsWith(TEXT("Step")) || Name.StartsWith(TEXT("Footfall")) ||
                    Name.StartsWith(TEXT("Canyon")) || Name.StartsWith(TEXT("Jet")) || Name.StartsWith(TEXT("Coolant")) ||
                    Name.EndsWith(TEXT("DriveLoad")) || Name.EndsWith(TEXT("ReactorIdle")) || Name.EndsWith(TEXT("TorsoYaw")) ||
                    Name.EndsWith(TEXT("TorsoPitch")) || Name.EndsWith(TEXT("PowerDown")) || Name.EndsWith(TEXT("PowerUp")) ||
                    Name == TEXT("CockpitHum") || Name == TEXT("UAVLaunch");
                if (!Environment) continue;
                const bool AlternatePath = Path.StartsWith(TEXT("/Game/Switchyard/Audio/Trump/ClassicAudio2017/"));
                const bool Expected = bAlternate ? AlternatePath :
                    (!AlternatePath && !(bDry && Path.StartsWith(TEXT("/Game/LocalPlaytests/"))));
                if (!Expected)
                {
                    if (Now >= From && !Leaks.Contains(Path))
                    {
                        Leaks.Add(Path);
                        UE_LOG(LogTemp, Error, TEXT("Environmental audio leak | %s"), *Path);
                    }
                    continue;
                }
                if (!Heard.Contains(Name))
                    UE_LOG(LogTemp, Display, TEXT("Environmental mixer | %s | %s"), bAlternate ? TEXT("Alternate") : TEXT("Standard"), *Path);
                Playing.Add(Name);
                Heard.Add(Name);
            }
        }
    };
    const auto Proof = MakeShared<FEnvironmentMixer>();
    const bool Dry = FParse::Param(FCommandLine::Get(), TEXT("AuthoredAudio"));
    const FString Prefix = Pilot.IsDragonSlayer() ? TEXT("Victor") : TEXT("");
    const FString NormalPrefix = Dry ? TEXT("") : Prefix;
    Do([this, Proof, Dry]
    {
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        Proof->bDry = Dry;
        Proof->bAlternate = RangeClassicAudio::ActiveTrack() == ETrack::Trump;
        const TWeakObjectPtr<ARangeWalker> Walker(&Pilot);
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Walker, Proof](float)
        {
            if (!Proof->bRunning || !Walker.IsValid()) return false;
            auto Device = Walker->GetWorld()->GetAudioDevice();
            if (Device.IsValid()) Proof->Sample(*Device.GetAudioDevice(), Walker->GetWorld()->GetTimeSeconds());
            return true;
        }));
    });
    const auto Switch = [this, Proof](ETrack Track)
    {
        Do([this, Proof, Track]
        {
            Proof->bAlternate = Track == ETrack::Trump;
            Proof->Heard.Reset();
            Proof->Playing.Reset();
            RangeClassicAudio::SaveTrack(Track, Range.GetWorld());
            // ActiveSound removal is consumed by the mixer on its next update.
            Proof->From = WorldTime() + .12;
        });
    };
    const auto Listener = [this](FVector Where)
    {
        Do([this, Where] { Controller.SetAudioListenerOverride(nullptr, Where, FRotator::ZeroRotator); });
    };
    const auto HasLoop = [this](FName Name, int32 Channels)
    {
        TInlineComponentArray<UAudioComponent*> Beds(Range.GetArena());
        for (const UAudioComponent* Bed : Beds)
            if (Bed->GetFName() == Name)
            {
                const auto* Wave = Cast<USoundWave>(Bed->Sound);
                return Wave && Wave->NumChannels == Channels && Wave->IsLooping();
            }
        return false;
    };
    Switch(ETrack::Standard);
    Expect(TEXT("the Standard track has a real reactor and the alternate pack is installed"), [Proof, NormalPrefix]
    {
        return RangeClassicAudio::ActiveTrack() == ETrack::Standard && RangeClassicAudio::TrackAvailable(ETrack::Trump) &&
            Proof->Playing.Contains(NormalPrefix + TEXT("ReactorIdle"));
    }, 3.f);
    Press(EKeys::W);
    ExpectMotion(TEXT("normal travel produces drivetrain and a real footstep"), [Proof, NormalPrefix]
    {
        return Proof->Heard.Contains(NormalPrefix + TEXT("DriveLoad")) && Proof->HeardStep();
    }, 5.f);
    Switch(ETrack::Trump);
    ExpectMotion(TEXT("switching during travel replaces both engine loops, cabin and a new planted foot"), [Proof, Prefix]
    {
        return Proof->Playing.Contains(Prefix + TEXT("ReactorIdle")) && Proof->Playing.Contains(Prefix + TEXT("DriveLoad")) &&
            Proof->Heard.Contains(TEXT("CockpitHum")) && Proof->HeardStep();
    }, 5.f);
    ExpectMotion(TEXT("the alternate pack supplies both live torso servos"), [this, Proof, Prefix]
    {
        if (Proof->Heard.Contains(Prefix + TEXT("TorsoPitch")) && Proof->Heard.Contains(Prefix + TEXT("TorsoYaw"))) return true;
        Input(EKeys::MouseX, IE_Axis, 35.f);
        Input(EKeys::MouseY, IE_Axis, 25.f);
        return false;
    }, 2.f);
    Tap(EKeys::F3);
    ExpectMotion(TEXT("exterior plants resolve the alternate outside series"), [Proof] { return Proof->HeardOutsideStep(); }, 4.f);
    Lift(EKeys::W);
    Tap(EKeys::X);
    Tap(EKeys::F3);
    Press(EKeys::SpaceBar);
    ExpectMotion(TEXT("alternate jet ignition and sustained thrust both reach the mixer"), [this, Proof]
    {
        return Sys().bJets && Proof->Playing.Contains(TEXT("JetBurn")) && Proof->Heard.Contains(TEXT("JetIgnition"));
    }, 1.5f);
    Switch(ETrack::Standard);
    ExpectMotion(TEXT("switching during thrust resumes the proper Standard or dry loop under the held jump key"), [this, Proof, Dry]
    {
        return Sys().bJets && Proof->Playing.Contains(Dry ? TEXT("JetThrust") : TEXT("JetBurn"));
    }, 1.2f);
    Lift(EKeys::SpaceBar);
    Wait(.3f);
    Expect(TEXT("Standard cutoff follows its configured audio source"), [Proof, Dry]
    {
        return Proof->Heard.Contains(TEXT("JetCutoff")) == !Dry;
    });
    Switch(ETrack::Trump);
    Do([this] { if (!Sys().bRig) { Input(EKeys::F10, IE_Pressed, 1.f); Input(EKeys::F10, IE_Released, 0.f); } });
    Tap(EKeys::Insert);
    Tap(EKeys::Home);
    Expect(TEXT("coolant and UAV actions play their distinct alternate sounds"), [Proof]
    {
        return Proof->Heard.Contains(TEXT("CoolantCockpit")) && Proof->Heard.Contains(TEXT("UAVLaunch"));
    }, 2.f);
    Tap(EKeys::F6);
    Tap(EKeys::F3);
    Tap(EKeys::Insert);
    Expect(TEXT("external coolant uses the alternate positional sound"), [Proof] { return Proof->Heard.Contains(TEXT("CoolantExterior")); }, 2.f);
    Tap(EKeys::F3);
    Listener(FVector(27200., -111800., 900.));
    Expect(TEXT("the lake polygon plays the alternate stereo loop"), [HasLoop, Proof]
    {
        return HasLoop(TEXT("CanyonLake"), 2) && Proof->Playing.Contains(TEXT("CanyonLake"));
    }, 4.f);
    Switch(ETrack::Standard);
    Wait(.45f);
    Expect(TEXT("switching over the lake replaces the running loop or silences the authored-only map"), [Proof, Dry]
    {
        return Proof->Playing.Contains(TEXT("CanyonLake")) == !Dry;
    }, 3.f);
    Switch(ETrack::Trump);
    Listener(FVector(95200., 10200., 600.));
    Expect(TEXT("the river's own polygon selects the alternate mono loop"), [HasLoop, Proof]
    {
        return HasLoop(TEXT("CanyonRiver"), 1) && Proof->Playing.Contains(TEXT("CanyonRiver")) && !Proof->Playing.Contains(TEXT("CanyonLake"));
    }, 4.f);
    Listener(FVector(-14477., -110606., 307.));
    ExpectMotion(TEXT("a surveyed whirlwind starts one of the alternate spatial gusts"), [Proof]
    {
        return Proof->Playing.Contains(TEXT("CanyonGust1")) || Proof->Playing.Contains(TEXT("CanyonGust2"));
    }, 24.f);
    Switch(ETrack::Standard);
    Do([this] { Controller.ClearAudioListenerOverride(); });
    Wait(.4f);
    Expect(TEXT("the Standard cockpit returns with no off-track environmental voices across all switches"), [Proof, NormalPrefix]
    {
        return Proof->Leaks.IsEmpty() && Proof->Playing.Contains(NormalPrefix + TEXT("ReactorIdle"));
    }, 4.f);
    Do([Proof] { Proof->bRunning = false; });
}
