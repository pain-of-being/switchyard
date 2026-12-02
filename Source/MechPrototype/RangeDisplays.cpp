#include "RangeHUD.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "RangeArena.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "RangeGameMode.h"
#include "RangeKeyBindings.h"
#include "RangeWalker.h"
#include "TextureResource.h"

namespace
{
const FLinearColor Panel(.016f,.034f,.040f,.96f);
const FLinearColor White(.90f,.96f,.94f);
const FLinearColor Mint(.36f,.91f,.73f);
const FLinearColor Muted(.60f,.72f,.73f);
const FLinearColor Amber(1.f,.69f,.32f);
const FLinearColor GridLine(.13f,.25f,.27f);
const FLinearColor Red(1.f,.40f,.32f);
struct FHelpRow { const TCHAR* Names; const TCHAR* Description; bool bVisible = true; };

FString KeyLabel(const FKey& Key)
{
    if (Key == EKeys::LeftMouseButton) return TEXT("LMB");
    if (Key == EKeys::RightMouseButton) return TEXT("RMB");
    if (Key == EKeys::MiddleMouseButton) return TEXT("MMB");
    if (Key == EKeys::ThumbMouseButton) return TEXT("Mouse 4");
    if (Key == EKeys::ThumbMouseButton2) return TEXT("Mouse 5");
    return Key.GetDisplayName().ToString();
}

FString Keys(const APlayerController& PC, const TCHAR* Names)
{
    if (!PC.PlayerInput) return {};
    TArray<FString> Parts, Result;
    FString(Names).ParseIntoArray(Parts,TEXT("|"),true);
    for (const FString& Part : Parts)
    {
        const FName Name(*Part);
        if (Name == TEXT("ThrottlePresets"))
        {
            const FKey Defaults[] = {EKeys::NumPadOne, EKeys::NumPadTwo, EKeys::NumPadThree, EKeys::NumPadFour,
                EKeys::NumPadFive, EKeys::NumPadSix, EKeys::NumPadSeven, EKeys::NumPadEight, EKeys::NumPadNine, EKeys::NumPadZero};
            bool bDefault = true;
            for (int32 Index = 0; Index < UE_ARRAY_COUNT(Defaults); ++Index)
            {
                const FName Slot(*FString::Printf(TEXT("ThrottlePreset%d"), Index + 1));
                const auto& KeysForSlot = PC.PlayerInput->GetKeysForAction(Slot);
                bDefault &= KeysForSlot.Num() == 1 && KeysForSlot[0] == FInputActionKeyMapping(Slot, Defaults[Index]);
            }
            Result.Add(bDefault ? TEXT("Numpad 1–9, 0") : TEXT("See Settings / Controls"));
            continue;
        }
        const auto& Mappings = PC.PlayerInput->GetKeysForAction(Name);
        for (const auto& Map : Mappings)
        {
            FString Key;
            if (Map.bShift) Key += TEXT("Shift + ");
            if (Map.bCtrl) Key += TEXT("Ctrl + ");
            if (Map.bAlt) Key += TEXT("Alt + ");
            if (Map.bCmd) Key += TEXT("Cmd + ");
            Key += KeyLabel(Map.Key);
            Result.AddUnique(Key);
        }
        if (Mappings.IsEmpty())
            for (const auto& Axis : PC.PlayerInput->GetKeysForAxis(Name)) Result.AddUnique(KeyLabel(Axis.Key));
    }
    return Result.IsEmpty() ? TEXT("Unassigned") : FString::Join(Result,TEXT(" / "));
}
}

