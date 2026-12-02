// Included by RangeSmokeCheck.cpp only. The second -RangeSmoke stage: a control regression suite.
// It runs on the core ticker in real time, so it keeps polling while the range is paused, and every
// action is a physical key or mouse event sent through the player controller.

// A pilot's hand on the mouse, for drills that put the sights on a point. It moves no faster than the actuators
// can follow, and it keeps count of the movement it has asked for that the sights have yet to make, so it neither
// winds up against the aim lag nor corrects twice for one error. It goes only by what a pilot can see.
struct FRangeMouseHand
{
    FRotator From = FRotator::ZeroRotator;
    FRotator Last = FRotator(1000., 1000., 0.);
    FVector2D Asked = FVector2D::ZeroVector;  // Yaw and pitch in degrees since From.
    FVector2D Coming = FVector2D::ZeroVector; // Asked for and not yet seen, as of the last look.
    uint64 Frame = 0;
    int32 Still = 0;
    bool bArm = false;

    // The share of the base mouse gain at each optical step: 95% at 1.5x and 80% at 2x.
    static double ZoomGain(float Zoom) { return Zoom >= 2.f ? .80 : Zoom >= 1.5f ? .95 : 1.; }

    // Nothing more than this many degrees is still on its way.
    bool IsSettled(double Degrees = .002) const { return Coming.GetAbsMax() < Degrees; }

    // Moves the torso sight, or the free arms' own, toward Desired and returns its largest error in degrees.
    template <typename SendAxis>
    double Steer(const ARangeWalker& Pilot, const FRotator& Desired, bool bSteerArm, SendAxis&& Send)
    {
        const FRotator Now = (bSteerArm ? Pilot.GetWeaponAimDirection() : Pilot.GetSightDirection()).Rotation();
        const FRotator Step = (Now - Last).GetNormalized();
        Still = FMath::Max(FMath::Abs(Step.Yaw), FMath::Abs(Step.Pitch)) < 1.e-4 ? Still + 1 : 0;
        const uint64 Looks = GFrameCounter - Frame;
        // A fresh grip, or sights that have stood still: what was asked for has arrived or was lost against a stop.
        if (Looks > 3 || bArm != bSteerArm || Still >= 4)
        {
            From = Now;
            Asked = FVector2D::ZeroVector;
            Still = 0;
            bArm = bSteerArm;
        }
        const double Seconds = Pilot.GetWorld()->GetDeltaSeconds() * static_cast<double>(FMath::Clamp<uint64>(Looks, 1, 3));
        const FRotator Moved = (Now - From).GetNormalized(), Error = (Desired - Now).GetNormalized();
        Coming = Asked - FVector2D(Moved.Yaw, Moved.Pitch);
        const double YawStep = (bSteerArm ? TimberWolf::YawAxis.ArmRate : TimberWolf::YawAxis.TorsoRate) * Seconds;
        const double PitchStep = (bSteerArm ? TimberWolf::PitchAxis.ArmRate : TimberWolf::PitchAxis.TorsoRate) * Seconds;
        const FVector2D More(FMath::Clamp(Error.Yaw - Coming.X, -YawStep, YawStep),
            FMath::Clamp(Error.Pitch - Coming.Y, -PitchStep, PitchStep));
        const double PerCount = FMath::Max(Pilot.GetAimSensitivity() * ZoomGain(Pilot.GetZoom()), 1.e-6);
        if (More.X != 0.) Send(EKeys::MouseX, static_cast<float>(More.X / PerCount));
        if (More.Y != 0.) Send(EKeys::MouseY, static_cast<float>(More.Y / PerCount));
        Asked += More;
        Coming += More;
        Last = Now;
        Frame = GFrameCounter;
        return FMath::Max(FMath::Abs(Error.Yaw), FMath::Abs(Error.Pitch));
    }
};

class FRangeControlSmoke : public TSharedFromThis<FRangeControlSmoke>
{
public:
    FRangeControlSmoke(ARangeGameMode& Game, APlayerController& Player, ARangeWalker& Walker, ARangeWalker& Dummy,
        TFunction<void(bool)> InDone)
        : Range(Game), Controller(Player), Pilot(Walker), Target(Dummy), Done(MoveTemp(InDone)) {}

    void StartApprovedLasers(TFunction<bool(const Armory::FLoadout&)> Install);

    void Start(bool bCanyonOnly = false, bool bParity = false)
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("RangeNativeTimberWolfPods"))) ScriptNativeTimberWolfPods();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeNativeTimberWolf"))) ScriptNativeTimberWolf();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeCockpitControls"))) ScriptCockpitControls();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeVideoSettings"))) ScriptVideoSettings();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeKeyBindings"))) ScriptKeyBindings();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeTrumpWeapons"))) ScriptTrumpWeapons();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeAudioTrackSmoke"))) ScriptAudioTrackSettings();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeCanyonBrushCheck"))) ScriptCanyonBrush();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeMovementSmoke"))) ScriptMovement();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeObserverSmoke"))) ObserverAndRespawn();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeSensorArc"))) ScriptSensorArc();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeSensorCover"))) ScriptSensorCover();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeWeaponFalloff"))) ScriptWeaponFalloff();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeLargePulseStudy"))) ScriptLargePulseStudy();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeClanGauss"))) ScriptClanGauss();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeCockpitAlerts"))) ScriptCockpitAlerts();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeTrumpCombat"))) ScriptTrumpCombat();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeTrackEnvironment"))) ScriptTrackEnvironment();
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeLabSystems"))) ScriptLabSystems(false);
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeLabSystemsReload"))) ScriptLabSystems(true);
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeMechLabReload"))) ScriptMechLab(true);
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeMechLabSmoke")))
        {
            ScriptMountClearance();
            ScriptMechLab(false);
        }
        else if (FParse::Param(FCommandLine::Get(), TEXT("RangeScaleSmoke"))) ScriptNativeScale();
        else if (bParity) ScriptParity();
        else if (bCanyonOnly) CanyonTraversal();
        else Script();
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FRangeControlSmoke::Tick));
    }

