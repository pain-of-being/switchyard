#pragma once

#include "CoreMinimal.h"
#include "ChassisModel.h"
#include "GameFramework/HUD.h"
#include "RangeHUD.generated.h"

class APlayerController;
class ARangeArena;
class ARangeDuelGameState;
class ARangeGameMode;
class ARangeWalker;
class UTexture2D;

UCLASS()
class ARangeHUD : public AHUD
{
    GENERATED_BODY()

public:
    ARangeHUD();
    virtual void DrawHUD() override;

private:
    struct FCockpitPalette
    {
        FLinearColor Sight, SightEdge, Instrument, Panel, PanelBorder, PanelHighlight, PanelShadow, WeaponRow, WeaponFlash;
    };
    const FCockpitPalette& CockpitPalette() const;
    bool bInnerSphereHUD = false;

    // Canvas pixels per unit on a 1152 x 720 reference display.
    float Unit = 1.f;
    float InkOpacity = 1.f;
    int32 SpeedReadoutTenths = 0;
    double NextSpeedReadout = -1.;
    TWeakObjectPtr<const ARangeArena> NavigationArena;
    UPROPERTY() TObjectPtr<UTexture2D> CanopyFinish;

    bool DrawPilotDisplays(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode& Range, float W, float H);
    void DrawAdvancedZoom(const ARangeWalker& Pilot, float X, float Y);
    void DrawPilotStatus(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode& Range, float W, float H);
    void DrawControls(const APlayerController& PC, int32 Page, float W, float H);
    void DrawGrid(const ARangeWalker& Pilot, const ARangeGameMode& Range, float W, float H);
    void DrawCockpitFrame(const APlayerController& PC, const ARangeWalker& Pilot, float W, float H);
    static const TCHAR* SectionName(MechChassis::ERegion Region);
    static float Integrity(const ARangeWalker& Mech);
    void DrawLance(const ARangeWalker& Pilot, const ARangeDuelGameState* Teams);
    void DrawSessionBar(const ARangeWalker& Pilot, float X);
    void DrawAim(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode* Range, float X, float Y);
    void DrawIncomingDamage(const APlayerController& PC, const ARangeWalker& Pilot, float X, float Y);
    void DrawCompass(const ARangeWalker& Pilot, const ARangeGameMode* Range, float X, float Top, float ViewYaw);
    void DrawContacts(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode* Range, float W, float H);
    void DrawArmorPair(const ARangeWalker& Mech, FVector2D Origin, float Width, bool bTarget);
    void DrawTargetPanel(const ARangeWalker& Target, float Intro, float W);
    void DrawWeaponPanel(const ARangeWalker& Pilot, float Left, float Bottom);
    void DrawNavigation(const ARangeWalker& Pilot, const ARangeGameMode* Range, float W, float H);
    void DrawInspection(const ARangeWalker& Target, float W);
    // Watching a Canyon AI battle from its free camera (RangeSpectatorHUD.cpp).
    void DrawBattleSpectator(const APlayerController& PC, const class FRangeBattleSpectator& Watch);
    bool bWatchingCockpit = false; // a spectator is reading this pilot's display: prompts addressed to the pilot are left out

    void FillPoly(const TArray<FVector2D>& Points, const FLinearColor& Color);
    void GlassPanel(const TArray<FVector2D>& Points);
    void Rect(float Left, float Top, float Width, float Height, const FLinearColor& Color);
    void Label(const FString& Text, float Left, float Top, const FLinearColor& Color, float Size = 1.f);
    void FittedLabel(const FString& Text, float Left, float Top, float MaxWidth, const FLinearColor& Color, float Size);
    void CenteredLabel(const FString& Text, const FVector2D& Center, const FLinearColor& Color, float Size);
    void Line(float X1, float Y1, float X2, float Y2, const FLinearColor& Color, float Width = 1.6f);
    void Line(const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Width = 1.6f);
};