void ARangeHUD::DrawControls(const APlayerController& PC, int32 Page, float W, float H)
{
    const float Left = (W-1000.f)*.5f, Top = (H-580.f)*.5f;
    Rect(Left,Top,1000,580,Panel);
    Rect(Left,Top,1000,3,Mint);
    const TCHAR* Pages[] = {TEXT("PILOTING"),TEXT("WEAPONS AND EQUIPMENT"),TEXT("RANGE AND OBSERVER")};
    Label(TEXT("COCKPIT CONTROLS"),Left+28,Top+20,Mint,.75f);
    Label(Pages[Page],Left+28,Top+45,White,1.36f);
    FittedLabel(FString::Printf(TEXT("%d / 3     %s  PAGE"),Page+1,*Keys(PC,TEXT("ArtCloser|ArtFarther"))),Left+700,Top+47,274,Muted,.72f);
    auto Column = [&](float X, const TCHAR* Title, std::initializer_list<FHelpRow> Rows)
    {
        Label(Title,X,Top+100,Amber,.73f);
        float Y=Top+134;
        for (const FHelpRow& Row : Rows)
        {
            if (!Row.bVisible) continue;
            Line(X,Y-3,X+452,Y-3,GridLine,.65f);
            FittedLabel(Keys(PC,Row.Names),X,Y,183,Mint,.72f);
            FittedLabel(Row.Description,X+193,Y,259,White,.76f);
            Y+=27.f;
        }
    };
    if (Page == 0)
    {
        Column(Left+28,TEXT("CHASSIS"),{
            {TEXT("Drive"),TEXT("Forward / reverse throttle")},{TEXT("Steer"),TEXT("Turn legs")},
            {TEXT("FullStop"),TEXT("Cut throttle")},{TEXT("ThrottlePresets"),TEXT("Set 10–100% cruise")},
            {TEXT("ThrottleUp|ThrottleDown"),TEXT("Step throttle 10%")},{TEXT("ThrottleReverse"),TEXT("Reverse cruise direction")},
            {TEXT("ThrottleDecay"),TEXT("Toggle throttle decay")},{TEXT("CenterTorso"),TEXT("Center torso over legs")},
            {TEXT("AlignLegs"),TEXT("Align legs to torso")},{TEXT("Power"),TEXT("Shut down / start reactor")},
            {TEXT("Override"),TEXT("Override automatic shutdown")},{TEXT("Eject"),TEXT("Eject to observer")},
            {TEXT("NextContact|PreviousContact"),TEXT("Cycle visible hostile contacts")},{TEXT("ClearContact"),TEXT("Clear selected contact")},
            {TEXT("Jets"),TEXT("Hold jump jets / release to coast")}
        });
        Column(Left+525,TEXT("COCKPIT AND SENSORS"),{
            {TEXT("AimYaw|AimPitch"),TEXT("Aim torso and arms")},{TEXT("ArmLockHold"),TEXT("Hold to invert arm lock")},
            {TEXT("ArmLock"),TEXT("Toggle arm lock")},{TEXT("FreeLook"),TEXT("Hold to look around")},
            {TEXT("Zoom"),TEXT("Cycle optical zoom")},{TEXT("ZoomIn|ZoomOut"),TEXT("Raise / lower magnification")},
            {TEXT("ZoomReset"),TEXT("Reset zoom")},{TEXT("ThermalVision|NightVision"),TEXT("Thermal / night vision")},
            {TEXT("AdvancedZoom"),TEXT("Toggle 4.4x advanced sight")},{TEXT("CombatCamera"),TEXT("Cockpit / chase view")},
            {TEXT("CockpitLamp|CockpitItem"),TEXT("Cockpit light / compass item")},{TEXT("Target"),TEXT("Cycle detected hostiles / clear")},
            {TEXT("TargetOverlay"),TEXT("Hold for friendly / target info")},{TEXT("FriendlyIcons"),TEXT("Toggle friendly identification")}
        });
    }
    else if (Page == 1)
    {
        Column(Left+28,TEXT("WEAPON GROUPS"),{
            {TEXT("FireGroup1|FireMouse1"),TEXT("Group 1  ·  ER large lasers")},{TEXT("FireGroup2|FireMouse2"),TEXT("Group 2  ·  ER medium lasers")},
            {TEXT("FireGroup3|FireMouse3"),TEXT("Group 3  ·  medium pulse laser")},{TEXT("FireGroup4|FireMouse4"),TEXT("Group 4  ·  machine guns")},
            {TEXT("FireGroup5"),TEXT("Group 5  ·  LRM 20s")},{TEXT("FireGroup6"),TEXT("Group 6  ·  initially empty")},
            {TEXT("AlphaStrike"),TEXT("Fire all available mounts")},{TEXT("FireSelected"),TEXT("Fire highlighted group")},
            {TEXT("GroupUp|GroupDown"),TEXT("Highlight previous / next mount")},{TEXT("GroupLeft|GroupRight"),TEXT("Highlight previous / next group")},
            {TEXT("GroupAssign"),TEXT("Add / remove highlighted mount")},{TEXT("ChainFire"),TEXT("Toggle chain fire for group")}
        });
        Column(Left+525,TEXT("EQUIPMENT DRILL"),{
            {TEXT("EquipmentDrill"),TEXT("Fit / remove training equipment")},
            {TEXT("Masc"),TEXT("Hold MASC speed boost")},{TEXT("ECM"),TEXT("Switch ECM counter / disrupt")},
            {TEXT("Stealth"),TEXT("Toggle stealth armor")},{TEXT("AMS"),TEXT("Arm / inhibit missile defense")},
            {TEXT("Slot1"),TEXT("Slot 1  ·  cool shot")},{TEXT("Slot2"),TEXT("Slot 2  ·  launch UAV")},
            {TEXT("Slot3"),TEXT("Slot 3  ·  artillery strike")},{TEXT("Slot4"),TEXT("Slot 4  ·  air strike")},
            {TEXT("Slot5"),TEXT("Slot 5  ·  empty on this drill")},{TEXT("ResetDrill"),TEXT("Refill consumables and ammunition")}
        });
    }
    else
    {
        Column(Left+28,TEXT("RANGE AND DISPLAYS"),{
            {TEXT("Help"),TEXT("Open / close field manual")},{TEXT("PauseRange"),TEXT("Pause, resume or close display")},
            {TEXT("BattleGrid"),TEXT("Open / close battlegrid")},{TEXT("GridInfo"),TEXT("Toggle grid information")},
            {TEXT("Scoreboard"),TEXT("Hold for range score")},
            {TEXT("ArtView"),TEXT("Inspect model / range / return")},{TEXT("ArtCloser|ArtFarther"),TEXT("Gallery dolly / manual pages")},
            {TEXT("ResetDrill"),TEXT("Repair, rearm and redeploy")},{TEXT("Inspect"),TEXT("Inspect target armor surfaces")},
            {TEXT("Telemetry"),TEXT("Frame time and range telemetry")},{TEXT("ToggleHUD"),TEXT("Show / hide cockpit HUD")},
            {TEXT("Screenshot"),TEXT("Save a screenshot")},{TEXT("MechLab"),TEXT("Open the Mech Lab")},
            {TEXT("MarkExchange"),TEXT("Mark last 6 seconds in multiplayer")}
        });
        const bool bHasOrbitKey = PC.PlayerInput && !PC.PlayerInput->GetKeysForAction(TEXT("SpectateOrbit")).IsEmpty();
        Column(Left+525,TEXT("OBSERVER CAMERA"),{
            {TEXT("Spectator"),TEXT("Enter / leave observer")},{TEXT("Drive|Steer"),TEXT("Fly forward, back and sideways")},
            {TEXT("AimYaw|AimPitch"),TEXT("Look around")},{TEXT("SpectateUp|SpectateDown"),TEXT("Ascend / descend")},
            {TEXT("SpectateBoost"),TEXT("Hold for fast flight")},{TEXT("SpectateOrbit"),TEXT("Free flight / target orbit"),bHasOrbitKey},
            {TEXT("ArtCloser|ArtFarther"),TEXT("Adjust orbit radius"),bHasOrbitKey},{TEXT("SpectateCursor"),TEXT("Release / recapture pointer")},
            {TEXT("SpectatorHud"),TEXT("Toggle observer display")},{TEXT("SpectateExit"),TEXT("Return to live cockpit")},
            {TEXT("ResetDrill"),TEXT("Redeploy after ejection")},
            {TEXT("ZoomLevel1|ZoomLevel2|ZoomMax"),TEXT("Cockpit zoom presets 1 / 2 / max")},
            {TEXT("ToggleZoom1|ToggleZoom2|ToggleZoomMax"),TEXT("Toggle preset / normal view")}
        });
    }
    FittedLabel(Keys(PC,TEXT("Help|PauseRange"))+TEXT("    CLOSE"),Left+28,Top+541,380,Muted,.72f);
}