private:
    struct FStep
    {
        FString Name;
        TFunction<void()> Act;
        TFunction<bool()> Until;
        float Timeout = 0.f;
        bool bRequired = false;
        bool bUseWorldClock = false;
    };

    ARangeGameMode& Range;
    APlayerController& Controller;
    ARangeWalker& Pilot;
    ARangeWalker& Target;
    TFunction<void(bool)> Done;
    TArray<FStep> Steps;
    int32 Current = -1;
    float Elapsed = 0.f;
    double StepWorldStart = 0.;
    int32 Checks = 0;
    int32 Failures = 0;
    FKey SteerKey;
    double Mark = 0.;
    float Number = 0.f;
    int32 Count = 0;
    FVector Spot = FVector::ZeroVector;
    UBoxComponent* LockCover = nullptr;
    UBoxComponent* MountAimPlate = nullptr;
    TWeakObjectPtr<ACameraActor> MountPhoto;

    // One step per frame at most: each action gets a frame of input processing before its check polls.
    bool Tick(float DeltaTime)
    {
        if (Current >= 0)
        {
            const FStep& Step = Steps[Current];
            Elapsed += DeltaTime;
            const bool bMet = !Step.Until || Step.Until();
            // Asset streaming can consume wall time while Unreal caps the physics delta.
            // Keep an independent real-time watchdog even when a motion check uses simulated time.
            const double Age = Step.bUseWorldClock ? WorldTime()-StepWorldStart : Elapsed;
            if (!bMet && Age < Step.Timeout && Elapsed < 6.f*Step.Timeout+8.f) return true;
            if (Step.bRequired)
            {
                ++Checks;
                if (!bMet)
                {
                    ++Failures;
                    UE_LOG(LogTemp, Error, TEXT("Range smoke failed at %s (%.2f s)"), *Step.Name, Elapsed);
                }
            }
        }
        if (++Current >= Steps.Num())
        {
            Release();
            UE_LOG(LogTemp, Display, TEXT("Controls | %d checks, %d failed"), Checks, Failures);
            Done(Failures == 0);
            return false;
        }
        Elapsed = 0.f;
        StepWorldStart = WorldTime();
        if (Steps[Current].Act) Steps[Current].Act();
        return true;
    }

    void Do(TFunction<void()> Act) { Steps.Add({FString(), MoveTemp(Act), nullptr, 0.f, false}); }
    void Wait(float Seconds) { Steps.Add({FString(), nullptr, [] { return false; }, Seconds, false}); }
    void Expect(const TCHAR* Name, TFunction<bool()> Condition, float Timeout = 1.f)
    {
        Steps.Add({Name, nullptr, MoveTemp(Condition), Timeout, true});
    }

    void ExpectMotion(const TCHAR* Name, TFunction<bool()> Condition, float Timeout=1.f)
    {
        Steps.Add({Name,nullptr,MoveTemp(Condition),Timeout,true,true});
    }

    void Input(const FKey& Key, EInputEvent Event, float Amount)
    {
        Controller.InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Amount));
    }
    void Tap(const FKey& Key) { Do([this, Key] { Input(Key, IE_Pressed, 1.f); Input(Key, IE_Released, 0.f); }); }
    void Press(const FKey& Key) { Do([this, Key] { Input(Key, IE_Pressed, 1.f); }); }
    void Lift(const FKey& Key) { Do([this, Key] { Input(Key, IE_Released, 0.f); }); }
    void Repeat(const FKey& Key, int32 Times) { for (int32 Index = 0; Index < Times; ++Index) Tap(Key); }

    void Capture(const TCHAR* Filename)
    {
        Do([Filename]
        {
            FString Directory;
            if (FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Directory))
                FScreenshotRequest::RequestScreenshot(FPaths::Combine(Directory, Filename), false, false);
        });
        Wait(.3f);
    }

    const FRangePilotSystems& Sys() const { return Pilot.GetSystems(); }
    const TimberWolf::FArsenal& Arms() const { return Pilot.GetArsenal(); }
    bool Started(int32 Mount) const { return Arms().Cycles[Mount].ReadyAt > Arms().Time; }
    bool AnyStarted() const
    {
        for (int32 Mount = 0; Mount < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Mount)
            if (Started(Mount)) return true;
        return false;
    }
    bool AllStarted() const
    {
        for (int32 Mount = 0; Mount < static_cast<int32>(TimberWolf::Hardpoints.size()); ++Mount)
            if (Arms().MountedWeapon(Mount) && !Started(Mount)) return false;
        return true;
    }
    bool Notice(const TCHAR* Text) const { return Sys().Notice.Contains(Text); }
    double WorldTime() const { return Range.GetWorld()->GetTimeSeconds(); }
    FVector Camera() const { return Controller.PlayerCameraManager->GetCameraLocation(); }
    double CameraFromEye() const { return FVector::Dist(Camera(), Pilot.GetSightOrigin()); }
    float HullStructure() const { return Pilot.GetDamageModel().GetHealth(ERegion::Hull).Structure; }
    static double SectionHealth(const ARangeWalker& Walker)
    {
        double Total = 0.;
        for (const auto Region : MechChassis::AllRegions)
        {
            const auto& Part = Walker.GetDamageModel().GetHealth(Region);
            Total += Part.Armor + Part.Structure;
        }
        return Total;
    }
    static float HullMax() { return MechChassis::GetRegionDefinition(MechChassis::DefaultChassis, ERegion::Hull).MaxStructure; }

    static int32 ScreenshotCount()
    {
        TArray<FString> Files;
        IFileManager::Get().FindFiles(Files, *FPaths::Combine(FPaths::ScreenShotDir(), TEXT("*.png")), true, false);
        return Files.Num();
    }

    void Release()
    {
        for (const FKey& Key : {EKeys::W, EKeys::A, EKeys::D, EKeys::R, EKeys::F, EKeys::LeftShift, EKeys::SpaceBar,
                 EKeys::LeftAlt, EKeys::Six, EKeys::Tab, EKeys::Q})
            Input(Key, IE_Released, 0.f);
        SteerKey = FKey();
    }

    // Holds A or D until the legs face the dummy; returns true once aligned and released.
    bool SteerToward()
    {
        const FVector ToTarget = Target.GetActorLocation() - Pilot.GetActorLocation();
        const double Error = FMath::FindDeltaAngleDegrees(Pilot.GetActorRotation().Yaw, ToTarget.Rotation().Yaw);
        const FKey Want = FMath::Abs(Error) < 1.5 ? FKey() : (Error > 0. ? EKeys::D : EKeys::A);
        if (Want != SteerKey)
        {
            if (SteerKey.IsValid()) Input(SteerKey, IE_Released, 0.f);
            if (Want.IsValid()) Input(Want, IE_Pressed, 1.f);
            SteerKey = Want;
        }
        return !SteerKey.IsValid();
    }

    // The drills' hand on the mouse. The arm sight is the weapons' own while the arms are free.
    FRangeMouseHand Hand;
    double SteerSight(const FRotator& Desired, bool bArm = false)
    {
        return Hand.Steer(Pilot, Desired, bArm, [this](const FKey& Axis, float Counts) { Input(Axis, IE_Axis, Counts); });
    }

    // Keep the fine sight inputs within the central pixels of the advanced optic.
    bool LevelSight()
    {
        const FVector ToHull = Target.GetChassisMesh()->GetSocketLocation(TEXT("Pelvis")) - Pilot.GetSightOrigin();
        return SteerSight(ToHull.Rotation()) < .09;
    }

    void Script()
    {
        StockAndPages();
        OpticsAndPower();
        WeaponGroups();
        HeatOverride();
        ObserverAndRespawn();
        Contacts();
        SensorsAndFixture();
        CanyonTraversal();
        Settle();
    }

    void ScriptParity();
    void ScriptMechLab(bool bReload);
    void ScriptLabSystems(bool bReload);
    void ScriptCockpitAlerts();
    void ScriptTrumpCombat();
    void ScriptTrackEnvironment();
    void ScriptVideoSettings();
    void ScriptKeyBindings();
    void ScriptAudioTrackSettings();
    void ScriptTrumpWeapons();
    void ScriptHeavyBallisticFit();
    void ScriptMountClearance();
    void ScriptNativeScale();
    void ScriptNativeTimberWolf();
    void ScriptNativeTimberWolfPods();
    void ScriptMovement();
    void ScriptCanyonBrush();
    void ScriptCockpitControls();
    void ScriptSensorCover();
    void ScriptSensorArc();
    void ScriptWeaponFalloff();
    void ScriptLargePulseStudy();
    void ScriptClanGauss();
    void CaptureMountFit(const TCHAR* Filename, bool FullBody = false);

    // Shift is pressed in its own frame and held across the chorded taps.
    void Shifted(TFunction<void()> Taps)
    {
        Press(EKeys::LeftShift);
        Wait(.05f);
        Taps();
        Lift(EKeys::LeftShift);
    }

    void StockAndPages()
    {
        Expect(TEXT("legacy stage leaves a stock, powered cockpit"), [this]
        {
            return !Sys().bRig && Sys().Power == ERangePower::Online && Sys().Page == ERangePage::Cockpit &&
                !Sys().bSpectator && Pilot.CanOperateWeapons();
        });
        Tap(EKeys::J);
        Expect(TEXT("J on the starter fit reports the ECM is not fitted"), [this] { return Notice(TEXT("Not fitted")) && !Sys().bCounter; });
        Do([this] { Spot=Pilot.GetActorLocation(); });
        Press(EKeys::SpaceBar);
        Expect(TEXT("the starting loadout lifts on Space and burns fuel"),[this]
        {
            return Sys().bJets && !Sys().bGrounded && Sys().Fuel<.97f && Pilot.GetActorLocation().Z>Spot.Z+22.;
        });
        Lift(EKeys::SpaceBar);
        Expect(TEXT("the starting loadout lands back in the wash"),[this]
        {
            return Sys().bGrounded && FMath::Abs(Pilot.GetActorLocation().Z-Spot.Z)<4.;
        },3.f);
        Tap(EKeys::V);
        ExpectMotion(TEXT("V opens the 4.4x optic on the starter fit"), [this] { return CheckScopeOptic(Controller,Pilot,false); });
        Tap(EKeys::V);
        Expect(TEXT("V closes the starter optic"), [this] { return !Sys().bAdvancedZoom && !Pilot.IsScopePanelShown(); });

        Tap(EKeys::F1);
        Expect(TEXT("F1 opens the controls page"), [this] { return Sys().Page == ERangePage::Controls && Sys().HelpPage == 0; });
        Capture(TEXT("Controls-Help.png"));
        Tap(EKeys::MouseScrollDown);
        Expect(TEXT("scrolling down turns to help page 2"), [this] { return Sys().HelpPage == 1; });
        Repeat(EKeys::MouseScrollDown, 2);
        Expect(TEXT("help pages wrap after the third"), [this] { return Sys().HelpPage == 0; });
        Tap(EKeys::MouseScrollUp);
        Expect(TEXT("scrolling up wraps back to the last help page"), [this] { return Sys().HelpPage == 2; });
        Tap(EKeys::One);
        Wait(.2f);
        Expect(TEXT("an open page swallows the fire keys"), [this] { return !AnyStarted(); }, .1f);
        Tap(EKeys::F1);
        Expect(TEXT("F1 closes the controls page"), [this] { return Sys().Page == ERangePage::Cockpit; });

        Tap(EKeys::B);
        Expect(TEXT("B opens the battle grid"), [this] { return Sys().Page == ERangePage::Grid && Sys().bGridInfo; });
        Capture(TEXT("Controls-Grid.png"));
        Tap(EKeys::I);
        Expect(TEXT("I hides the grid information"), [this] { return !Sys().bGridInfo; });
        Tap(EKeys::I);
        Expect(TEXT("I shows the grid information"), [this] { return Sys().bGridInfo; });
        Tap(EKeys::B);
        Expect(TEXT("B returns to the cockpit"), [this] { return Sys().Page == ERangePage::Cockpit && Pilot.CanOperateWeapons(); });

        Press(EKeys::Tab);
        Expect(TEXT("held Tab shows the score"), [this] { return Sys().bScoreboard; });
        Lift(EKeys::Tab);
        Expect(TEXT("releasing Tab hides the score"), [this] { return !Sys().bScoreboard; });
        Press(EKeys::Q);
        Expect(TEXT("held Q shows the target overlay"), [this] { return Sys().bTargetOverlay; });
        Lift(EKeys::Q);
        Expect(TEXT("releasing Q hides the target overlay"), [this] { return !Sys().bTargetOverlay; });
        Tap(EKeys::Semicolon);
        Expect(TEXT("; hides friendly icons"), [this] { return !Sys().bFriendlyIcons; });
        Tap(EKeys::Semicolon);
        Expect(TEXT("; shows friendly icons"), [this] { return Sys().bFriendlyIcons; });
        Tap(EKeys::F9);
        Expect(TEXT("F9 shows telemetry"), [this] { return Sys().bTelemetry; });
        Tap(EKeys::F9);
        Expect(TEXT("F9 hides telemetry"), [this] { return !Sys().bTelemetry; });
        Tap(EKeys::F11);
        Wait(.2f);
        Expect(TEXT("F11 without Shift leaves the HUD up"), [this] { return Sys().bHud; }, .1f);
        Shifted([this] { Tap(EKeys::F11); });
        Expect(TEXT("Shift+F11 hides the HUD"), [this] { return !Sys().bHud; });
        Shifted([this] { Tap(EKeys::F11); });
        Expect(TEXT("Shift+F11 restores the HUD"), [this] { return Sys().bHud; });
        Do([this] { Count = ScreenshotCount(); });
        Tap(EKeys::F12);
        Expect(TEXT("F12 requests a screenshot"), [this] { return Notice(TEXT("Screenshot requested")); });
        Expect(TEXT("the F12 screenshot is written to the screenshot folder"), [this] { return ScreenshotCount() > Count; }, 4.f);

        Tap(EKeys::Escape);
        Expect(TEXT("Escape pauses the range"), [this] { return Sys().Page == ERangePage::Pause && Range.GetWorld()->IsPaused(); });
        Do([this] { Mark = WorldTime(); });
        Wait(.5f);
        Expect(TEXT("the world clock stops while paused"), [this] { return WorldTime() == Mark; }, .1f);
        Tap(EKeys::Escape);
        Expect(TEXT("Escape resumes from the pause page"), [this]
        {
            return Sys().Page == ERangePage::Cockpit && !Range.GetWorld()->IsPaused() && WorldTime() > Mark;
        });
    }

    void OpticsAndPower()
    {
        Tap(EKeys::H);
        Expect(TEXT("H switches to thermal vision"), [this] { return Sys().Optic == ERangeOptic::Thermal; });
        Tap(EKeys::N);
        Expect(TEXT("N switches straight from thermal to night vision"), [this] { return Sys().Optic == ERangeOptic::Night; });
        Tap(EKeys::N);
        Expect(TEXT("N returns to daylight optics"), [this] { return Sys().Optic == ERangeOptic::Day; });

        Expect(TEXT("the base optic projects its configured vertical field"), [this] { return CheckCockpitOptic(Controller, Pilot, 1.f, false); });
        Tap(EKeys::RightBracket);
        Expect(TEXT("] zooms in one step"), [this] { return CheckCockpitOptic(Controller, Pilot, 1.5f, false); });
        Tap(EKeys::RightBracket);
        Expect(TEXT("] zooms in a second step"), [this] { return CheckCockpitOptic(Controller, Pilot, 2.f, false); });
        Tap(EKeys::LeftBracket);
        Expect(TEXT("[ zooms back out one step"), [this] { return Pilot.GetZoom() > 1.01f && Pilot.GetZoom() < 1.9f; });
        Tap(EKeys::Zero);
        Expect(TEXT("0 resets the zoom"), [this]
        {
            return CheckCockpitOptic(Controller, Pilot, 1.f, false);
        });
        Tap(EKeys::Seven);
        Expect(TEXT("7 jumps to the first zoom step"), [this] { return Pilot.GetZoom() == 1.5f; });
        Tap(EKeys::Eight);
        Expect(TEXT("8 jumps to the second zoom step"), [this] { return Pilot.GetZoom() == 2.f; });
        Tap(EKeys::Zero);
        Tap(EKeys::Nine);
        Expect(TEXT("9 jumps to maximum zoom"), [this] { return Pilot.GetZoom() == 2.f; });
        Tap(EKeys::Zero);
        Expect(TEXT("0 resets before the toggled zooms"), [this] { return Pilot.GetZoom() == 1.f; });
        Shifted([this] { Tap(EKeys::Seven); });
        Expect(TEXT("Shift+7 toggles the first zoom step on"), [this] { return Pilot.GetZoom() == 1.5f; });
        Shifted([this] { Tap(EKeys::Seven); });
        Expect(TEXT("Shift+7 toggles it off rather than reselecting it"), [this] { return Pilot.GetZoom() == 1.f; });
        Shifted([this] { Tap(EKeys::Eight); });
        Expect(TEXT("Shift+8 toggles the second step on"), [this] { return Pilot.GetZoom() == 2.f; });
        Shifted([this] { Tap(EKeys::Nine); });
        Expect(TEXT("Shift+9 toggles maximum zoom off"), [this] { return Pilot.GetZoom() == 1.f; });

        Tap(EKeys::F3);
        Expect(TEXT("F3 swings to the chase camera"), [this] { return Sys().bThirdPerson && CameraFromEye() > 1000.; });
        Tap(EKeys::F3);
        Expect(TEXT("F3 returns to the cockpit eye"), [this] { return !Sys().bThirdPerson && CameraFromEye() < 50.; });

        const auto ToggleTimedPower = [this]
        {
            Do([this]
            {
                Mark = WorldTime();
                Number = Sys().PowerSecondsLeft;
                Input(EKeys::P, IE_Pressed, 1.f);
                Input(EKeys::P, IE_Released, 0.f);
            });
        };
        const auto AtIgnitionTime = [this]
        {
            return FMath::Abs(WorldTime() - Mark - 1.34) <= .05 + 2. * Range.GetWorld()->GetDeltaSeconds();
        };
        ToggleTimedPower();
        Expect(TEXT("P starts winding down and immediately locks out weapons and sensors"), [this]
        {
            return Sys().Power == ERangePower::Stopping && Sys().PowerSecondsLeft > 0.f &&
                !Pilot.CanOperateWeapons() && !Pilot.CanUseSensors();
        });
        Tap(EKeys::One);
        Tap(EKeys::Add);
        Expect(TEXT("a winding-down reactor holds fire and throttle"), [this]
        {
            return !AnyStarted() && Pilot.GetThrottle() == 0.f && Notice(TEXT("Reactor offline"));
        }, .1f);
        ExpectMotion(TEXT("manual shutdown reaches offline in 1.34 seconds"), [this, AtIgnitionTime]
        {
            return Sys().Power == ERangePower::Offline && Sys().PowerSecondsLeft == 0.f && AtIgnitionTime();
        }, 2.f);
        ToggleTimedPower();
        ExpectMotion(TEXT("partway through startup the pilot still cannot fire"), [this]
        {
            return Sys().Power == ERangePower::Starting && Sys().PowerSecondsLeft < .9f && !Pilot.CanOperateWeapons();
        }, 1.2f);
        ToggleTimedPower();
        ExpectMotion(TEXT("P reverses the elapsed portion of startup"), [this]
        {
            const double RemainingAtToggle = Sys().PowerSecondsLeft + WorldTime() - Mark;
            return Sys().Power == ERangePower::Stopping &&
                FMath::Abs(RemainingAtToggle - (1.34 - Number)) <= .05 + 2. * Range.GetWorld()->GetDeltaSeconds();
        });
        ExpectMotion(TEXT("cancelled startup settles offline"), [this] { return Sys().Power == ERangePower::Offline; }, 1.5f);
        ToggleTimedPower();
        ExpectMotion(TEXT("manual startup restores the controls in 1.34 seconds"), [this, AtIgnitionTime]
        {
            return Sys().Power == ERangePower::Online && Pilot.CanOperateWeapons() && AtIgnitionTime();
        }, 2.f);
        Tap(EKeys::Add);
        Tap(EKeys::Add);
        Expect(TEXT("numpad + steps the throttle up in tenths"), [this] { return FMath::IsNearlyEqual(Pilot.GetThrottle(), .2f, .001f); });
        Tap(EKeys::Subtract);
        Expect(TEXT("numpad - steps the throttle down"), [this] { return FMath::IsNearlyEqual(Pilot.GetThrottle(), .1f, .001f); });
        Tap(EKeys::Decimal);
        Expect(TEXT("numpad . mirrors the throttle into reverse"), [this] { return FMath::IsNearlyEqual(Pilot.GetThrottle(), -.1f, .001f); });
        Tap(EKeys::X);
        Expect(TEXT("X zeroes the throttle and stops"), [this] { return Pilot.GetThrottle() == 0.f && FMath::IsNearlyZero(Pilot.GetSpeed()); }, 3.f);
        Do([this] { Number = Pilot.UsesThrottleDecay() ? 1.f : 0.f; });
        Tap(EKeys::Multiply);
        Expect(TEXT("numpad * toggles throttle decay"), [this] { return Pilot.UsesThrottleDecay() != (Number > .5f); });
        Tap(EKeys::Multiply);
        Expect(TEXT("numpad * restores the decay preference"), [this] { return Pilot.UsesThrottleDecay() == (Number > .5f); });
        Tap(EKeys::Period);
        Expect(TEXT(". switches the cockpit lamp on"), [this] { return Sys().bLamp; });
        Tap(EKeys::Period);
        Expect(TEXT(". switches the cockpit lamp off"), [this] { return !Sys().bLamp; });
        Tap(EKeys::Apostrophe);
        Expect(TEXT("' stows the cockpit item"), [this] { return !Sys().bItem; });
        Tap(EKeys::Apostrophe);
        Expect(TEXT("' shows the cockpit item"), [this] { return Sys().bItem; });
        Tap(EKeys::O);
        Expect(TEXT("O arms the heat override"), [this] { return Pilot.IsOverridingHeat() && Notice(TEXT("override armed")); });
        Tap(EKeys::O);
        Expect(TEXT("O restores heat protection"), [this] { return !Pilot.IsOverridingHeat(); });
    }

    void WeaponGroups()
    {
        Tap(EKeys::F6);
        Expect(TEXT("F6 rearms with factory groups and the cursor home"), [this]
        {
            return !AnyStarted() && Arms().Groups.Members == TimberWolf::FGroupSetup::Factory().Members &&
                Pilot.GetGroupCursorMount() == 0 && Pilot.GetGroupCursorGroup() == 1;
        });
        Tap(EKeys::Left);
        Expect(TEXT("Left wraps the cursor to group 6"), [this] { return Pilot.GetGroupCursorGroup() == 6; });
        Tap(EKeys::RightControl);
        Expect(TEXT("Right Ctrl assigns the left ER large to group 6"), [this] { return Arms().Groups.Has(0, 6); });
        Repeat(EKeys::Up, 2);
        Expect(TEXT("Up wraps the cursor to the left launcher"), [this] { return Pilot.GetGroupCursorMount() == 7; });
        Tap(EKeys::RightControl);
        Expect(TEXT("group 6 holds a laser and a launcher"), [this]
        {
            const auto Status = Pilot.GetWeaponGroupStatus(6);
            return Arms().Groups.Has(7, 6) && Status.Installed == 2 && FCString::Strcmp(Status.Name, TEXT("MIXED")) == 0;
        });
        Tap(EKeys::Six);
        Expect(TEXT("6 fires exactly its two edited members"), [this]
        {
            return Started(0) && Started(7) && !Started(1) && !Started(8) && Arms().Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo - 20;
        }, .3f);

        Tap(EKeys::F6);
        Expect(TEXT("group edits survive the F6 rearm"), [this]
        {
            return Arms().Groups.Has(0, 6) && Arms().Groups.Has(7, 6) && !AnyStarted() && Arms().Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo;
        });
        Tap(EKeys::BackSpace);
        Expect(TEXT("Backspace chains the cursor group"), [this] { return Arms().Groups.IsChained(6); });
        Press(EKeys::Six);
        Wait(.25f);
        Expect(TEXT("a held chain fires one link"), [this] { return Started(0) && !Started(7); }, .1f);
        Expect(TEXT("the next link follows the chain delay"), [this] { return Started(7); }, .6f);
        Lift(EKeys::Six);

        Tap(EKeys::F6);
        Do([this] { Number = static_cast<float>(Arms().Heat); });
        Tap(EKeys::Backslash);
        Expect(TEXT("Backslash alpha-strikes every mount once"), [this]
        {
            return AllStarted() && Arms().RemainingAmmo(Armory::EAmmo::MachineGun) == TimberWolf::StockMGAmmo - 2 &&
                Arms().Ammo(TimberWolf::EWeapon::LRM20) == TimberWolf::StockLRMAmmo - 40 && Arms().Heat > Number && Arms().Heat < Number + 20.;
        }, .3f);
        Expect(TEXT("beam burn and the streamed pairs deliver the rest of the alpha heat"), [this]
        {
            return Arms().Heat > Number + 30.;
        }, 1.3f);
        Tap(EKeys::F6);
        Tap(EKeys::Slash);
        Expect(TEXT("Slash fires the cursor group, here one chained link"), [this] { return Started(0) && !Started(7); }, .3f);

        Tap(EKeys::BackSpace);
        Tap(EKeys::RightControl);
        Repeat(EKeys::Down, 2);
        Tap(EKeys::RightControl);
        Tap(EKeys::Right);
        Tap(EKeys::F6);
        Expect(TEXT("unassigning and unchaining by key restores the factory groups"), [this]
        {
            return Arms().Groups.Members == TimberWolf::FGroupSetup::Factory().Members && Arms().Groups.Chained == 0 &&
                Pilot.GetGroupCursorMount() == 0 && Pilot.GetGroupCursorGroup() == 1 && !AnyStarted();
        });
    }

    // Repeat alphas, each after the whole arsenal has recycled, until heat passes capacity under override.
    void HeatOverride()
    {
        Tap(EKeys::F6);
        Do([this] { Number = HullStructure(); });
        Tap(EKeys::O);
        Expect(TEXT("O arms the override for the heat drill"), [this] { return Pilot.IsOverridingHeat(); });
        Expect(TEXT("recycled alpha strikes climb past heat capacity under override"), [this]
        {
            if (Pilot.GetHeatFraction() > 1.f) return true;
            if (!AnyStarted() && Pilot.CanOperateWeapons())
            {
                Input(EKeys::Backslash, IE_Pressed, 1.f);
                Input(EKeys::Backslash, IE_Released, 0.f);
            }
            return false;
        }, 20.f);
        Expect(TEXT("the override keeps the reactor online above capacity"), [this]
        {
            return Pilot.GetHeatFraction() > 1.f && !Pilot.IsHeatShutdown() && Pilot.CanOperateWeapons();
        }, .2f);
        Expect(TEXT("overheating under override burns hull structure"), [this] { return HullStructure() < Number; }, 2.f);
        Tap(EKeys::O);
        Expect(TEXT("disarming the override above capacity latches shutdown"), [this]
        {
            return !Pilot.IsOverridingHeat() && Pilot.IsHeatShutdown() && !Pilot.CanOperateWeapons();
        }, .5f);
        Do([this] { Number = HullStructure(); });
        Wait(.4f);
        Expect(TEXT("the hull stops burning once the override is off"), [this] { return HullStructure() == Number; }, .1f);
        Tap(EKeys::F6);
        Expect(TEXT("F6 cools, restarts and repairs the chassis"), [this]
        {
            return !Pilot.IsHeatShutdown() && Pilot.GetHeatFraction() == 0.f && !Pilot.IsOverridingHeat() &&
                HullStructure() == HullMax() && Pilot.CanOperateWeapons();
        });
    }

    void ObserverAndRespawn()
    {
        Tap(EKeys::F5);
        Expect(TEXT("F5 detaches the observer camera"), [this]
        {
            return Sys().bSpectator && !Pilot.CanOperateWeapons() && CameraFromEye() > 500.;
        });
        Do([this] { Spot = Camera(); });
        Tap(EKeys::One);
        Press(EKeys::W);
        Wait(.4f);
        Lift(EKeys::W);
        Expect(TEXT("W flies the observer while fire keys stay inert"), [this]
        {
            return FVector::Dist(Camera(), Spot) > 300. && !AnyStarted();
        });
        Do([this] { Spot = Camera(); });
        Press(EKeys::R);
        Wait(.3f);
        Lift(EKeys::R);
        Expect(TEXT("R lifts the observer instead of targeting"), [this]
        {
            return Camera().Z > Spot.Z + 300. && !Pilot.HasSelectedTarget();
        });
        Tap(EKeys::P);
        Expect(TEXT("P frees the observer cursor instead of the reactor"), [this]
        {
            return Controller.bShowMouseCursor && Sys().Power == ERangePower::Online;
        });
        Tap(EKeys::P);
        Expect(TEXT("P captures the observer cursor again"), [this] { return !Controller.bShowMouseCursor; });
        Do([this] { Spot = Camera(); });
        Press(EKeys::F);
        Wait(.3f);
        Lift(EKeys::F);
        Expect(TEXT("F lowers the observer instead of aligning legs"), [this] { return Camera().Z < Spot.Z - 300.; });
        Do([this] { Spot = Camera(); });
        Press(EKeys::LeftShift);
        Press(EKeys::W);
        Wait(.3f);
        Lift(EKeys::W);
        Lift(EKeys::LeftShift);
        Expect(TEXT("Left Shift boosts observer flight well past cruise speed"), [this] { return FVector::Dist(Camera(), Spot) > 2000.; });
        Tap(EKeys::F7);
        Expect(TEXT("F7 hides the observer HUD"), [this] { return !Sys().bSpectatorHud; });
        Tap(EKeys::F7);
        Expect(TEXT("F7 shows the observer HUD"), [this] { return Sys().bSpectatorHud; });
        Do([this] { Spot = Camera(); });
        Tap(EKeys::C);
        Expect(TEXT("C leaves the observer at its free-flight position"), [this] { return !Sys().bOrbit && Camera().Equals(Spot, 1.); });
        for (const auto& Mapping : Controller.PlayerInput->GetKeysForAction(TEXT("SpectateOrbit")))
        {
            if (Mapping.Key == EKeys::C || Mapping.bShift || Mapping.bCtrl || Mapping.bAlt || Mapping.bCmd) continue;
            Tap(Mapping.Key);
            Expect(TEXT("the configured orbit key engages target orbit"), [this] { return Sys().bOrbit; });
            Tap(Mapping.Key);
            Expect(TEXT("the configured orbit key restores free flight"), [this] { return !Sys().bOrbit; });
            break;
        }
        Tap(EKeys::F5);
        Expect(TEXT("F5 returns to the cockpit"), [this] { return !Sys().bSpectator && CameraFromEye() < 50. && Pilot.CanOperateWeapons(); });

        Tap(EKeys::K);
        Expect(TEXT("K ejects the pilot into the observer"), [this] { return Sys().Power == ERangePower::Ejected && Sys().bSpectator; });
        Do([this] { Spot = Camera(); });
        Tap(EKeys::C);
        Expect(TEXT("C leaves the ejected camera at its free-flight position"), [this] { return !Sys().bOrbit && Camera().Equals(Spot, 1.); });
        Tap(EKeys::F5);
        Expect(TEXT("an ejected pilot cannot climb back in with F5"), [this]
        {
            return Sys().bSpectator && Notice(TEXT("ejected"));
        });
        Tap(EKeys::F6);
        Expect(TEXT("F6 redeploys a powered pilot in the cockpit"), [this]
        {
            return Sys().Power == ERangePower::Online && !Sys().bSpectator && CameraFromEye() < 50. && Pilot.CanOperateWeapons();
        });
        ExpectMotion(TEXT("mouse aim turns the redeployed torso away from center"), [this]
        {
            if (FMath::Abs(Pilot.GetTorsoYaw()) > 5.f) return true;
            Input(EKeys::MouseX, IE_Axis, 40.f);
            return false;
        }, 2.f);
        Tap(EKeys::C);
        ExpectMotion(TEXT("C recenters the redeployed torso"), [this] { return FMath::Abs(Pilot.GetTorsoYaw()) < 1.f; }, 3.f);
    }

    // Both hostiles are on the scope from the firing point; = and - cycle them, comma clears.
    void Contacts()
    {
        ARangeWalker* const Lane = Range.GetRangeTarget();
        ARangeWalker* const Flank = Range.GetFlankTarget();
        Tap(EKeys::Comma);
        Expect(TEXT("comma clears any contact"), [this] { return !Pilot.GetSelectedContact() && !Pilot.HasSelectedTarget(); });
        auto LaneStart = MakeShared<FVector>();
        auto FlankStart = MakeShared<FVector>();
        ExpectMotion(TEXT("the sight levels for the contact drill"), [this]
        {
            const auto Aim = Pilot.GetWeaponAimDirection().Rotation();
            return SteerSight(FRotator(0., Aim.Yaw, 0.), !Pilot.IsArmLocked()) < .25;
        }, 3.f);
        Do([this, Lane, Flank, LaneStart, FlankStart]
        {
            *LaneStart = Lane->GetActorLocation();
            *FlankStart = Flank->GetActorLocation();
            const FVector Eye = Pilot.GetSightOrigin();
            const FVector Forward = Pilot.GetWeaponAimDirection().GetSafeNormal2D();
            const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
            Lane->SetActorLocation(Eye + Forward * 6500. + FVector(0., 0., 2300.));
            Flank->SetActorLocation(Eye + Forward * 8500. + Right * 3100. + FVector(0., 0., 2400.));
        });
        Expect(TEXT("both hostiles are sensor contacts within the forward arc"), [this, Lane, Flank]
        {
            return Lane && Flank && Lane != Flank && Pilot.IsSensorContact(Lane) && Pilot.IsSensorContact(Flank);
        });
        Tap(EKeys::Equals);
        Expect(TEXT("= selects the lane dummy first"), [this, Lane] { return Pilot.GetSelectedContact() == Lane; });
        Tap(EKeys::Equals);
        Expect(TEXT("= steps to the flank hostile and starts its own scan"), [this, Flank]
        {
            return Pilot.GetSelectedContact() == Flank && Pilot.GetTargetScanFraction() < .1;
        });
        Tap(EKeys::Equals);
        Expect(TEXT("= wraps back to the lane dummy"), [this, Lane] { return Pilot.GetSelectedContact() == Lane; });
        Tap(EKeys::Hyphen);
        Expect(TEXT("- steps back to the flank hostile"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; });
        Tap(EKeys::Hyphen);
        Expect(TEXT("- wraps back to the lane dummy"), [this, Lane] { return Pilot.GetSelectedContact() == Lane; });
        Tap(EKeys::Comma);
        Expect(TEXT("comma clears the contact and its lock"), [this]
        {
            return !Pilot.GetSelectedContact() && !Pilot.HasSelectedTarget() && Pilot.GetMissileLockFraction() == 0.f;
        });
        Tap(EKeys::Hyphen);
        Expect(TEXT("- with nothing selected picks the last hostile"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; });
        Tap(EKeys::Comma);
        Expect(TEXT("comma clears the flank contact and its scan"), [this]
        {
            return !Pilot.GetSelectedContact() && Pilot.GetTargetScanFraction() == 0.;
        });

        // Keep the measuring line above terrain and between the missile lock and direct sensor cones.
        for (const double Duration : {4.5, 7.})
        {
            if (Duration == 7.)
            {
                // This measures a fresh long-range scan on the same dummy after its previous scan has drained.
                Do([this] { Mark = WorldTime(); });
                ExpectMotion(TEXT("the medium-range observation ages out before the fresh seven-second scan"),
                    [this] { return !Pilot.HasSelectedTarget() && WorldTime() - Mark >= 4.6; }, 5.f);
            }
            Do([this,Duration]
            {
                const double RangeCm = Duration == 4.5 ? 40000. : 60000.;
                const FVector Forward = Pilot.GetWeaponAimDirection().GetSafeNormal2D();
                Target.SetActorLocation(Pilot.GetSightOrigin() + Forward * RangeCm + FVector(0., 0., RangeCm * .8));
                Number = -1.f;
                Mark = WorldTime();
                Input(EKeys::Equals, IE_Pressed, 1.f);
                Input(EKeys::Equals, IE_Released, 0.f);
            });
            ExpectMotion(TEXT("sensor-only target information accumulates at the measured range"), [this,Duration]
            {
                const double Age = WorldTime()-Mark;
                return Age >= .4 && Age <= .6 && Pilot.GetSelectedContact() == &Target &&
                    FMath::Abs(Pilot.GetTargetScanFraction()*Duration - Age) <= .05 && Pilot.GetMissileLockFraction() == 0.f;
            });
            ExpectMotion(TEXT("the medium or long range paper doll unlocks at its classic scan time"), [this,Duration]
            {
                if (Pilot.GetTargetScanFraction() < 1.) return false;
                if (Number < 0.f) Number = WorldTime()-Mark;
                return FMath::Abs(Number-Duration) <= .06 && Pilot.GetMissileLockFraction() == 0.f;
            }, Duration+.2);
            Tap(EKeys::Comma);
        }
        Do([Lane, Flank, LaneStart, FlankStart]
        {
            Lane->SetActorLocation(*LaneStart);
            Flank->SetActorLocation(*FlankStart);
        });
    }

    // An 8 m plate across the sensor ray, 30 m out: cover between the sights and the dummy's hull.
    void RaiseLockCover()
    {
        const FVector Eye = Pilot.GetSightOrigin();
        const FVector Toward = (Target.GetRegionCenter(ERegion::Hull) - Eye).GetSafeNormal();
        LockCover = NewObject<UBoxComponent>(&Range);
        LockCover->SetBoxExtent(FVector(50., 400., 400.));
        LockCover->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        LockCover->SetCollisionResponseToAllChannels(ECR_Ignore);
        LockCover->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        LockCover->SetWorldLocationAndRotation(Eye + Toward * 3000., Toward.Rotation());
        LockCover->RegisterComponent();
        Mark = WorldTime();
        Count = 0;
        Spot = Target.GetActorLocation();
    }

    void DropLockCover()
    {
        if (LockCover) LockCover->DestroyComponent();
        LockCover = nullptr;
    }

    // True once the lock has stayed complete behind the cover for this long, held on the place the dummy stood
    // when the cover went up. Any frame that shows otherwise is counted, and the check then runs out its time
    // and fails.
    bool LockHeldBehindCover(double Seconds)
    {
        if (Pilot.IsSensorContact() || !Pilot.HasSelectedTarget() ||
            Pilot.GetMissileLockFraction() < 1.f || !Pilot.IsMissileLockHeld() ||
            !Pilot.GetHeldLockPosition().Equals(Spot, 1.)) ++Count;
        return !Count && WorldTime() - Mark >= Seconds;
    }

    // Runs with the dummy selected and fully locked across 300 m of open ground, and leaves it that way.
    void LockThroughCover()
    {
        Do([this] { RaiseLockCover(); });
        ExpectMotion(TEXT("a complete lock holds through one second of cover"), [this] { return LockHeldBehindCover(1.); }, 1.5f);
        Do([this] { DropLockCover(); });
        Expect(TEXT("the lock is live and still complete when the cover clears"), [this]
        {
            return Pilot.IsSensorContact() && Pilot.GetMissileLockFraction() >= 1.f && !Pilot.IsMissileLockHeld();
        }, .1f);
        Wait(.2f);
        // With the second already spent behind cover this passes 2 s. Only a decay the open sight wound
        // back up lasts through it. The dummy sidesteps 3 m once hidden, which the held lock must not follow.
        Do([this]
        {
            RaiseLockCover();
            const FVector Toward = Spot - Pilot.GetActorLocation();
            Target.SetActorLocation(Spot + FVector(-Toward.Y, Toward.X, 0.).GetSafeNormal() * 300.);
        });
        Capture(TEXT("Controls-LockHeld.png"));
        ExpectMotion(TEXT("restored sight renews the decay, and the held lock stays where the dummy was last seen"),
            [this] { return LockHeldBehindCover(1.4); }, 1.9f);
        ExpectMotion(TEXT("the held lock expires behind lasting cover"), [this]
        {
            Number = static_cast<float>(WorldTime() - Mark);
            return Pilot.GetMissileLockFraction() == 0.f && !Pilot.IsMissileLockHeld();
        }, 1.2f);
        Expect(TEXT("the completed lock lasts two seconds behind cover"), [this] { return Number > 1.9f && Number < 2.35f; }, .1f);
        Do([this] { Count = 0; });
        ExpectMotion(TEXT("no lock builds through cover while target decay holds the dummy, and the target is lost when the decay runs out"), [this]
        {
            // The seeker's two seconds are over. Target decay keeps the selection, without a lock, until its own time is up.
            const double Age = WorldTime() - Mark;
            if (Pilot.IsSensorContact() || Pilot.GetMissileLockFraction() > 0.f ||
                (Age < RangeSensors::TargetDecaySeconds - .1 && !Pilot.HasSelectedTarget()) ||
                (Age > RangeSensors::TargetDecaySeconds + .3 && Pilot.HasSelectedTarget())) ++Count;
            return !Count && Age >= RangeSensors::TargetDecaySeconds + .5;
        }, static_cast<float>(RangeSensors::TargetDecaySeconds));
        Do([this]
        {
            Target.SetActorLocation(Spot);
            DropLockCover();
        });
        Tap(EKeys::R);
        Expect(TEXT("R acquires the dummy again in the open"), [this] { return Pilot.GetSelectedContact() == &Target; });
        Expect(TEXT("open ground lets the lock build again"), [this]
        {
            return Pilot.GetMissileLockFraction() >= 1.f && !Pilot.IsMissileLockHeld();
        }, 2.5f);
    }

    // Runs with the counter holding off the drill jammer and the dummy fully locked, and leaves it that way.
    void JamThroughCover()
    {
        Do([this] { RaiseLockCover(); });
        ExpectMotion(TEXT("the countered lock holds behind cover"), [this] { return LockHeldBehindCover(.3); }, .8f);
        Tap(EKeys::J);
        Expect(TEXT("jamming clears a lock held behind cover at once"), [this]
        {
            return !Sys().bCounter && Pilot.GetMissileLockFraction() == 0.f;
        }, .25f);
        Do([this] { DropLockCover(); });
        Tap(EKeys::J);
        Expect(TEXT("the counter returns and the lock builds in the open"), [this]
        {
            return Sys().bCounter && Pilot.GetMissileLockFraction() >= 1.f;
        }, 2.5f);
    }

    void SensorsAndFixture()
    {
        ARangeWalker* const Lane = Range.GetRangeTarget();
        ARangeWalker* const Flank = Range.GetFlankTarget();
        Tap(EKeys::F2);
        Expect(TEXT("F2 moves the dummy to the 300 m lane"), [this]
        {
            return FVector::Dist2D(Pilot.GetActorLocation(), Target.GetActorLocation()) > 25000.;
        });
        Expect(TEXT("A and D swing the legs onto the dummy"), [this] { return SteerToward(); }, 8.f);
        Do([this] { if (SteerKey.IsValid()) Input(SteerKey, IE_Released, 0.f); SteerKey = FKey(); });
        Tap(EKeys::C);
        Expect(TEXT("C centres the torso over the legs"), [this] { return FMath::Abs(Pilot.GetTorsoYaw()) < 1.f; }, 3.f);
        Expect(TEXT("the mouse levels the sight on the dummy"), [this] { return LevelSight(); }, 3.f);
        Expect(TEXT("stock sensors hold contact at 300 m"), [this] { return Pilot.IsSensorContact(); });
        Tap(EKeys::R);
        Expect(TEXT("R selects the far dummy on the starter fit"), [this, Lane] { return Pilot.GetSelectedContact() == Lane; });
        Expect(TEXT("the stock lock completes"), [this] { return Pilot.GetMissileLockFraction() >= 1.f; }, 2.5f);
        LockThroughCover();
        Tap(EKeys::Comma);
        Expect(TEXT("comma clears the selection"), [this] { return !Pilot.HasSelectedTarget(); });

        Tap(EKeys::F10);
        Expect(TEXT("F10 fits the equipment drill with full stores"), [this]
        {
            const auto& S = Sys();
            return S.bRig && Notice(TEXT("Equipment drill fitted")) && S.AMSAmmo == 48 && S.bAMS && S.Fuel == 1.f &&
                S.Charges[0] == 1 && S.Charges[1] == 1 && S.Charges[2] == 1 && S.Charges[3] == 1 && S.Charges[4] == 0;
        });
        Tap(EKeys::H);
        Expect(TEXT("H turns thermal vision on the dummy"), [this] { return Sys().Optic == ERangeOptic::Thermal; });
        Wait(.5f);
        Capture(TEXT("Controls-Thermal.png"));
        Tap(EKeys::N);
        Expect(TEXT("N turns night vision on the dummy"), [this] { return Sys().Optic == ERangeOptic::Night; });
        Wait(.5f);
        Capture(TEXT("Controls-Night.png"));
        Tap(EKeys::N);
        Expect(TEXT("N returns the sight to daylight"), [this] { return Sys().Optic == ERangeOptic::Day; });
        auto NearLane = MakeShared<FVector>();
        Do([this, NearLane]
        {
            *NearLane = Target.GetActorLocation();
            const FVector ToLane = (*NearLane - Pilot.GetActorLocation()).GetSafeNormal2D();
            FVector Point = Pilot.GetActorLocation() + ToLane * 64000.;
            // The 640 m station can lie beyond a ridge. Find the first clear sight line for this map.
            for (int32 Step = 0; Step <= 19; ++Step)
            {
                Point.Z = NearLane->Z + Step * 1600.;
                Target.SetActorLocation(Point);
                if (Range.TraceRange(Pilot.GetSightOrigin(), Target.GetRegionCenter(ERegion::Hull), &Pilot).HasClearSightTo(&Target)) break;
            }
        });
        ExpectMotion(TEXT("the sight tracks the clear 640 m station"), [this] { return LevelSight(); }, 4.f);
        Expect(TEXT("the drill jammer hides the dummy at 640 m beyond its 560 m reach"), [this] { return !Pilot.IsSensorContact(); });
        Tap(EKeys::R);
        Wait(.2f);
        Expect(TEXT("R skips the jammed lane and selects the detected flank"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; }, .2f);
        Expect(TEXT("the jammer leaves only the nearer flank hostile on the scope"), [this, Flank]
        {
            return Pilot.IsSensorContact(Flank) && !Pilot.IsSensorContact();
        });
        Tap(EKeys::Equals);
        Expect(TEXT("= cycles to the only unjammed contact"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; });
        Tap(EKeys::Equals);
        Expect(TEXT("= stays on a single contact"), [this, Flank] { return Pilot.GetSelectedContact() == Flank; });
        Tap(EKeys::Comma);
        Expect(TEXT("comma clears the flank contact under jamming"), [this] { return !Pilot.GetSelectedContact(); });
        Tap(EKeys::J);
        Expect(TEXT("J counters the jammer and restores contact"), [this] { return Sys().bCounter && Pilot.IsSensorContact(); });
        Tap(EKeys::R);
        Expect(TEXT("R selects the lane dummy with the counter running"), [this, Lane] { return Pilot.GetSelectedContact() == Lane; });
        Expect(TEXT("the countered lock completes"), [this] { return Pilot.GetMissileLockFraction() >= 1.f; }, 2.5f);
        JamThroughCover();
        Tap(EKeys::M);
        Expect(TEXT("M trades the counter for stealth armour"), [this] { return Sys().bStealth && !Sys().bCounter; });
        Expect(TEXT("dropping the counter breaks the lock"), [this] { return Pilot.GetMissileLockFraction() == 0.f; }, .5f);
        Tap(EKeys::M);
        Expect(TEXT("M switches stealth off"), [this] { return !Sys().bStealth; });
        Tap(EKeys::Comma);
        Expect(TEXT("comma clears the jammed selection"), [this] { return !Pilot.HasSelectedTarget(); });
        Do([this, NearLane] { Target.SetActorLocation(*NearLane); });
        ExpectMotion(TEXT("the sight returns to the near station"), [this] { return LevelSight(); }, 4.f);
        Tap(EKeys::Tilde);
        Expect(TEXT("~ inhibits AMS"), [this] { return !Sys().bAMS; });
        Tap(EKeys::Tilde);
        Expect(TEXT("~ re-arms AMS"), [this] { return Sys().bAMS; });

        Tap(EKeys::V);
        Expect(TEXT("V opens the fitted advanced optic"), [this]
        {
            return Sys().bAdvancedZoom && Pilot.HasOpticsMaterial() && CheckScopeOptic(Controller, Pilot, false);
        });
        Wait(.5f);
        Capture(TEXT("Controls-Scope.png"));
        Tap(EKeys::F3);
        Expect(TEXT("the chase camera closes the advanced optic"), [this] { return Sys().bThirdPerson && !Sys().bAdvancedZoom; });
        Tap(EKeys::V);
        Expect(TEXT("V refuses the advanced optic outside the cockpit"), [this]
        {
            return !Sys().bAdvancedZoom && Notice(TEXT("requires cockpit view"));
        });
        Tap(EKeys::F3);
        Expect(TEXT("F3 returns to the cockpit eye"), [this] { return !Sys().bThirdPerson && CameraFromEye() < 50.; });

        Do([this] { Spot = Pilot.GetActorLocation(); });
        Press(EKeys::SpaceBar);
        Expect(TEXT("held Space lifts on jump jets and burns fuel"), [this]
        {
            return Sys().bJets && Sys().Fuel < 1.f && Pilot.GetActorLocation().Z > Spot.Z + 20.;
        }, 1.5f);
        Lift(EKeys::SpaceBar);
        Expect(TEXT("releasing Space cuts the jets"), [this] { return !Sys().bJets; });
        Expect(TEXT("the chassis settles back onto the ground"), [this]
        {
            return FMath::Abs(Pilot.GetActorLocation().Z - Spot.Z) < 3. && FMath::IsNearlyZero(Sys().VerticalSpeed);
        }, 6.f);
        Press(EKeys::LeftAlt);
        Press(EKeys::W);
        Expect(TEXT("held Left Alt engages MASC and builds stress"), [this] { return Sys().bMasc && Sys().Stress > 0.f; }, 2.f);
        Lift(EKeys::W);
        Lift(EKeys::LeftAlt);
        Expect(TEXT("releasing Left Alt disengages MASC"), [this] { return !Sys().bMasc; });
        Tap(EKeys::X);
        Expect(TEXT("X brings the chassis to rest"), [this] { return FMath::IsNearlyZero(Pilot.GetSpeed()); }, 4.f);

        // The coolant exercise needs a full salvo. Keep its beams and unguided missiles
        // clear of the live contact reserved for the UAV and delayed-strike exercises.
        ExpectMotion(TEXT("the pilot pitches above the lane for the heat-generating salvo"), [this]
        {
            if (Pilot.GetSightDirection().Z > .25) return true;
            Input(EKeys::MouseY, IE_Axis, 70.f);
            return false;
        }, 2.f);
        Tap(EKeys::Backslash);
        ExpectMotion(TEXT("the completed salvo supplies heat for the cool shot"), [this]
        {
            for (const auto& Cycle : Arms().Cycles)
                if (Cycle.BurnLeft > 0. || Cycle.MissilesLeft > 0) return false;
            return Pilot.GetHeatFraction() > .55f;
        }, 2.f);
        ExpectMotion(TEXT("pilot sights converge on the live dummy for strike designation"), [this]
        {
            return LevelSight() && Hand.IsSettled(.07) && Pilot.GetAimContact(Range,false).Walker == &Target;
        }, 3.f);
        const auto BeforeStrikes = MakeShared<double>();
        Do([this,BeforeStrikes]
        {
            Number = static_cast<float>(Arms().Heat);
            Mark = WorldTime();
            *BeforeStrikes = SectionHealth(Target);
        });
        const FKey Slots[] = {EKeys::Insert, EKeys::Home, EKeys::PageUp, EKeys::Delete};
        for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(Slots); ++Slot)
        {
            Tap(Slots[Slot]);
            Steps.Add({FString::Printf(TEXT("consumable slot %d spends its single charge"), Slot + 1), nullptr,
                [this, Slot] { return Sys().Charges[Slot] == 0; }, 1.f, true});
        }
        Expect(TEXT("Home starts a sixty-second UAV deployment"), [this] { return Sys().UavLeft > 59.f && Sys().UavLeft <= 60.f; });
        // Sample as soon as a second of coolant has been delivered, before impact at 2 s.
        ExpectMotion(TEXT("coolant removes six heat per second in addition to passive cooling"), [this]
        {
            const double Injected = 6. * (3. - Sys().CoolLeft);
            const double Passive = TimberWolf::CoolingPerSecond * (WorldTime() - Mark);
            return Injected > 6. && FMath::Abs(Number - Arms().Heat - Passive - Injected) < .65;
        }, 1.8f);
        ExpectMotion(TEXT("the designated target is intact before the delayed strikes"), [this,BeforeStrikes]
        {
            return WorldTime()-Mark < 2. && SectionHealth(Target) == *BeforeStrikes;
        }, .2f);
        ExpectMotion(TEXT("designated strikes damage the dummy after their delay"), [this,BeforeStrikes]
        {
            return WorldTime()-Mark >= 2. && SectionHealth(Target) < *BeforeStrikes-3.;
        }, 2.2f);
        Tap(EKeys::End);
        Wait(.2f);
        Expect(TEXT("the empty fifth slot stays empty"), [this] { return Sys().Charges[4] == 0; }, .1f);
        Do([this]
        {
            UE_LOG(LogTemp, Display, TEXT("Controls | consumables used: coolant %.1f s, UAV %.1f s"), Sys().CoolLeft, Sys().UavLeft);
        });

        // The strike drill can destroy the simulated attacker. Repair before testing its return fire.
        Tap(EKeys::F6);
        Expect(TEXT("repair provides a live threat and a fresh AMS magazine"), [this]
        {
            return !Target.GetDamageModel().IsMechDestroyed() && Sys().bRig && Sys().AMSAmmo == 48;
        });
        Expect(TEXT("the hostile lock simulator engages the fitted chassis"), [this]
        {
            return Sys().EnemyLock > 0.f || Sys().IncomingTime >= 0.f;
        }, 15.f);
        Expect(TEXT("armed AMS intercepts incoming fire"), [this] { return Sys().Interceptions > 0 && Sys().AMSAmmo < 48; }, 20.f);
        Tap(EKeys::Tilde);
        Expect(TEXT("with AMS inhibited incoming fire lands"), [this] { return !Sys().bAMS && Sys().IncomingHits > 0; }, 25.f);
        Tap(EKeys::Tilde);

        Tap(EKeys::F10);
        Expect(TEXT("F10 restores the canyon loadout"), [this]
        {
            const auto& S = Sys();
            return !S.bRig && Notice(TEXT("Canyon loadout restored")) && S.AMSAmmo == 0 && S.Charges[0] == 0 &&
                S.Power == ERangePower::Online && Pilot.IsSensorContact();
        });
    }

    FVector FootPosition(FName Joint) const
    {
        const auto* Mesh = Pilot.FindComponentByClass<UTimberWolfMeshComponent>();
        return Mesh ? Mesh->GetSocketTransform(Joint, RTS_Component).GetLocation() : FVector::ZeroVector;
    }

    void CanyonTraversal()
    {
        const auto* Arena = Range.GetArena();
        if (!Arena) return;
        const FVector Span = Arena->GetSite(TEXT("DeckWest"));
        const FVector Track = Arena->GetSite(TEXT("DeckEast"));
        const FVector Foot = Arena->GetSite(TEXT("RampFoot"));
        const FVector Crest = Arena->GetSite(TEXT("RampCrest"));
        const FVector Shelf = Arena->GetSite(TEXT("JumpShelf"));
        const FVector Home = Arena->GetSite(TEXT("PilotStart"));
        auto Place = [this](FVector Position, float Heading)
        {
            Pilot.SetActorLocationAndRotation(Position+FVector(0,0,ARangeWalker::StandingHalfHeight()+18.),
                FRotator(0,Heading,0),false,nullptr,ETeleportType::TeleportPhysics);
        };
        auto CheckBridge = [this](FVector Site)
        {
            FHitResult Deck, Wash;
            const FVector Up = FVector::UpVector;
            auto Ray = [&](FHitResult& H, FVector A, FVector B)
            {
                return Range.GetWorld()->LineTraceSingleByChannel(H,A,B,ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(BridgeSurvey),true,&Pilot));
            };
            return Ray(Deck,Site+Up*1400,Site-Up*1200) && Deck.GetComponent()->GetFName()==TEXT("Crossings")
                && Ray(Wash,Deck.ImpactPoint-Up*700,Deck.ImpactPoint-Up*9000)
                && Wash.GetComponent()->GetFName()==TEXT("Bedrock") && Deck.ImpactPoint.Z-Wash.ImpactPoint.Z>800.;
        };
        ExpectMotion(TEXT("the controls run on the saved measurement course"),[this]
        {
            return Range.GetWorld()->GetOutermost()->GetFName() == RangeMaps::ControlCourse();
        });
        ExpectMotion(TEXT("the west bridge station has separate deck and ground collision"),[CheckBridge,Span]{return CheckBridge(Span);});
        ExpectMotion(TEXT("the east bridge station has separate deck and ground collision"),[CheckBridge,Track]{return CheckBridge(Track);});
        Do([this,Place,Span]
        {
            const FVector Approach=Span+FVector(-650,-255,0);
            FHitResult Ground;
            if (Range.GetWorld()->LineTraceSingleByChannel(Ground,Approach-FVector(0,0,900),Approach-FVector(0,0,9500),ECC_Visibility))
                Place(Ground.ImpactPoint,21.4f);
        });
        ExpectMotion(TEXT("the pilot stands under the bridge"),[this,Span]
        {
            return Sys().bGrounded && FMath::Abs(Pilot.GetActorLocation().X-Span.X)<850. && Pilot.GetSightOrigin().Z<Span.Z-800.;
        },2.f);
        Press(EKeys::W);
        ExpectMotion(TEXT("the heavy passes under the deck"),[this,Span]
        {
            return Sys().bGrounded && Pilot.GetActorLocation().X>Span.X+380. && Pilot.GetSightOrigin().Z<Span.Z-800.;
        },3.f);
        Lift(EKeys::W);
        Tap(EKeys::X);
        ExpectMotion(TEXT("the heavy brakes under the deck"),[this]{return FMath::Abs(Pilot.GetSpeed())<1.f;},4.f);
        Do([Place,Foot,Crest]{Place(Foot,(Crest-Foot).Rotation().Yaw);});
        ExpectMotion(TEXT("the capsule settles at the surveyed ramp foot"),[this]{return Sys().bGrounded;},2.f);
        Do([this]{Spot=Pilot.GetActorLocation();});
        Press(EKeys::W);
        Tap(EKeys::F3);
        ExpectMotion(TEXT("the rig swings one foot forward while the other bears weight"), [this]
        {
            const FVector L = FootPosition(TEXT("Foot_L")), R = FootPosition(TEXT("Foot_R"));
            return FMath::Abs(L.X-R.X)>40. && FMath::Abs(L.Z-R.Z)>14. && Sys().bGrounded;
        },2.f);
        Capture(TEXT("Art-TimberWolfWalk.png"));
        Tap(EKeys::F3);
        ExpectMotion(TEXT("a heavy walks up the measured ramp on leg power"),[this]
        {
            return Sys().bGrounded && !Sys().bJets && Pilot.GetActorLocation().Z-Spot.Z>1500. && FVector::Dist2D(Pilot.GetActorLocation(),Spot)>4200.;
        },6.f);
        Do([this]{UE_LOG(LogTemp,Display,TEXT("Canyon | ramp travel %.1f m, climb %.1f m, ground %d"),
            FVector::Dist2D(Pilot.GetActorLocation(),Spot)*.01,(Pilot.GetActorLocation().Z-Spot.Z)*.01,Sys().bGrounded);});
        Lift(EKeys::W);
        Tap(EKeys::X);
        ExpectMotion(TEXT("the heavy can stand still on elevated rock"),[this]{return Sys().bGrounded && FMath::Abs(Pilot.GetSpeed())<1.;},4.f);
        ExpectMotion(TEXT("both feet settle back under the stationary chassis"), [this]
        {
            const auto* Skin = Pilot.GetChassisMesh();
            for (const FName Foot : {FName(TEXT("Foot_L")), FName(TEXT("Foot_R"))})
            {
                const int32 Joint = Skin->GetBoneIndex(Foot);
                if (Joint == INDEX_NONE || !Skin->GetSkinnedAsset()) return false;
                const double RestX = Skin->GetSkinnedAsset()->GetComposedRefPoseMatrix(Joint).GetOrigin().X;
                if (FMath::Abs(FootPosition(Foot).X - RestX) >= 5.) return false;
            }
            return true;
        },2.f);
        // A jumping mech keeps its takeoff speed and heading, so it needs a run-up to carry onto the shelf.
        Do([Place,Shelf]{Place(FVector(Shelf.X,Shelf.Y-3500.,0.),90.f);});
        Tap(EKeys::F6);
        ExpectMotion(TEXT("the jump approach is grounded with full fuel"),[this]{return Sys().bGrounded && Sys().Fuel>.999f;},2.f);
        Tap(EKeys::F3);
        Press(EKeys::W);
        ExpectMotion(TEXT("the pilot runs up to jumping speed short of the shelf"),[this,Shelf]
        {
            return Sys().bGrounded && Pilot.GetSpeed()>550.f && Pilot.GetActorLocation().Y>Shelf.Y-2600.;
        },6.f);
        Do([this]{Spot=Pilot.GetActorLocation(); Mark=WorldTime(); Number=0.f;
            UE_LOG(LogTemp,Display,TEXT("Canyon | takeoff speed %.2f m/s"),Pilot.GetSpeed()*.01);});
        Press(EKeys::SpaceBar);
        Lift(EKeys::W);
        ExpectMotion(TEXT("a sustained burn clears the lip of the jet shelf"),[this,Shelf]
        {
            const double Age=WorldTime()-Mark;
            if (Age>Number)
            {
                UE_LOG(LogTemp,Display,TEXT("Canyon | jump %.2f s, altitude %.2f m, speed %.2f m/s, fuel %.2f, thrust %d, grounded %d"),
                    Age,(Pilot.GetActorLocation().Z-Spot.Z)*.01,Sys().VerticalSpeed*.01,Sys().Fuel,Sys().bJets,Sys().bGrounded);
                Number+=.5f;
            }
            return Sys().bJets && !Sys().bGrounded && Pilot.GetActorLocation().Z-ARangeWalker::StandingHalfHeight()>Shelf.Z+60.;
        },3.f);
        Tap(EKeys::NumPadFive);
        ExpectMotion(TEXT("both ankle joints tuck towards the pelvis in flight"), [this]
        {
            return !Sys().bGrounded && FootPosition(TEXT("Foot_L")).Z>98. && FootPosition(TEXT("Foot_R")).Z>98.;
        });
        Capture(TEXT("Canyon-Jump.png"));
        ExpectMotion(TEXT("the tank empties and thrust ends while the chassis is still flying"),[this]
        {
            return !Sys().bJets && !Sys().bGrounded && Sys().Fuel<.001f;
        },2.f);
        Lift(EKeys::SpaceBar);
        Press(EKeys::SpaceBar);
        ExpectMotion(TEXT("empty jets cannot restart or recharge in the air"),[this]{return !Sys().bJets && !Sys().bGrounded && Sys().Fuel<.001f;});
        Lift(EKeys::SpaceBar);
        ExpectMotion(TEXT("the mech carries forward over the cliff edge"),[this, Shelf]{return Pilot.GetActorLocation().Y>Shelf.Y-900.;},3.f);
        Tap(EKeys::X);
        ExpectMotion(TEXT("the mech lands on the shelf and recharges at its actual elevation"),[this,Shelf]
        {
            auto P=Pilot.GetActorLocation();
            return Sys().bGrounded && Sys().Fuel>.015f && FMath::Abs(P.Z-ARangeWalker::StandingHalfHeight()-Shelf.Z)<120.
                && FVector::Dist2D(P,Shelf)<1250.;
        },4.f);
        Capture(TEXT("Canyon-Landing.png"));
        Do([this,Shelf]{UE_LOG(LogTemp,Display,TEXT("Canyon | shelf %.1f m, touchdown %.1f m, fuel %.2f"),Shelf.Z*.01,
            (Pilot.GetActorLocation().Z-ARangeWalker::StandingHalfHeight())*.01,Sys().Fuel);});
        ExpectMotion(TEXT("a spent jet tank refills on the high shelf"),[this]{return Sys().bGrounded && Sys().Fuel>.995f;},7.f);
        Tap(EKeys::F3);
        Do([Place,Home]{Place(Home,0.f);});

        const auto BeforeImpact = MakeShared<double>();
        Do([this,BeforeImpact]
        {
            *BeforeImpact = SectionHealth(Pilot);
            Pilot.AddActorWorldOffset(FVector(0.,0.,3000.),false);
        });
        ExpectMotion(TEXT("the chassis is in an unpowered thirty-metre fall"),[this]
        {
            return !Sys().bJets && !Sys().bGrounded && Sys().VerticalSpeed < -1500.f;
        },3.f);
        ExpectMotion(TEXT("a hard landing retains every point of armor and structure"),[this,BeforeImpact]
        {
            return Sys().bGrounded && SectionHealth(Pilot) == *BeforeImpact;
        },3.f);

        const auto Wall = MakeShared<TWeakObjectPtr<UBoxComponent>>();
        Do([this,Wall]
        {
            Spot = Pilot.GetActorLocation();
            auto* Block = NewObject<UBoxComponent>(&Range);
            Block->SetBoxExtent(FVector(50.,650.,650.));
            Block->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Block->SetCollisionResponseToAllChannels(ECR_Ignore);
            Block->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
            Block->SetWorldLocationAndRotation(Spot + Pilot.GetActorForwardVector()*2000.,Pilot.GetActorRotation());
            Block->RegisterComponent();
            *Wall = Block;
        });
        Press(EKeys::W);
        ExpectMotion(TEXT("the pilot drives into the wall at speed"),[this]
        {
            return Pilot.GetSpeed()>700.f && FVector::Dist2D(Spot,Pilot.GetActorLocation())>500.;
        },3.f);
        ExpectMotion(TEXT("the wall stops the front of the chassis"),[this]
        {
            return FMath::Abs(FVector::Dist2D(Spot,Pilot.GetActorLocation())-1698.)<12.;
        },3.f);
        Do([this]{Mark=WorldTime();});
        ExpectMotion(TEXT("sustained contact with the wall leaves all section health intact"),[this,BeforeImpact]
        {
            return WorldTime()-Mark >= .6 && FMath::Abs(FVector::Dist2D(Spot,Pilot.GetActorLocation())-1698.)<12. &&
                SectionHealth(Pilot) == *BeforeImpact;
        },1.f);
        Lift(EKeys::W);
        Tap(EKeys::X);
        Do([Wall,Place,Home]{ if (Wall->IsValid()) Wall->Get()->DestroyComponent(); Place(Home,0.f); });
    }

    // Leave the range as the next run or a playtester expects to find it.
    void Settle()
    {
        Tap(EKeys::Comma);
        Tap(EKeys::F2);
        Expect(TEXT("the run ends stock, powered and calm on the short lane"), [this]
        {
            const auto& S = Sys();
            const auto* Flank = Range.GetFlankTarget();
            return !S.bRig && S.Power == ERangePower::Online && S.Page == ERangePage::Cockpit && !S.bSpectator &&
                S.Optic == ERangeOptic::Day && !S.bAdvancedZoom && !S.bThirdPerson && S.bHud && Pilot.GetZoom() == 1.f &&
                !Pilot.GetSelectedContact() && !Pilot.IsOverridingHeat() && !Pilot.IsHeatShutdown() && !AnyStarted() &&
                Arms().Groups.Members == TimberWolf::FGroupSetup::Factory().Members && Arms().Groups.Chained == 0 &&
                Target.GetActorLocation().X < 5000. && !Target.GetDamageModel().IsDisabled(ERegion::Hull) &&
                Flank && !Flank->GetDamageModel().IsDisabled(ERegion::Hull) && Pilot.CanOperateWeapons();
        });
    }
};
