#include "RangeHUD.h"

#include "CanyonRoster2017.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "RangeArena.h"
#include "RangeCanyonBattle.h"
#include "RangeGameMode.h"
#include "RangeDuelGameState.h"
#include "RangeDuelWalker.h"
#include "RangeWalker.h"

namespace
{
// All map-window vertices run clockwise in screen space. Positive distance is inside.
double NavEdgeDistance(const FVector2D& A, const FVector2D& B, const FVector2D& Point)
{
    return FVector2D::CrossProduct(B - A, Point - A);
}

bool NavClipLine(const TArray<FVector2D>& Window, FVector2D& A, FVector2D& B)
{
    for (int32 I = 0; I < Window.Num(); ++I)
    {
        const FVector2D& Start = Window[I];
        const FVector2D& End = Window[(I + 1) % Window.Num()];
        const double DA = NavEdgeDistance(Start, End, A), DB = NavEdgeDistance(Start, End, B);
        if (DA < 0. && DB < 0.) return false;
        if ((DA < 0.) != (DB < 0.))
        {
            const FVector2D Intersection = A + (B - A) * (DA / (DA - DB));
            if (DA < 0.) A = Intersection;
            else B = Intersection;
        }
    }
    return true;
}

bool NavFits(const TArray<FVector2D>& Window, const FVector2D& Point, double Margin)
{
    for (int32 I = 0; I < Window.Num(); ++I)
    {
        const FVector2D& A = Window[I];
        const FVector2D& B = Window[(I + 1) % Window.Num()];
        if (NavEdgeDistance(A, B, Point) < Margin * FVector2D::Distance(A, B)) return false;
    }
    return true;
}

TArray<FVector2D> NavClipChart(TArray<FVector2D> Chart, const TArray<FVector2D>& Window)
{
    for (int32 I = 0; I < Window.Num() && !Chart.IsEmpty(); ++I)
    {
        const FVector2D& A = Window[I];
        const FVector2D& B = Window[(I + 1) % Window.Num()];
        TArray<FVector2D> Output;
        FVector2D Previous = Chart.Last();
        double PreviousDistance = NavEdgeDistance(A, B, Previous);
        for (const FVector2D& Current : Chart)
        {
            const double Distance = NavEdgeDistance(A, B, Current);
            if ((PreviousDistance >= 0.) != (Distance >= 0.))
                Output.Add(Previous + (Current - Previous) * (PreviousDistance / (PreviousDistance - Distance)));
            if (Distance >= 0.) Output.Add(Current);
            Previous = Current;
            PreviousDistance = Distance;
        }
        Chart = MoveTemp(Output);
    }
    return Chart;
}
}