void ARangeHUD::DrawGrid(const ARangeWalker& Pilot, const ARangeGameMode& Range, float W, float H)
{
    const auto& S = Pilot.GetSystems();
    const float L=(W-760)*.5f,T=(H-548)*.5f;
    Rect(L,T,760,548,Panel);
    Rect(L,T,760,3,Mint);
    const float X=L+52,Y=T+84,Size=400.f, Step=Size/7.f;
    const auto* Arena = Range.GetArena();
    if (!Arena) return;
    Label(Arena->SurveyName() + TEXT("   /   BATTLEGRID"),L+24,T+18,White,1.1f);
    const FBox Bounds = Arena->GetSurveyBounds();
    const FVector Span = Bounds.GetSize();
    if (Span.X < 1. || Span.Y < 1.) return;
    const auto Map = [&](const FVector& V)
    {
        return FVector2D(X+Size*(V.Y-Bounds.Min.Y)/Span.Y, Y+Size*(Bounds.Max.X-V.X)/Span.X);
    };
    if (auto* Relief = Arena->GetReliefChart())
        DrawTexture(Relief,X*Unit,Y*Unit,Size*Unit,Size*Unit,0,0,1,1,FLinearColor::White,BLEND_Opaque);
    for(int I=0;I<=7;++I)
    {
        Line(X+I*Step,Y,X+I*Step,Y+Size,GridLine,.9f);
        Line(X,Y+I*Step,X+Size,Y+I*Step,GridLine,.9f);
        if(I==7) break;
        CenteredLabel(FString::FromInt(I+1),FVector2D(X+(I+.5f)*Step,Y-13),Muted,.65f);
        CenteredLabel(FString::Chr(TCHAR('A'+I)),FVector2D(X-13,Y+(I+.5f)*Step),Muted,.65f);
    }
    if (S.bGridInfo)
    {
        for (FName Name : Arena->SurveyLabels())
        {
            const FVector2D Site=Map(Arena->GetSite(Name));
            Line(Site.X-4,Site.Y,Site.X+4,Site.Y,Amber,1.2f);
            Line(Site.X,Site.Y-4,Site.X,Site.Y+4,Amber,1.2f);
            Label(Name.ToString().ToUpper(),Site.X+5,Site.Y-12,White,.54f);
        }
    }
    const FVector2D P=Map(Pilot.GetActorLocation());
    const FVector Nose=Pilot.GetActorForwardVector();
    const FVector2D Dir(Nose.Y,-Nose.X), Right(-Dir.Y,Dir.X);
    Line(P+Dir*8.,P-Dir*5.+Right*5.,White,2.f); Line(P+Dir*8.,P-Dir*5.-Right*5.,White,2.f);
    Line(P-Dir*5.-Right*5.,P-Dir*5.+Right*5.,White,2.f);
    int32 Contacts=0;
    for (const auto* Hostile : Range.GetHostiles())
    {
        if (!Pilot.TracksContact(Hostile)) continue;
        ++Contacts;
        const auto V=Map(Hostile->GetActorLocation());
        Line(V+FVector2D(-5,0),V+FVector2D(0,-5),Red); Line(V+FVector2D(0,-5),V+FVector2D(5,0),Red);
        Line(V+FVector2D(5,0),V+FVector2D(0,5),Red); Line(V+FVector2D(0,5),V+FVector2D(-5,0),Red);
    }
    if (const auto* Friend=Range.GetRangeFriendly(); Friend && S.bFriendlyIcons)
    {
        const auto V=Map(Friend->GetActorLocation());
        Rect(V.X-2,V.Y-2,4,4,Mint);
    }
    if (S.UavLeft>0.f)
    {
        const FVector2D V=Map(S.UavOrigin);
        Line(V.X-5,V.Y,V.X+5,V.Y,Amber); Line(V.X,V.Y-5,V.X,V.Y+5,Amber);
    }
    if (S.bGridInfo)
    {
        Label(TEXT("SENSOR CONTACTS"),L+485,T+92,Mint,.71f);
        Label(FString::Printf(TEXT("Pilot   /   %s"), Pilot.GetChassisLabel()),L+485,T+132,White,.79f);
        Label(FString::Printf(TEXT("Hostile returns   %d"),Contacts),L+485,T+166,Contacts?Red:Muted,.78f);
        if (S.bFriendlyIcons && Range.GetRangeFriendly()) Label(TEXT("Friendly   /   Gamma wash"),L+485,T+200,Mint,.73f);
        if (S.UavLeft>0.f) Label(FString::Printf(TEXT("UAV   /   %.0f s"),S.UavLeft),L+485,T+234,Amber,.77f);
        Label(FString::Printf(TEXT("North up   /   %.0f m squares"),Span.X/700.),L+485,T+349,Muted,.69f);
    }
    Label(FString::Printf(TEXT("%s   CLOSE GRID       %s   GRID INFORMATION"),
        *RangeKeyBindings::ActionLabel(TEXT("BattleGrid")), *RangeKeyBindings::ActionLabel(TEXT("GridInfo"))),L+24,T+509,Muted,.69f);
}

