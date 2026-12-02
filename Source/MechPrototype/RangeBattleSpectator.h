#pragma once

#include "CoreMinimal.h"

class APlayerController;
class ARangeCanyonBattle;
class ARangeWalker;
class ASpectatorPawn;
class UWorld;
struct FRangeBattleSpectatorCheck;

// Controls for watching a Canyon AI battle from the free camera (-CanyonBattleFreeFly):
//   left click   select the mech under the crosshair, or under the pointer while it is released; empty ground clears
//   Tab          next living mech (Shift+Tab: previous)
//   F            watch from the selected mech's cockpit; F again returns to the free camera behind it
//   P            release / recapture the pointer, to click mechs and roster rows anywhere on screen
//   F7           spectator display on / off
// The battle owns one of these while its free camera exists. ARangeHUD reads it (RangeSpectatorHUD.cpp) to draw team markers,
// the roster, the selected mech's panel, and the watched seat's own cockpit display.
class FRangeBattleSpectator
{
public:
    FRangeBattleSpectator(const ARangeCanyonBattle& InBattle, ASpectatorPawn& InCamera, TArray<FString> InBuildNames);
    ~FRangeBattleSpectator();
    FRangeBattleSpectator(const FRangeBattleSpectator&) = delete;
    FRangeBattleSpectator& operator=(const FRangeBattleSpectator&) = delete;

    // The running battle's spectator, or null (no battle, or one without a free camera).
    static const FRangeBattleSpectator* Find(const UWorld* World);

    void Tick(APlayerController& PC, float DeltaSeconds);

    const ARangeCanyonBattle& GetBattle() const { return Battle; }
    int32 SeatCount() const;
    int32 TeamSize() const { return SeatCount() / 2; }
    const ARangeWalker* GetSeat(int32 Seat) const;
    int32 SeatOf(const ARangeWalker* Mech) const;
    int32 TeamOfSeat(int32 Seat) const { return Seat / FMath::Max(1, TeamSize()); }
    bool IsAlive(int32 Seat) const;
    FString SeatTag(int32 Seat) const; // "A3": team letter and slot
    const FString& BuildName(int32 Seat) const { return BuildNames.IsValidIndex(Seat) ? BuildNames[Seat] : Unnamed; }
    static FLinearColor TeamColor(int32 Team);
    static const TCHAR* TeamName(int32 Team) { return Team == 0 ? TEXT("TEAM A") : TEXT("TEAM B"); }

    int32 GetSelectedSeat() const { return Selected; }
    bool InCockpit() const { return bCockpit; }
    const ARangeWalker* GetCockpitSubject() const { return bCockpit ? GetSeat(Selected) : nullptr; }
    bool IsDisplayOn() const { return bDisplay; }
    bool IsPointerFree() const { return bPointerFree; }

    // One roster row, the same rectangle for drawing and for clicking, in HUD units (RangeHudScale) on a display W units wide.
    FBox2D RosterRow(int32 Seat, float W) const;
    // The rectangle a mech covers on screen, in viewport pixels, and its distance from the eye. False behind the camera.
    bool ScreenBox(const APlayerController& PC, int32 Seat, FBox2D& OutBox, double& OutDistanceCm) const;

private:
    friend struct FRangeBattleSpectatorCheck;
    bool ClickPoint(const APlayerController& PC, FVector2D& OutPoint) const;
    int32 SeatAt(const APlayerController& PC, const FVector2D& Point) const;
    int32 NextLivingSeat(int32 From, int32 Step) const;
    void Select(int32 Seat);
    void EnterCockpit(APlayerController& PC, int32 Seat);
    void LeaveCockpit(APlayerController& PC);
    void ApplyInput(APlayerController& PC) const;

    const ARangeCanyonBattle& Battle;
    TWeakObjectPtr<ASpectatorPawn> Camera;
    TArray<FString> BuildNames;
    FString Unnamed;
    int32 Selected = INDEX_NONE;
    bool bCockpit = false;
    bool bDisplay = true;
    bool bPointerFree = false;
    double CockpitLostAt = -1.;        // world time the watched mech was destroyed; the view returns to the free camera shortly after
    TOptional<FVector2D> PointerOverride; // the automated check's pointer, in viewport pixels
    TSharedPtr<FRangeBattleSpectatorCheck> Check; // -CanyonSpectatorCheck (RangeBattleSpectatorCheck.inl)
};