void ARangeHUD::DrawNavigation(const ARangeWalker& Pilot, const ARangeGameMode* Range, float W, float H)
{
    const FVector2D Center(W * .5, H - 100.);
    const auto P = [&](double X, double Y) { return Center + FVector2D(X, Y); };
    const auto& Palette = CockpitPalette();
    const FLinearColor TrackInk = bInnerSphereHUD ? Palette.Panel.CopyWithNewOpacity(.94f) : FLinearColor(.021f,.051f,.052f,.94f);
    const FLinearColor GaugeInk = bInnerSphereHUD ? Palette.Instrument : FLinearColor(.24f,.79f,.82f);
    const FLinearColor TickColor = bInnerSphereHUD ? Palette.PanelBorder : FLinearColor(.25f,.56f,.57f,.85f);
    const FLinearColor MarkerWhite(.93f,.97f,.92f), FuelAmber(1.f,.53f,.18f), TorsoGold(1.f,.88f,.42f);
    const FLinearColor PilotYellow(1.f,.89f,.025f);
    const auto& Systems = Pilot.GetSystems();

    GlassPanel({P(-87,-74),P(87,-74),P(97,74),P(90,81),P(-90,81),P(-97,74)});
    const TArray<FVector2D> Window = {P(-80,-70),P(80,-70),P(89,70),P(-89,70)};
    FillPoly(Window, TrackInk);
    const ARangeArena* Arena = NavigationArena.Get();
    if (Arena)
    {
        const FBox Bounds = Arena->GetSurveyBounds();
        const FVector Span = Bounds.GetSize();
        if (Span.X > 1. && Span.Y > 1.)
        {
            // +X is north and +Y is east, as on the full battlegrid. The map turns with the view: where the
            // cockpit looks (legs plus torso twist) is up.
            const FVector2D PilotXY(Pilot.GetActorLocation());
            const double Yaw = FMath::DegreesToRadians(Pilot.GetActorRotation().Yaw + static_cast<double>(Pilot.GetTorsoYaw()));
            const FVector2D Ahead(FMath::Cos(Yaw), FMath::Sin(Yaw)), Right(-Ahead.Y, Ahead.X);
            const double Scale = 56. / (Span.X / 7.); // One 500 m square of the 7 x 7 battlegrid.
            const auto ToScreen = [&](const FVector2D& World)
            {
                const FVector2D Delta = World - PilotXY;
                return Center + FVector2D(Delta | Right, -(Delta | Ahead)) * Scale;
            };
            const auto ChartPoint = [&](double Column, double Row)
            {
                return ToScreen({Bounds.Min.X + (1. - Row / 7.) * Span.X, Bounds.Min.Y + Column / 7. * Span.Y});
            };
            if (UTexture2D* Relief = Arena->GetReliefChart())
            {
                const TArray<FVector2D> Polygon = NavClipChart(
                    {ChartPoint(0,0), ChartPoint(7,0), ChartPoint(7,7), ChartPoint(0,7)}, Window);
                const double HalfU = .5 / FMath::Max(1, Relief->GetSizeX()), HalfV = .5 / FMath::Max(1, Relief->GetSizeY());
                const auto UV = [&](const FVector2D& Screen)
                {
                    const FVector2D Offset = (Screen - Center) / Scale;
                    const FVector2D World = PilotXY + Right * Offset.X - Ahead * Offset.Y;
                    return FVector2D(FMath::Clamp((World.Y - Bounds.Min.Y) / Span.Y, HalfU, 1. - HalfU),
                                     FMath::Clamp((Bounds.Max.X - World.X) / Span.X, HalfV, 1. - HalfV));
                };
                TArray<FCanvasUVTri> Triangles;
                const FLinearColor ReliefTint(.94f,.79f,.60f);
                for (int32 I = 1; I + 1 < Polygon.Num(); ++I)
                {
                    FCanvasUVTri& T = Triangles.AddDefaulted_GetRef();
                    T.V0_Pos = Polygon[0] * Unit; T.V0_UV = UV(Polygon[0]);
                    T.V1_Pos = Polygon[I] * Unit; T.V1_UV = UV(Polygon[I]);
                    T.V2_Pos = Polygon[I+1] * Unit; T.V2_UV = UV(Polygon[I+1]);
                    T.V0_Color = T.V1_Color = T.V2_Color = ReliefTint;
                }
                if (!Triangles.IsEmpty()) Canvas->K2_DrawTriangle(Relief, MoveTemp(Triangles));
            }

            const FLinearColor Grid(.58f,.69f,.66f,.55f);
            const auto DrawSurveyLine = [&](FVector2D A, FVector2D B)
            {
                if (NavClipLine(Window, A, B)) Line(A, B, Grid, .6f);
            };
            for (int32 I = 0; I <= 7; ++I)
            {
                DrawSurveyLine(ChartPoint(I, 0), ChartPoint(I, 7));
                DrawSurveyLine(ChartPoint(0, I), ChartPoint(7, I));
            }
            for (int32 Row = 0; Row < 7; ++Row)
                for (int32 Col = 0; Col < 7; ++Col)
                {
                    const FVector2D At = ChartPoint(Col + .5, Row + .5);
                    if (NavFits(Window, At, 8.))
                        CenteredLabel(FString::Printf(TEXT("%c%d"), TCHAR('A' + Row), Col + 1), At, MarkerWhite, .61f);
                }

            // The small solid chevron at the centre is where the pilot looks, always up. The long dashed bearing
            // is the leg heading, swinging opposite the torso through its twist arc.
            const double Twist = FMath::DegreesToRadians(-static_cast<double>(Pilot.GetTorsoYaw()));
            const FVector2D Legs(FMath::Sin(Twist), -FMath::Cos(Twist)), Side(-Legs.Y, Legs.X);
            for (double Step = 7.; Step < 54.; Step += 6.5)
                Line(Center + Legs * Step, Center + Legs * (Step + 3.8), TorsoGold, 1.1f);
            FillPoly({Center + Legs*62., Center + Legs*56. - Side*2.1, Center + Legs*56. + Side*2.1}, TorsoGold);

            const auto InMap = [&](const FVector& World, const FVector2D& At)
            {
                return Bounds.IsInsideOrOnXY(World) && NavFits(Window, At, 5.5);
            };
            const auto* Duel = Cast<ARangeDuelWalker>(&Pilot);
            const FLinearColor FriendlyBlue(.06f,.32f,1.f), ContactRed(1.f,.055f,.10f), TargetGold(1.f,.57f,.045f);
            const auto DrawMech = [&](const ARangeWalker* Mech, const FLinearColor& Color, bool bSelected = false)
            {
                if (!IsValid(Mech) || Mech == &Pilot || Mech->GetDamageModel().IsMechDestroyed()) return;
                const FVector World = Mech->GetActorLocation();
                const FVector2D At = ToScreen(FVector2D(World));
                if (!InMap(World, At)) return;
                const FVector2D Up(0,4.6), Across(4.6,0);
                const FVector2D Top = At-Up, Bottom = At+Up, Left = At-Across, RightEdge = At+Across;
                const FLinearColor& Border = bSelected ? TargetGold : Color;
                if (bSelected) FillPoly({Top, RightEdge, Bottom, Left}, Color);
                Line(Top,RightEdge,Border,1.25f); Line(RightEdge,Bottom,Border,1.25f);
                Line(Bottom,Left,Border,1.25f); Line(Left,Top,Border,1.25f);
                if (bSelected) return;
                using CanyonAI2017::EWeightClass;
                const auto Class = CanyonAI2017::WeightClassForTons(Mech->GetArsenal().GetLoadout().Chassis().MaxTons);
                if (Class == EWeightClass::Medium || Class == EWeightClass::Assault) Line(Top,Bottom,Color,1.f);
                if (Class == EWeightClass::Heavy || Class == EWeightClass::Assault) Line(Left,RightEdge,Color,1.f);
            };
            if (const auto* Battle = Range ? Range->GetCanyonBattle() : nullptr)
            {
                const int32 Team = Battle->TeamOf(&Pilot);
                if (Team != INDEX_NONE)
                    for (const ARangeWalker* Wing : Battle->GetPilots())
                        if (Battle->TeamOf(Wing) == Team) DrawMech(Wing, FriendlyBlue);
            }
            else if (Range) DrawMech(Range->GetRangeFriendly(), FriendlyBlue);
            else if (const auto* Board = GetWorld()->GetGameState<ARangeDuelGameState>(); Board && Board->IsTeamMatch())
            {
                for (int32 Seat = 0; Seat < ARangeDuelGameState::TeamSeats; ++Seat)
                {
                    auto* Ally = Board->GetSeatPilot(Seat);
                    if (Ally && Board->AreAllies(Pilot.GetPlayerState(), Ally))
                        DrawMech(Cast<ARangeWalker>(Ally->GetPawn()), FriendlyBlue);
                }
            }
            const TConstArrayView<ARangeWalker*> Contacts = Duel ? Duel->VisibleContacts() : Range->GetHostilesFor(Pilot);
            const ARangeWalker* Selected = nullptr;
            for (const ARangeWalker* Hostile : Contacts)
            {
                if (!Pilot.TracksContact(Hostile)) continue;
                if (Hostile == Pilot.GetSelectedContact()) Selected = Hostile;
                else DrawMech(Hostile, ContactRed);
            }
            if (Selected) DrawMech(Selected, ContactRed, true);
            if (Systems.UavLeft > 0.f)
            {
                const FVector2D At = ToScreen(FVector2D(Systems.UavOrigin));
                if (InMap(Systems.UavOrigin, At))
                {
                    Line(At-FVector2D(3,0),At+FVector2D(3,0),FuelAmber,1.f);
                    Line(At-FVector2D(0,3),At+FVector2D(0,3),FuelAmber,1.f);
                }
            }
        }
    }
    FillPoly({P(0,-5.6),P(3.8,4.1),P(0,1.8)}, PilotYellow);
    FillPoly({P(0,-5.6),P(0,1.8),P(-3.8,4.1)}, PilotYellow);
    Line(P(-86,74),P(-53,74),TickColor,1.f);
    Line(P(-53,74),P(-47,78),TickColor,1.f);
    Line(P(-47,78),P(47,78),TickColor,1.f);
    Line(P(47,78),P(53,74),TickColor,1.f);
    Line(P(53,74),P(86,74),TickColor,1.f);

    // Drive, jump-jet and heat tracks follow the slant of the glass on each side.
    GlassPanel({P(-126,-50),P(-107,-50),P(-120,89),P(-136,89),P(-149,76),P(-136,-42)});
    const bool bHasJets = Pilot.HasJumpJets();
    if (bHasJets) GlassPanel({P(-107,-50),P(-90,-50),P(-101,89),P(-115,89),P(-119,82)});
    GlassPanel({P(90,-50),P(107,-50),P(118,-41),P(130,77),P(120,89),P(101,89)});
    const auto TrackPoint = [&](double X, double Lean, double Level)
    {
        return P(X - Lean * Level, 76. - 116. * Level);
    };
    const auto Strip = [&](double X, double Lean, double Width, double Low, double High, const FLinearColor& Color)
    {
        if (FMath::IsNearlyEqual(Low, High)) return;
        const FVector2D Half(Width * .5, 0.);
        const FVector2D B = TrackPoint(X, Lean, FMath::Min(Low, High)), T = TrackPoint(X, Lean, FMath::Max(Low, High));
        FillPoly({B-Half,T-Half,T+Half,B+Half}, Color);
    };
    constexpr double SpeedX = -133., FuelX = -110., HeatX = 113.;
    Strip(SpeedX,-12.,13.,0.,1.,TrackInk);
    if (bHasJets) Strip(FuelX,-11.,6.,0.,1.,TrackInk);
    Strip(HeatX,12.,11.,0.,1.,TrackInk);
    for (int32 I = 0; I <= 30; ++I)
    {
        const double Level = I / 30.;
        const double Length = I % 5 == 0 ? 4. : 2.3;
        const FVector2D L = TrackPoint(SpeedX-9.,-12.,Level), R = TrackPoint(HeatX+8.,12.,Level);
        Line(L-FVector2D(Length,0),L,TickColor,.63f); Line(R,R+FVector2D(Length,0),TickColor,.63f);
    }
    const auto DriveLevel = [](double Fraction)
    {
        const double F = FMath::Clamp(Fraction,-1.,1.);
        return .4 + F * (F < 0. ? .4 : .6);
    };
    const double Speed = DriveLevel(TimberWolf::ThrottleForSpeedFraction(Pilot.GetSpeedFraction()));
    const double Throttle = DriveLevel(Pilot.GetThrottle());
    const FLinearColor CommandGreen(.32f,.61f,.04f,.66f);
    Strip(SpeedX,-12.,11.,.4,Throttle,CommandGreen);
    Strip(SpeedX,-12.,11.,.4,Speed,FuelAmber);
    const FVector2D SpeedMark = TrackPoint(SpeedX,-12.,Speed), ThrottleMark = TrackPoint(SpeedX,-12.,Throttle);
    FillPoly({ThrottleMark+FVector2D(-5,0),ThrottleMark+FVector2D(-10,-2.7),ThrottleMark+FVector2D(-10,2.7)},CommandGreen);
    Line(SpeedMark-FVector2D(6,0),SpeedMark+FVector2D(6,0),GaugeInk,1.3f);
    FillPoly({SpeedMark+FVector2D(-5,0),SpeedMark+FVector2D(-12,-4.2),SpeedMark+FVector2D(-12,4.2)},GaugeInk);
    FillPoly({SpeedMark+FVector2D(-8,0),SpeedMark+FVector2D(-10.5,-1.3),SpeedMark+FVector2D(-10.5,1.3)},TrackInk);
    if (bHasJets) Strip(FuelX,-11.,5.2,0.,FMath::Clamp(Systems.Fuel,0.f,1.f),Systems.bJets ? TorsoGold : FuelAmber);
    const float Heat = Pilot.GetHeatFraction();
    const FLinearColor HeatColor = Heat >= .85f || Pilot.IsHeatShutdown() ? FLinearColor(1.f,.20f,.13f) : (Heat >= .6f ? FuelAmber : GaugeInk);
    const double HeatLevel = FMath::Clamp(Heat,0.f,1.f);
    Strip(HeatX,12.,10.,0.,HeatLevel,HeatColor);
    const FVector2D HeatMark = TrackPoint(HeatX,12.,HeatLevel);
    Line(HeatMark-FVector2D(6,0),HeatMark+FVector2D(9,0),HeatColor,1.4f);

    // The digital flags slide with the live speed and heat needles.
    const double SpeedY = SpeedMark.Y - Center.Y, HeatY = HeatMark.Y - Center.Y;
    const double Left = SpeedMark.X - Center.X - 16., Right = HeatMark.X - Center.X + 16.;
    GlassPanel({P(Left-64,SpeedY-8),P(Left,SpeedY-8),P(Left-2,SpeedY+8),P(Left-71,SpeedY+8),P(Left-69,SpeedY-4)});
    GlassPanel({P(Right,HeatY-8),P(Right+44,HeatY-8),P(Right+52,HeatY-3),P(Right+54,HeatY+8),P(Right+2,HeatY+8)});
    // The speed tape follows the chassis each frame. Its numeric flag samples the speed about ten times a second.
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now >= NextSpeedReadout || NextSpeedReadout > Now + .1)
    {
        SpeedReadoutTenths = FMath::RoundToInt(FMath::Abs(Pilot.GetSpeed()) * .36f);
        NextSpeedReadout = Now + .1;
    }
    const FString SpeedLabel = SpeedReadoutTenths % 10 == 0
        ? FString::Printf(TEXT("%d  KPH"), SpeedReadoutTenths / 10)
        : FString::Printf(TEXT("%.1f  KPH"), SpeedReadoutTenths / 10.);
    CenteredLabel(SpeedLabel, P(Left-28,SpeedY), MarkerWhite, .66f);
    CenteredLabel(FString::Printf(TEXT("%d  %%"), FMath::RoundToInt(Heat * 100.f)), P(Right+29,HeatY), MarkerWhite, .66f);
}