bool ARangeHUD::DrawPilotDisplays(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode& Range, float W, float H)
{
    const auto& S=Pilot.GetSystems();
    if (S.Page==ERangePage::MechLab || S.Page==ERangePage::Hangar) return true;
    if (S.Page==ERangePage::Grid) {DrawGrid(Pilot,Range,W,H);return true;}
    if (Pilot.InArtView() || !S.bHud) return true;
    if (S.bSpectator)
    {
        if (S.bSpectatorHud)
        {
            Rect(20,20,440,75,Panel);
            const FString Heading = S.Power == ERangePower::Ejected
                ? FString::Printf(TEXT("EJECTED   /   %s TO REDEPLOY"), *Keys(PC,TEXT("ResetDrill")))
                : FString::Printf(TEXT("OBSERVER   /   %s TO RETURN"), *Keys(PC,TEXT("Spectator|SpectateExit")));
            FittedLabel(Heading,34,29,412,Mint,.93f);
            if (S.bOrbit)
                FittedLabel(FString::Printf(TEXT("%s free flight    %s orbit distance"),
                    *Keys(PC,TEXT("SpectateOrbit")), *Keys(PC,TEXT("ArtCloser|ArtFarther"))),34,61,412,White,.72f);
            else
                FittedLabel(FString::Printf(TEXT("%s fly    %s altitude    %s boost"),
                    *Keys(PC,TEXT("Drive|Steer")), *Keys(PC,TEXT("SpectateUp|SpectateDown")),
                    *Keys(PC,TEXT("SpectateBoost"))),34,61,412,White,.72f);
        }
        return true;
    }
    if (S.Power!=ERangePower::Online || Pilot.IsHeatShutdown() || !Pilot.CanUseSensors())
    {
        Rect(0,0,W,H,FLinearColor(.005f,.012f,.015f,.48f));
        FString Status=TEXT("REACTOR OFFLINE");
        const FString PowerKey = Keys(PC,TEXT("Power"));
        FString Prompt = PowerKey + TEXT("   START REACTOR");
        if (S.Power==ERangePower::Starting)
        {
            Status=FString::Printf(TEXT("REACTOR STARTUP   %.1f s"),S.PowerSecondsLeft);
            Prompt = PowerKey + TEXT("   CANCEL STARTUP");
        }
        else if (S.Power==ERangePower::Stopping)
        {
            Status=FString::Printf(TEXT("REACTOR SHUTDOWN   %.1f s"),S.PowerSecondsLeft);
            Prompt = PowerKey + TEXT("   RESTART REACTOR");
        }
        else if (S.Power==ERangePower::Online && Pilot.IsHeatShutdown())
        {
            Status=FString::Printf(TEXT("HEAT SHUTDOWN   %.0f%%"),Pilot.GetHeatFraction()*100.f);
            Prompt = FString::Printf(TEXT("Cooling   /   %s to override protection"), *Keys(PC,TEXT("Override")));
        }
        else if (S.Power==ERangePower::Online && Pilot.IsStartupMovementLocked() && !Pilot.GetDamageModel().IsMechDestroyed())
        {
            Status=TEXT("SYSTEMS STARTUP");
            Prompt = TEXT("Initializing sensors and weapons");
        }
        else if (S.Power==ERangePower::Online)
        {
            Status=TEXT("CHASSIS DISABLED");
            Prompt = FString::Printf(TEXT("%s   EJECT      %s   REDEPLOY"), *Keys(PC,TEXT("Eject")), *Keys(PC,TEXT("ResetDrill")));
        }
        Rect(W*.5f-226,H*.5f-52,452,104,Panel);
        CenteredLabel(Status,{W*.5,H*.5-17},Amber,1.08f);
        if (!bWatchingCockpit) CenteredLabel(Prompt,{W*.5,H*.5+22},Muted,.76f);
        return true;
    }
    return false;
}

