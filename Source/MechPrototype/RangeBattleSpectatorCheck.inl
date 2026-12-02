// Scripted proof of the spectator controls, included by RangeBattleSpectator.cpp.
//   -CanyonSpectatorCheck            drive the real key and click path with simulated input and log one PASS / FAIL line
//   -CanyonSpectatorShots=<abs dir>  also save a screenshot of each view
//   -CanyonSpectatorCheckExit        quit when the check has finished
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

struct FRangeBattleSpectatorCheck
{
    int32 Phase = 0;
    double NextAt = 4.;
    FString ShotDirectory;
    TArray<FString> Failures, Notes;
    int32 Expect = INDEX_NONE;
    TWeakObjectPtr<const ARangeWalker> FirstSeat;
    bool bDone = false;

    static void Key(APlayerController& PC, const FKey& K, bool bPressed)
    {
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(K, bPressed ? IE_Pressed : IE_Released, bPressed ? 1.f : 0.f));
    }

    void Shot(const TCHAR* Name) const
    {
        if (!ShotDirectory.IsEmpty()) FScreenshotRequest::RequestScreenshot(ShotDirectory / Name + TEXT(".png"), false, false);
    }

    void Require(bool bGood, const FString& What)
    {
        if (!bGood) Failures.Add(What);
    }

    // The living mech nearest the eye, optionally only one whose outline is on screen and not the excluded seat.
    static int32 NearestLiving(const FRangeBattleSpectator& S, const APlayerController& PC, bool bOnScreen, int32 Except)
    {
        FVector Eye;
        FRotator Look;
        PC.GetPlayerViewPoint(Eye, Look);
        int32 Width = 0, Height = 0;
        PC.GetViewportSize(Width, Height);
        int32 Best = INDEX_NONE;
        double BestDistance = TNumericLimits<double>::Max();
        for (int32 Seat = 0; Seat < S.SeatCount(); ++Seat)
        {
            if (Seat == Except || !S.IsAlive(Seat)) continue;
            double Distance = FVector::Dist(Eye, S.GetSeat(Seat)->GetActorLocation());
            if (bOnScreen)
            {
                FBox2D Box;
                if (!S.ScreenBox(PC, Seat, Box, Distance)) continue;
                const FVector2D Middle = Box.GetCenter();
                if (Middle.X < 40. || Middle.Y < 40. || Middle.X > Width - 40. || Middle.Y > Height - 40.) continue;
                // Another outline over this one would take the click, correctly; use a mech that stands clear.
                if (S.SeatAt(PC, Middle) != Seat) continue;
            }
            if (Distance < BestDistance)
            {
                BestDistance = Distance;
                Best = Seat;
            }
        }
        return Best;
    }

    void Step(FRangeBattleSpectator& S, APlayerController& PC)
    {
        const double Now = PC.GetWorld()->GetTimeSeconds();
        if (bDone || Now < NextAt) return;
        NextAt = Now + .5;
        ASpectatorPawn* Free = S.Camera.Get();
        if (!Free)
        {
            Failures.Add(TEXT("free camera lost"));
            Phase = 99;
        }
        int32 Width = 0, Height = 0;
        PC.GetViewportSize(Width, Height);
        const float Unit = RangeHudScale(Width, Height);
        switch (Phase++)
        {
        case 0:
        {
            // Stand off to the side of the fight, high enough to see both teams.
            FVector Middle = FVector::ZeroVector, Sides[2] = {FVector::ZeroVector, FVector::ZeroVector};
            int32 Count = 0;
            for (int32 Seat = 0; Seat < S.SeatCount(); ++Seat)
                if (const ARangeWalker* Mech = S.GetSeat(Seat))
                {
                    Middle += Mech->GetActorLocation();
                    Sides[S.TeamOfSeat(Seat)] += Mech->GetActorLocation();
                    ++Count;
                }
            if (!Count || !Free) { Failures.Add(TEXT("no mechs to watch")); Phase = 99; break; }
            Middle /= Count;
            FVector Axis = Sides[1] - Sides[0];
            Axis.Z = 0.;
            if (!Axis.Normalize()) Axis = FVector::ForwardVector;
            const FVector Stand = Middle + FVector(-Axis.Y, Axis.X, 0.) * 30000. + FVector(0., 0., 7000.);
            Free->SetActorLocation(Stand, false, nullptr, ETeleportType::TeleportPhysics);
            PC.SetControlRotation((Middle - Stand).Rotation());
            break;
        }
        case 1:
            Shot(TEXT("0-overview"));
            break;
        case 2:
        {
            // Crosshair click: turn to a mech that stands clear on screen and click.
            Expect = NearestLiving(S, PC, true, INDEX_NONE);
            if (Expect == INDEX_NONE) Expect = NearestLiving(S, PC, false, INDEX_NONE);
            Require(Expect != INDEX_NONE, TEXT("no living mech to click"));
            if (Expect == INDEX_NONE) { Phase = 99; break; }
            FVector Eye;
            FRotator Look;
            PC.GetPlayerViewPoint(Eye, Look);
            PC.SetControlRotation((S.GetSeat(Expect)->GetActorLocation() - Eye).Rotation());
            Key(PC, EKeys::LeftMouseButton, true);
            NextAt = Now + .1; // the click lands on the frame after the turn
            Phase = 3;
            break;
        }
        case 3:
        {
            Key(PC, EKeys::LeftMouseButton, false);
            // Whatever was chosen must be a mech whose outline is under the crosshair; normally the one turned to.
            FBox2D Box;
            double Distance = 0.;
            const bool bUnder = S.Selected != INDEX_NONE && S.ScreenBox(PC, S.Selected, Box, Distance) &&
                Box.ExpandBy(7. * Unit).IsInside(FVector2D(Width * .5, Height * .5));
            Require(bUnder, FString::Printf(TEXT("crosshair click chose seat %d, which is not under the crosshair (turned to %d)"), S.Selected, Expect));
            Notes.Add(TEXT("crosshair ") + (S.Selected != INDEX_NONE ? S.SeatTag(S.Selected) : FString(TEXT("none"))));
            Shot(TEXT("1-selected"));
            break;
        }
        case 4: Key(PC, EKeys::P, true); break;
        case 5:
        {
            Key(PC, EKeys::P, false);
            Require(S.bPointerFree && PC.bShowMouseCursor && PC.IsLookInputIgnored() && !PC.IsMoveInputIgnored(),
                    TEXT("P did not release the pointer and hold the look"));
            // Pointer click on a roster row: the last living seat of the other team.
            Expect = INDEX_NONE;
            for (int32 Seat = S.SeatCount() - 1; Seat >= 0 && Expect == INDEX_NONE; --Seat)
                if (S.IsAlive(Seat) && S.TeamOfSeat(Seat) != S.TeamOfSeat(S.Selected)) Expect = Seat;
            Require(Expect != INDEX_NONE, TEXT("no living seat on the other team"));
            if (Expect == INDEX_NONE) { Phase = 99; break; }
            S.PointerOverride = S.RosterRow(Expect, Width / Unit).GetCenter() * Unit;
            Key(PC, EKeys::LeftMouseButton, true);
            break;
        }
        case 6:
        {
            Key(PC, EKeys::LeftMouseButton, false);
            Require(S.Selected == Expect, FString::Printf(TEXT("roster click chose seat %d, wanted %d"), S.Selected, Expect));
            Notes.Add(TEXT("roster ") + S.SeatTag(Expect));
            Shot(TEXT("2-roster"));
            // Pointer click on a mech that is on screen and is not the one already selected.
            Expect = NearestLiving(S, PC, true, S.Selected);
            if (Expect == INDEX_NONE)
            {
                Notes.Add(TEXT("pointer: no other mech on screen"));
                S.PointerOverride.Reset();
                Phase = 8;
                break;
            }
            FBox2D Box;
            double Distance = 0.;
            S.ScreenBox(PC, Expect, Box, Distance);
            S.PointerOverride = Box.GetCenter();
            Key(PC, EKeys::LeftMouseButton, true);
            break;
        }
        case 7:
            Key(PC, EKeys::LeftMouseButton, false);
            Require(S.Selected == Expect, FString::Printf(TEXT("pointer click chose seat %d, wanted %d"), S.Selected, Expect));
            Notes.Add(TEXT("pointer ") + S.SeatTag(Expect));
            S.PointerOverride.Reset();
            break;
        case 8: Key(PC, EKeys::P, true); break;
        case 9:
            Key(PC, EKeys::P, false);
            Require(!S.bPointerFree && !PC.bShowMouseCursor && !PC.IsLookInputIgnored(), TEXT("P did not recapture the pointer"));
            Expect = S.NextLivingSeat(S.Selected, 1);
            Key(PC, EKeys::Tab, true);
            break;
        case 10:
            Key(PC, EKeys::Tab, false);
            Require(S.Selected == Expect, FString::Printf(TEXT("Tab chose seat %d, wanted %d"), S.Selected, Expect));
            Notes.Add(TEXT("tab ") + S.SeatTag(Expect));
            Key(PC, EKeys::F, true);
            break;
        case 11:
        {
            Key(PC, EKeys::F, false);
            const ARangeWalker* Subject = S.GetSeat(S.Selected);
            FirstSeat = Subject;
            Require(S.bCockpit && Subject && PC.GetViewTarget() == Subject, TEXT("F did not move the view into the selected cockpit"));
            Require(PC.GetPawn() == Free, TEXT("the free camera lost possession on entering a cockpit"));
            Require(PC.IsMoveInputIgnored() && PC.IsLookInputIgnored(), TEXT("camera input stayed live in the cockpit"));
            if (const auto* Range = PC.GetWorld()->GetAuthGameMode<ARangeGameMode>())
            {
                for (int32 Team = 0; Team < 2; ++Team)
                {
                    const auto* Viewer = S.GetSeat(Team * S.TeamSize());
                    const auto Hostiles = Viewer ? Range->GetHostilesFor(*Viewer) : TConstArrayView<ARangeWalker*>{};
                    bool bOpposingRoster = Hostiles.Num() == S.TeamSize();
                    for (const auto* Hostile : Hostiles)
                        bOpposingRoster &= S.Battle.Opponents(Viewer, Hostile);
                    Require(bOpposingRoster, FString::Printf(TEXT("team %d cockpit HUD does not read its opposing roster"), Team));
                }
            }
            else Require(false, TEXT("Canyon game mode is missing"));
            NextAt = Now + 1.5; // let the interior appear before the picture
            break;
        }
        case 12:
        {
            const ARangeWalker* Subject = S.GetSeat(S.Selected);
            if (Subject && Subject->HasNativeCockpit())
            {
                Require(Subject->IsNativeCockpitVisible(), TEXT("the watched mech's cockpit interior is hidden"));
                Notes.Add(TEXT("cockpit ") + S.SeatTag(S.Selected) + TEXT(" interior shown"));
            }
            else Notes.Add(TEXT("cockpit ") + S.SeatTag(S.Selected) + TEXT(" (no native interior)"));
            Shot(TEXT("3-cockpit"));
            Expect = S.NextLivingSeat(S.Selected, 1);
            Key(PC, EKeys::Tab, true);
            break;
        }
        case 13:
        {
            Key(PC, EKeys::Tab, false);
            const ARangeWalker* Subject = S.GetSeat(S.Selected);
            Require(S.bCockpit && S.Selected == Expect && Subject && PC.GetViewTarget() == Subject, TEXT("Tab did not move to the next cockpit"));
            Require(!FirstSeat.IsValid() || FirstSeat.Get() == Subject || !FirstSeat->IsNativeCockpitVisible(),
                    TEXT("the cockpit that was left kept its interior visible"));
            NextAt = Now + 1.5;
            break;
        }
        case 14:
            Shot(TEXT("4-cockpit-next"));
            Key(PC, EKeys::F, true);
            break;
        case 15:
        {
            Key(PC, EKeys::F, false);
            const ARangeWalker* Subject = S.GetSeat(S.Selected);
            Require(!S.bCockpit && PC.GetViewTarget() == Free && PC.GetPawn() == Free, TEXT("F did not return the view to the free camera"));
            Require(!PC.IsMoveInputIgnored() && !PC.IsLookInputIgnored(), TEXT("camera input stayed muted after leaving the cockpit"));
            Require(Subject && !Subject->IsNativeCockpitVisible(), TEXT("the mech kept its interior visible after the view left"));
            if (Subject && Free)
            {
                const double Away = FVector::Dist(Free->GetActorLocation(), Subject->GetActorLocation());
                Require(Away > 500. && Away < 5000., FString::Printf(TEXT("free camera returned %.0f cm from the mech"), Away));
            }
            break;
        }
        case 16:
            Shot(TEXT("5-free-again"));
            Key(PC, EKeys::F7, true);
            break;
        case 17:
            Key(PC, EKeys::F7, false);
            Require(!S.bDisplay, TEXT("F7 did not hide the spectator display"));
            break;
        case 18:
            Shot(TEXT("6-display-off"));
            Key(PC, EKeys::F7, true);
            break;
        case 19:
            Key(PC, EKeys::F7, false);
            Require(S.bDisplay, TEXT("F7 did not restore the spectator display"));
            break;
        default:
            bDone = true;
            if (Failures.IsEmpty())
            {
                UE_LOG(LogTemp, Display, TEXT("CanyonSpectatorCheck PASS | %s"), *FString::Join(Notes, TEXT(" | ")));
            }
            else
            {
                UE_LOG(LogTemp, Error, TEXT("CanyonSpectatorCheck FAIL | %s | %s"), *FString::Join(Failures, TEXT("; ")), *FString::Join(Notes, TEXT(" | ")));
            }
            if (FParse::Param(FCommandLine::Get(), TEXT("CanyonSpectatorCheckExit"))) FPlatformMisc::RequestExit(false);
            break;
        }
    }
};