void ARangeHUD::DrawAdvancedZoom(const ARangeWalker& Pilot, float X, float Y)
{
    const auto* Texture = Pilot.GetScopeTexture()->GetResource();
    if (!Texture) return;

    // The original HUD masks a centered camera image with four clipped corners.
    constexpr double W = RangeScopeWidth*.5, H = RangeScopeHeight*.5, Cut = RangeScopeCorner;
    const FVector2D Corners[] = {{-W+Cut,-H}, {W-Cut,-H}, {W,-H+Cut}, {W,H-Cut},
                                 {W-Cut,H}, {-W+Cut,H}, {-W,H-Cut}, {-W,-H+Cut}};
    const FVector2D Center(X,Y), MidUV(.5,.5);
    FCanvasTriangleItem Lens(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, Texture);
    Lens.BlendMode = SE_BLEND_Opaque;
    Lens.TriangleList.Reset(UE_ARRAY_COUNT(Corners));
    for (int32 I = 0; I < UE_ARRAY_COUNT(Corners); ++I)
    {
        const FVector2D& A = Corners[I];
        const FVector2D& B = Corners[(I+1) % UE_ARRAY_COUNT(Corners)];
        FCanvasUVTri& T = Lens.TriangleList.AddDefaulted_GetRef();
        T.V0_Pos = Center*Unit;
        T.V1_Pos = (Center+A)*Unit;
        T.V2_Pos = (Center+B)*Unit;
        T.V0_UV = MidUV;
        T.V1_UV = MidUV + A / RangeScopeWidth;
        T.V2_UV = MidUV + B / RangeScopeWidth;
        T.V0_Color = T.V1_Color = T.V2_Color = FLinearColor::White;
    }
    Canvas->DrawItem(Lens);
    for (int32 I = 0; I < UE_ARRAY_COUNT(Corners); ++I)
        Line(Center+Corners[I], Center+Corners[(I+1) % UE_ARRAY_COUNT(Corners)], CockpitPalette().SightEdge, 1.f);
}

void ARangeHUD::DrawPilotStatus(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode& Range, float W, float H)
{
    const auto& S=Pilot.GetSystems();
    const float X=W*.5f,Y=H*.5f;
    if (S.bTelemetry)
    {
        Rect(22,98,270,44,Panel);
        Label(Range.GetBuildLabel(),31,102,Mint,.62f);
        Label(FString::Printf(TEXT("%.1f ms     %.0f m/s"),S.FrameMs,Pilot.GetSpeed()*.01f),31,122,White,.62f);
    }
    FString Mode;
    if (Pilot.IsOverridingHeat()) Mode=TEXT("HEAT OVERRIDE");
    if (S.bLamp) Mode+=TEXT("   LAMP");
    if (!S.bRig && Pilot.GetArsenal().GetLoadout().HasAMS())
        Mode += FString::Printf(TEXT("   AMS %s  %d"), Pilot.CanUseMissileDefense() ?
            (S.bAMS ? TEXT("ON") : TEXT("OFF")) : TEXT("OFFLINE"), S.AMSAmmo);
    if (!Mode.IsEmpty()) CenteredLabel(Mode,FVector2D(X,53),Amber,.67f);
    if (S.bRig)
    {
        const float L=22,T=S.bTelemetry ? 149.f : 100.f;
        Rect(L,T,265,90,Panel);
        Label(TEXT("EQUIPMENT DRILL"),L+12,T+6,Amber,.68f);
        Label(FString::Printf(TEXT("MASC %3.0f%%    AMS %s %d"),S.Stress*100,
            S.bAMS?TEXT("ON"):TEXT("OFF"),S.AMSAmmo),L+12,T+27,White,.66f);
        Label(FString::Printf(TEXT("%s    %s    HOSTILE LOCK %.0f%%"),S.bCounter?TEXT("COUNTER"):TEXT("DISRUPT"),
            S.bStealth?TEXT("STEALTH"):TEXT("VISIBLE"),S.EnemyLock*100),L+12,T+47,Mint,.62f);
        Label(FString::Printf(TEXT("COOL %d   UAV %d   ARTY %d   AIR %d"),S.Charges[0],S.Charges[1],S.Charges[2],S.Charges[3]),L+12,T+66,Muted,.62f);
    }
    if (!S.Notice.IsEmpty() && GetWorld()->GetRealTimeSeconds()<S.NoticeUntil)
    {
        Rect(X-169,H-204,338,21,Panel);
        CenteredLabel(S.Notice,{X,H-194},Amber,.66f);
    }
    if (S.bScoreboard)
    {
        Rect(X-276,Y-156,552,312,Panel);
        Rect(X-276,Y-156,552,3,Mint);
        Label(TEXT("RANGE SCORE"),X-248,Y-133,White,1.24f);
        Label(FString::Printf(TEXT("PILOT    /    %s"),Pilot.GetChassisLabel()),X-248,Y-89,Mint,.76f);
        const int32 Seconds=static_cast<int32>(S.Elapsed);
        const FString Values[]={
            FString::Printf(TEXT("%02d:%02d"),Seconds/60,Seconds%60),FString::Printf(TEXT("%.1f"),S.DamageDealt),
            FString::FromInt(S.Kills),FString::FromInt(S.Interceptions),FString::FromInt(S.IncomingHits)};
        const TCHAR* Names[]={TEXT("Time on range"),TEXT("Damage dealt"),TEXT("Targets disabled"),TEXT("Missiles intercepted this drill"),TEXT("Incoming hits this drill")};
        for (int32 I=0;I<5;++I)
        {
            const float Row=Y-42+I*32;
            Line(X-248,Row-4,X+248,Row-4,GridLine,.7f);
            Label(Names[I],X-244,Row,Muted,.8f);
            Label(Values[I],X+165,Row,White,.83f);
        }
    }
}
