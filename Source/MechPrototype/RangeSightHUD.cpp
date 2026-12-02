#include "RangeHUD.h"
#include "RangeDuelWalker.h"
#include "RangeDuelGameState.h"

#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "RangeGameMode.h"
#include "RangeCanyonBattle.h"
#include "RangeWalker.h"

namespace
{
struct FSightProjection
{
    const APlayerController& Controller;
    FVector2D Center;
    double Unit, CockpitZoom;
    bool bAdvanced;

    double Project(const FVector& World, FVector2D& At) const
    {
        FVector2D Pixel;
        if (!Controller.ProjectWorldLocationToScreen(World, Pixel, true)) return 0.;
        const FVector2D Offset = Pixel / Unit - Center;
        const double Scale = bAdvanced ? RangeScopeScaleAt(Offset, CockpitZoom) : 1.;
        At = Center + Offset * Scale;
        return Scale;
    }

    bool MechBounds(const FVector& World, float HalfHeight, FVector2D& At, double& Height) const
    {
        const double Scale = Project(World, At);
        FVector2D Top;
        if (Scale == 0. || !Controller.ProjectWorldLocationToScreen(World + FVector(0,0,HalfHeight), Top, true))
            return false;
        const double TopY = Center.Y + (Top.Y / Unit - Center.Y) * Scale;
        Height = FMath::Max(11., FMath::Abs(At.Y - TopY) + 3.);
        return true;
    }
};

const FLinearColor Hostile(.99f,.047f,.085f);
const FLinearColor Confirmed(1.f,.018f,.035f);
const FLinearColor Recycling=FLinearColor(FColor(0xa9,0x0a,0x0a));
const FLinearColor Selected(1.f,.64f,.045f);
const FLinearColor SightPlateColor(.018f,.013f,.020f,.72f);
const FLinearColor Lancemate(.22f,.88f,.66f);

int32 Heading(double Yaw)
{
    return FMath::RoundToInt(FRotator::ClampAxis(Yaw))%360;
}
TCHAR ContactLetter(const ARangeDuelWalker* Duel, const ARangeWalker* Other, int32 Index)
{
    if (Duel && Other)
        if (const auto* Board = Duel->GetWorld()->GetGameState<ARangeDuelGameState>())
            if (const int32 Seat = Board->SeatOf(Other->GetPlayerState()); Seat >= 0) Index = Seat / 2;
    return TCHAR('A' + Index);
}

void DrawArmRing(UCanvas& Canvas, const FVector2D& Center, float Unit, const FLinearColor& Ink)
{
    const auto* White = Canvas.DefaultTexture ? Canvas.DefaultTexture->GetResource() : nullptr;
    if (!White) return;

    constexpr int32 Segments = 32;
    constexpr double Radius = 5.3, HalfStroke = .72;
    FCanvasTriangleItem Ring(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, White);
    Ring.BlendMode = SE_BLEND_Translucent;
    Ring.TriangleList.Reset(2 * Segments);
    const auto Triangle = [&](FVector2D A, FVector2D B, FVector2D C)
    {
        auto& Tri = Ring.TriangleList.AddDefaulted_GetRef();
        Tri.V0_Pos = A;
        Tri.V1_Pos = B;
        Tri.V2_Pos = C;
        Tri.V0_Color = Tri.V1_Color = Tri.V2_Color = Ink;
    };
    const auto Point = [&](const FVector2D& Direction, double Distance)
    {
        return (Center + Direction * Distance) * Unit;
    };
    FVector2D Previous(1., 0.);
    for (int32 I = 1; I <= Segments; ++I)
    {
        const double Angle = 2. * UE_DOUBLE_PI * I / Segments;
        const FVector2D Next = I == Segments ? FVector2D(1., 0.) : FVector2D(FMath::Cos(Angle), FMath::Sin(Angle));
        const FVector2D Outer = Point(Previous, Radius + HalfStroke);
        const FVector2D Inner = Point(Previous, Radius - HalfStroke);
        const FVector2D NextOuter = Point(Next, Radius + HalfStroke);
        const FVector2D NextInner = Point(Next, Radius - HalfStroke);
        Triangle(Outer, NextOuter, NextInner);
        Triangle(Outer, NextInner, Inner);
        Previous = Next;
    }
    Canvas.DrawItem(Ring);
}
}

void ARangeHUD::DrawCompass(const ARangeWalker& Pilot, const ARangeGameMode* Range, float X, float Top, float ViewYaw)
{
    const auto& Phosphor = CockpitPalette().Sight;
    constexpr double PixelsPerDegree=1.8, HalfField=119.;
    static const TCHAR* Directions[]={TEXT("N"),TEXT("NE"),TEXT("E"),TEXT("SE"),TEXT("S"),TEXT("SW"),TEXT("W"),TEXT("NW")};
    for (int32 I=0;I<8;++I)
    {
        const double Delta=FMath::FindDeltaAngleDegrees(static_cast<double>(ViewYaw),I*45.);
        if (FMath::Abs(Delta)>HalfField) continue;
        const float CX=X+Delta*PixelsPerDegree;
        Line(CX,Top+1,CX,Top+10,Phosphor,1.55f);
        CenteredLabel(Directions[I],{CX,Top+17},Phosphor,.73f);
    }

    const float FeetDelta=FMath::FindDeltaAngleDegrees(ViewYaw,static_cast<float>(Pilot.GetActorRotation().Yaw));
    const float Feet=X+FMath::Clamp(static_cast<float>(FeetDelta*PixelsPerDegree),-210.f,210.f);
    const float Sight=X+FMath::Clamp(static_cast<float>(FMath::FindDeltaAngleDegrees(static_cast<double>(ViewYaw),
        Pilot.GetSightDirection().Rotation().Yaw)*PixelsPerDegree),-210.f,210.f);
    if (Pilot.GetSystems().bItem)
        CenteredLabel(FString::Printf(TEXT("%03d"),Heading(Pilot.GetSightDirection().Rotation().Yaw)),{Sight,Top-23},Phosphor,.75f);
    Line(Sight-6,Top-17,Sight,Top-8,Phosphor,1.2f);
    Line(Sight,Top-8,Sight+6,Top-17,Phosphor,1.2f);
    Line(Sight,Top-8,Feet,Top-8,Phosphor,.9f);
    Line(Feet-6,Top+1,Feet,Top-8,Phosphor,1.2f);
    Line(Feet,Top-8,Feet+6,Top+1,Phosphor,1.2f);

    int32 Index=0;
    const auto* Duel = Cast<ARangeDuelWalker>(&Pilot);
    const TConstArrayView<ARangeWalker*> Contacts = Range ? Range->GetHostilesFor(Pilot) :
        Duel ? Duel->VisibleContacts() : TConstArrayView<ARangeWalker*>{};
    for (const auto* Target : Contacts)
    {
        ++Index;
        if (!Pilot.TracksContact(Target)) continue;
        const double Bearing=(Target->GetActorLocation()-Pilot.GetActorLocation()).Rotation().Yaw;
        const double Delta=FMath::FindDeltaAngleDegrees(static_cast<double>(ViewYaw),Bearing);
        if (FMath::Abs(Delta)>HalfField) continue;
        const FVector2D C(X+Delta*PixelsPerDegree,Top+4);
        const bool Locked=Target==Pilot.GetSelectedContact();
        const double R=Locked?6.9:5.;
        const TArray<FVector2D> Diamond={C+FVector2D(0,-R),C+FVector2D(R,0),C+FVector2D(0,R),C+FVector2D(-R,0)};
        FillPoly(Diamond,SightPlateColor);
        for (int32 I=0;I<4;++I) Line(Diamond[I],Diamond[(I+1)%4],Locked?Selected:Hostile,1.25f);
        CenteredLabel(FString::Chr(ContactLetter(Duel, Target, Index-1)),C,Hostile,.51f);
    }
}

void ARangeHUD::DrawAim(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode* Range, float X, float Y)
{
    const auto& Palette = CockpitPalette();
    const auto& Phosphor = Palette.Sight;
    const auto& SightEdge = Palette.SightEdge;
    const FVector Eye=Pilot.GetSightOrigin();
    const auto SightRay=Pilot.GetSightDirection();
    const FSightProjection Projection{PC, {X,Y}, Unit, Pilot.GetZoom(), Pilot.IsScopePanelShown()};
    const auto Trace = [&](bool Arm) { return Range ? Pilot.TraceSightRay(*Range,Pilot.GetFiringSightDirection(Arm)) :
        CastChecked<ARangeDuelWalker>(&Pilot)->LocalSight(Arm); };
    const FRangeContact Sight=Trace(false);
    const FRangeContact ArmAim=Pilot.IsArmLocked() ? Sight : Trace(true);
    const float Top=Y-149,Bottom=Y+151;
    for (int Side : {-1,1})
    {
        const float Outer=X+Side*234;
        for (int Vertical : {-1,1})
        {
            const float Level=Vertical<0?Top:Bottom;
            Line(Outer,Level-Vertical*25,Outer,Level-Vertical*12,Phosphor,1.15f);
            Line(Outer,Level-Vertical*12,Outer-Side*11,Level,Phosphor,1.35f);
            Line(Outer-Side*11,Level,Outer-Side*25,Level,Phosphor,1.05f);
            Line(Outer-Side*25,Level,Outer-Side*29,Level-Vertical*3,Phosphor,1.05f);
            Line(Outer-Side*29,Level-Vertical*3,Outer-Side*45,Level-Vertical*3,Phosphor,.9f);
        }
        Line(X+Side*222,Y,X+Side*249,Y,Phosphor,1.65f);
        const float Pitch=SightRay.Rotation().Pitch;
        const float LevelY=Y+FMath::Clamp(Pitch*.68f,-28.f,28.f);
        Line(X+Side*209,LevelY,X+Side*223,LevelY,Phosphor,1.3f);
    }
    const auto& S=Pilot.GetSystems();
    const TCHAR* Mode=S.Optic==ERangeOptic::Thermal ? TEXT("THERM") : S.Optic==ERangeOptic::Night ? TEXT("NIGHT") : TEXT("NORM");
    Label(Mode,X-223,Bottom-18,Phosphor,.75f);
    Label(FString::Printf(TEXT("%.2fx"),Projection.bAdvanced ? RangeScopeMagnification : Pilot.GetZoom()),X+195,Bottom-18,Phosphor,.75f);
    CenteredLabel(FString::Printf(TEXT("%.0f m/s"),S.VerticalSpeed*.01f),{X+212,Top+21},Phosphor,.83f);
    const double ViewYaw=PC.PlayerCameraManager ? PC.PlayerCameraManager->GetCameraRotation().Yaw : SightRay.Rotation().Yaw;
    DrawCompass(Pilot,Range,X,Top-8,ViewYaw);

    // A confirmed hit lights both aim marks, even when the arms and torso are separated.
    const float HitFlash=FMath::Max(Pilot.GetHitConfirmation(true),Pilot.GetHitConfirmation(false));
    const FLinearColor CrossColor=FMath::Lerp(Phosphor,Confirmed,HitFlash);
    const FLinearColor Stroke=FMath::Lerp(SightEdge,FLinearColor(.31f,.012f,.018f),HitFlash);
    const auto AimStroke=[&](const FVector2D& A,const FVector2D& B)
    {
        Line(A,B,Stroke,2.35f);
        Line(A,B,CrossColor,1.15f);
    };
    const auto OnScreen=[&](const FVector& Point,FVector2D& Pos,const FLinearColor& Color)
    {
        if (Projection.Project(Point,Pos) == 0.) return false;
        const FVector2D Center(X,Y), Offset=Pos-Center;
        const double Edge=FMath::Min((X-14.)/FMath::Max(1.,FMath::Abs(Offset.X)),
            (Y-14.)/FMath::Max(1.,FMath::Abs(Offset.Y)));
        if (Edge>=1.) return true;
        const FVector2D Tip=Center+Offset*Edge, Dir=Offset.GetSafeNormal(), Perp(-Dir.Y,Dir.X);
        Line(Tip,Tip-Dir*8.+Perp*4.,Color,1.2f);
        Line(Tip,Tip-Dir*8.-Perp*4.,Color,1.2f);
        return false;
    };
    FVector2D Arm=FVector2D::ZeroVector,Torso=FVector2D::ZeroVector;
    const bool bArmVisible=OnScreen(ArmAim.Point,Arm,CrossColor);
    const bool bTorsoVisible=Pilot.IsArmLocked() ? bArmVisible :
        OnScreen(Sight.Point,Torso,CrossColor);
    if (Pilot.IsArmLocked()) Torso=Arm;
    if (bArmVisible && bTorsoVisible)
    {
        const FVector2D Delta=Arm-Torso;
        const double Separation=Delta.Size();
        if (bInnerSphereHUD && Separation>21.)
        {
            const FVector2D Direction=Delta/Separation;
            Line(Torso+14.*Direction,Arm-7.*Direction,Phosphor.CopyWithNewOpacity(.55f),.8f);
        }
        else if (!bInnerSphereHUD && Separation>6.)
            Line(Torso,Arm-Delta*(5./Separation),Phosphor,.8f);
    }
    if (bArmVisible)
    {
        const float Lock = Pilot.GetMissileRingProgress();
        if (Lock > 0.f)
        {
            const float HeldPulse = Pilot.IsMissileLockHeld() ? .85f + .15f * FMath::Cos(GetWorld()->GetTimeSeconds()*2.f*PI*30.f/14.f) : 1.f;
            const float Fade = FMath::Min(1.f, Lock * 9.f) * .8f * HeldPulse;
            const FLinearColor Ring = (Lock >= 1.f ? Hostile : FLinearColor::White).CopyWithNewOpacity(Fade);
            for (bool bOuter : {false, true})
            {
                const double Radius = bOuter ? 41. * (1. - .25 * Lock) : 22. * (.75 + .25 * Lock);
                const double Rotation = bOuter ? 45. - 720. * Lock : 720. * Lock;
                // The outer circle closes around four expanding arcs. Both sets of ticks rotate.
                for (int32 Quarter = 0; Quarter < 4; ++Quarter)
                {
                    const auto Point = [&](double Degrees)
                    {
                        const double Angle = FMath::DegreesToRadians(Rotation + Quarter * 90. + Degrees);
                        return Arm + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
                    };
                    const double Span = bOuter ? 90. : 74.;
                    const double Start = bOuter ? 0. : 8.;
                    FVector2D Previous = Point(Start);
                    for (int32 Step = 1; Step <= 8; ++Step)
                    {
                        const FVector2D Next = Point(Start + Span * Step / 8.);
                        Line(Previous, Next, Ring, 2.4f);
                        Previous = Next;
                    }
                    if (bOuter) Line(Arm + (Point(45.)-Arm)*.53, Arm + (Point(45.)-Arm)*.91, Ring, 1.65f);
                }
            }
        }
        if (bInnerSphereHUD)
        {
            DrawArmRing(*Canvas, Arm, Unit, CrossColor.CopyWithNewOpacity(CrossColor.A * InkOpacity));
        }
        else
        {
            for (int SX : {-1,1})
            {
                for (int SY : {-1,1})
                {
                    const FVector2D Corner=Arm+FVector2D(3.8*SX,3.8*SY);
                    const FVector2D Tip=Arm+FVector2D(11.5*SX,11.5*SY);
                    Line(Corner,Tip,Stroke,2.5f);
                    Line(Corner,Tip,CrossColor,1.5f);
                }
                Line(Arm+FVector2D(-3.8,SX*3.8),Arm+FVector2D(3.8,SX*3.8),CrossColor,1.05f);
                Line(Arm+FVector2D(SX*3.8,-3.8),Arm+FVector2D(SX*3.8,3.8),CrossColor,1.05f);
            }
        }
    }
    if (bTorsoVisible)
    {
        if (bInnerSphereHUD)
        {
            for (const FVector2D& Axis : {FVector2D(1,0),FVector2D(-1,0),FVector2D(0,1),FVector2D(0,-1)})
                AimStroke(Torso+8.*Axis,Torso+14.*Axis);
        }
        for (int32 Group=1;Group<=TimberWolf::GroupCount;++Group)
        {
            const auto Pip=Pilot.GetGroupReadiness(Group);
            if (bInnerSphereHUD)
            {
                // The sight reports discrete group readiness. Individual timers live in the weapon panel.
                const int32 Side=Group<=3 ? -1 : 1, Row=(Group-1)%3-1;
                const FVector2D Center=Torso+FVector2D(Side*29.,Row*8.);
                const bool bSelected=Group==Pilot.GetGroupCursorGroup();
                if (!Pip.Assigned && !bSelected) continue;
                const FLinearColor Base=Pip.Assigned ? Recycling : SightEdge;
                Line(Center+FVector2D(-4.,0.),Center+FVector2D(4.,0.),SightEdge,3.5f);
                Line(Center+FVector2D(-3.5,0.),Center+FVector2D(3.5,0.),Base,2.f);
                if (Pip.Ready)
                {
                    const double End=Pip.Ready==Pip.Assigned ? 3.5 : -.5;
                    Line(Center+FVector2D(-3.5,0.),Center+FVector2D(End,0.),Phosphor,2.f);
                }
                if (bSelected)
                    Line(Center+FVector2D(-5.,3.),Center+FVector2D(5.,3.),Phosphor,1.f);
                continue;
            }
            // The Clan sight places groups 1–3 down the left and 4–6 down the right.
            const int Side=Group<=3 ? -1 : 1, Row=(Group-1)%3-1;
            const FVector2D C=Torso+FVector2D(Side*(Row==0 ? 42.5 : 37.5),Row*11.4);
            const double Skew=.7*Side*Row;
            const FVector2D TL=C+FVector2D(-3.6+Skew,-2.15), TR=C+FVector2D(3.6+Skew,-2.15);
            const FVector2D BL=C+FVector2D(-3.6-Skew, 2.15), BR=C+FVector2D(3.6-Skew, 2.15);
            const FLinearColor Uncharged=Pip.Available ? Recycling : FLinearColor(.017f,.090f,.10f,.82f);
            FillPoly({TL,TR,BR,BL},FMath::Lerp(Uncharged,
                FLinearColor(.53f,.015f,.025f),HitFlash));
            // The Clan group display uses dark red while no member is ready and a
            // red outline around cyan for a partially ready group.
            const FLinearColor Charge=FMath::Lerp(Pip.Ready ? Phosphor : FLinearColor(.57f,.015f,.018f),Confirmed,HitFlash);
            if (Pip.Recharge>0.f)
            {
                const double Fill=Pip.Recharge;
                FillPoly({TL,FMath::Lerp(TL,TR,Fill),FMath::Lerp(BL,BR,Fill),BL},Charge);
            }
            // Leave an outline between charges and on unavailable groups. It also keeps
            // torso hit feedback legible when the triggering rack is still recycling.
            const auto Outline=FMath::Lerp(Pip.Available ? Recycling : SightEdge,Confirmed,HitFlash);
            if (Pip.Recharge<.999f || HitFlash>0.f)
            {
                Line(TL,TR,Outline,.75f); Line(TR,BR,Outline,.75f);
                Line(BR,BL,Outline,.75f); Line(BL,TL,Outline,.75f);
            }
            if (Group==Pilot.GetGroupCursorGroup())
            {
                const FVector2D Outside=Side<0 ? TL : TR;
                Line(TL+FVector2D(-.8,-1.8),TR+FVector2D(.8,-1.8),SightEdge,.95f);
                Line(Outside+FVector2D(Side*.8,-1.8),Outside+FVector2D(Side*1.9,2.8),SightEdge,.95f);
            }
        }
    }
    // Show charge at the sight whenever the pilot has an online Gauss rifle.
    {
        const auto& Rack=Pilot.GetArsenal();
        int32 Rifle = INDEX_NONE;
        for (int32 I = 0; I < Armory::SocketCount; ++I)
        {
            const auto Weapon = Rack.MountedWeapon(I);
            if (!Weapon || TimberWolf::WeaponDefinition(*Weapon).Projectile.Charge <= 0. || !Pilot.IsMountOnline(I)) continue;
            if (Rifle == INDEX_NONE || Rack.Cycles[I].ChargeStart >= 0.) Rifle = I;
            if (Rack.Cycles[I].ChargeStart >= 0.) break;
        }
        if (Rifle != INDEX_NONE)
        {
            const auto Weapon = *Rack.MountedWeapon(Rifle);
            const auto& Profile = TimberWolf::WeaponDefinition(Weapon).Projectile;
            const auto& Cycle = Rack.Cycles[Rifle];
            const bool Active = Cycle.ChargeStart >= 0.;
            const bool Held = Active && Cycle.bAtFullCharge;
            const float Age = Active ? static_cast<float>(Rack.Time - Cycle.ChargeStart) : 0.f;
            const float Fill = FMath::Clamp(static_cast<float>(Age / Profile.Charge), 0.f, 1.f);
            const float HoldLeft = FMath::Clamp(static_cast<float>(1. - (Age - Profile.Charge) / FMath::Max(.001, Profile.ChargeHold)), 0.f, 1.f);
            const FLinearColor Color = Held ? FLinearColor(.58f, 1.f, .82f) :
                Active ? FLinearColor(1.f, .68f, .21f) : FLinearColor(.24f, .49f, .53f);
            const float At = Y + 84;
            const TCHAR* State = Held ? TEXT("GAUSS  READY") : Active ? TEXT("GAUSS  CHARGING") :
                Cycle.bWaitForRelease ? TEXT("GAUSS  RELEASE") : Rack.Ammo(Weapon) == 0 ? TEXT("GAUSS  EMPTY") :
                Cycle.ReadyAt > Rack.Time ? TEXT("GAUSS  CYCLING") : TEXT("GAUSS");
            CenteredLabel(State, {X, At - 10}, Color, .74f);
            for (int32 Bar = 0; Bar < 8; ++Bar)
            {
                const float Left = X - 32 + Bar * 8;
                Line(Left, At, Left + 6, At, FLinearColor(.06f, .17f, .19f), 3.f);
                const float Amount = FMath::Clamp(Fill * 8 - Bar, 0.f, 1.f);
                if (Amount > 0.f) Line(Left, At, Left + 6 * Amount, At, Color, 3.f);
            }
            if (Held) Line(X - 32, At + 4, X - 32 + 62 * HoldLeft, At + 4, Color, 1.f);
        }
    }
    if (bArmVisible)
    {
        const auto& Arsenal=Pilot.GetArsenal();
        bool bFitted=false, bAvailable=false;
        for (int32 I=0;I<static_cast<int32>(TimberWolf::Hardpoints.size());++I)
        {
            const auto Weapon=Arsenal.MountedWeapon(I);
            if (!Weapon) continue;
            bFitted=true;
            if (Pilot.IsMountOnline(I) && (Arsenal.Ammo(*Weapon)!=0 || Arsenal.Cycles[I].MissilesLeft>0))
            {
                // Pausing inhibits input while the sight retains the installed mount's status.
                bAvailable=Pilot.CanUseSensors();
                break;
            }
        }
        const double Meters=FVector::Distance(Eye,ArmAim.Point)*.01;
        const FString Distance=!bFitted ? FString(TEXT("UNARMED")) : !bAvailable ? FString(TEXT("WEAPONS OFFLINE")) : ArmAim.Walker || ArmAim.bWorld ?
            FString::Printf(TEXT("%.0f  m"),Meters) : FString(TEXT("∞   m"));
        const FVector2D Anchor=bInnerSphereHUD && bTorsoVisible ? Torso : Arm;
        const float Offset=bInnerSphereHUD ? 43.f : 59.f;
        Label(Distance,FMath::Clamp(static_cast<float>(Anchor.X)+Offset,4.f,2*X-73),Anchor.Y-7,
            bAvailable?Phosphor:Selected,.79f);
    }
    const auto& Shot=Pilot.GetLastShot();
    const double Age=GetWorld()->GetTimeSeconds()-Shot.Time;
    if ((Pilot.ShowInspection() || S.bTelemetry) && Age<1.6 && Shot.bHitChassis && Shot.Victim.IsValid())
    {
        const auto Region = Shot.Damage.Region;
        const auto& HP = Shot.Victim->GetDamageModel().GetHealth(Region);
        const bool bTorsoSection = MechChassis::HasSeparateRearArmor(Region);
        const bool Rear = bTorsoSection && Shot.Facing == MechChassis::EArmorFacing::Rear;
        const FString Result = FString::Printf(TEXT("%s   %s %.1f   STRUCT %.1f"), SectionName(Region),
            Rear ? TEXT("REAR") : bTorsoSection ? TEXT("FRONT") : TEXT("ARMOR"),
            Rear ? HP.RearArmor : HP.FrontArmor, HP.Structure);
        CenteredLabel(Result,{X,Y+54},Selected,.73f);
    }
}

void ARangeHUD::DrawContacts(const APlayerController& PC, const ARangeWalker& Pilot, const ARangeGameMode* Range, float W, float H)
{
    // The 2017 target boxes: a marker, then brackets and range, then name and chassis, then health. Holding the target
    // overlay (Q) names every detected enemy, but its health still waits for its own scan. Q also shows every friendly
    // element with its card, even with the friendly icons hidden (PGI hotfix notes, 15 December 2016).
    const FSightProjection Projection{PC, {W*.5,H*.5}, Unit, Pilot.GetZoom(), Pilot.IsScopePanelShown()};
    const bool bOverlay=Pilot.GetSystems().bTargetOverlay;
    const auto NameCard=[this](const FVector2D& C,float CardY,const FString& Name,const TCHAR* Chassis,const FLinearColor& Color)
    {
        Rect(C.X+15,CardY-3,88,12,SightPlateColor);
        Rect(C.X+15,CardY+10,88,12,SightPlateColor);
        CenteredLabel(Name,{C.X+59,CardY+3},Color,.74f);
        CenteredLabel(Chassis,{C.X+59,CardY+16},Color,.67f);
    };
    const auto RangeCard=[this](const FVector2D& C,float CardY,double Meters,const FLinearColor& Color)
    {
        Rect(C.X-65,CardY+10,48,12,SightPlateColor);
        CenteredLabel(FString::Printf(TEXT("%.0f m"),Meters),{C.X-41,CardY+16},Color,.73f);
    };
    const auto HealthCard=[this](const FVector2D& C,float CardY,const ARangeWalker& Mech,const FLinearColor& Color)
    {
        Rect(C.X-65,CardY-3,48,12,SightPlateColor);
        CenteredLabel(FString::Printf(TEXT("%.0f%%"),Integrity(Mech)),{C.X-41,CardY+3},Color,.74f);
    };
    int32 Index=0;
    const auto* Duel = Cast<ARangeDuelWalker>(&Pilot);
    TArray<ARangeWalker*, TInlineAllocator<2>> Markers;
    if (Duel)
    {
        Markers.Append(Duel->VisibleContacts());
        if (Pilot.IsMissileLockHeld() && Pilot.GetSelectedContact()) Markers.AddUnique(Pilot.GetSelectedContact());
    }
    const TConstArrayView<ARangeWalker*> Contacts = Range ? Range->GetHostilesFor(Pilot) :
        TConstArrayView<ARangeWalker*>(Markers);
    for (const auto* Subject : Contacts)
    {
        const TCHAR Letter=ContactLetter(Duel, Subject, Index++);
        if (!Subject) continue;
        const bool HeldLock=Subject==Pilot.GetSelectedContact() && Pilot.IsMissileLockHeld();
        if (!HeldLock && !Pilot.TracksContact(Subject)) continue;
        const auto Loc=HeldLock?Pilot.GetHeldLockPosition():Subject->GetActorLocation();
        FVector2D C;
        double HH;
        if (!Projection.MechBounds(Loc, Subject->ActualHalfHeight(), C, HH)) continue;
        if (C.X<12 || C.X>W-12 || C.Y<30 || C.Y>H-21) continue;
        const double HW=FMath::Max(12.,HH*.89);
        const bool SelectedContact=Subject==Pilot.GetSelectedContact();
        const bool NearSight=FMath::Abs(C.X-W*.5)<W*.13 && FMath::Abs(C.Y-H*.5)<H*.23;
        const int Level = FMath::Max(SelectedContact ? FMath::Max(2, Pilot.GetContactInfoLevel()) : NearSight ? 2 : 1,
            bOverlay ? 3 : 0);
        const float Stroke=SelectedContact?1.75f:1.2f;
        if (Level >= 2 || HeldLock) for (int SX : {-1,1}) for (int SY : {-1,1})
        {
            const auto P=C+FVector2D(SX*HW,SY*HH);
            Line(P,P-FVector2D(SX*FMath::Min(HW*.5,10.),0),Hostile,Stroke);
            Line(P,P-FVector2D(0,SY*FMath::Min(HH*.5,10.)),Hostile,Stroke);
        }
        // A lock held through cover marks only where its contact was last confirmed: no card, range or health.
        if (HeldLock) continue;
        const float MarkerY=C.Y-HH-5;
        FillPoly({{C.X-5.5,MarkerY-9},{C.X+5.5,MarkerY-9},{C.X,MarkerY}},Hostile);
        const bool Detail=Level >= 3;
        const float CardY=FMath::Max(36.f,MarkerY-38);
        CenteredLabel(FString::Chr(Letter),{C.X,CardY+5},Hostile,1.02f);
        if (Detail)
        {
            const FString PilotName = Duel ? (Subject->GetPlayerState() ? Subject->GetPlayerState()->GetPlayerName() : TEXT("Pilot")) :
                Range->GetCanyonBattle() ? FString::Printf(TEXT("Enemy %d"),Index) :
                Range->GetHostiles().Num() > 2 ? FString::Printf(TEXT("Training pilot %d"),Index) :
                (Subject == Range->GetRangeTarget() ? TEXT("Range pilot") : TEXT("Flank pilot"));
            NameCard(C,CardY,PilotName,Subject->GetChassisLabel(),Hostile);
        }
        if (Level < 2) continue;
        RangeCard(C,CardY,FVector::Distance(Pilot.GetSightOrigin(),Loc)*.01,Hostile);
        if (Level >= 4) HealthCard(C,CardY,*Subject,Hostile);
    }
    // A team UAV is not marked persistently; held Q shows it where the range draws it, climbing from its release point.
    const auto& S=Pilot.GetSystems();
    if (bOverlay && S.bRig && S.UavLeft>0.f)
    {
        const float Up=FMath::Min(1.f,(RangeSensors::UavSeconds-S.UavLeft)*.55f);
        const FVector Uav=S.UavOrigin+FVector(0.,0.,FMath::Lerp(450.f,15000.f,Up));
        FVector2D C;
        if (Projection.Project(Uav,C) > 0.)
        {
            if (C.X>=12 && C.X<=W-12 && C.Y>=30 && C.Y<=H-21)
            {
                const TArray<FVector2D> Diamond={C+FVector2D(0,-6),C+FVector2D(6,0),C+FVector2D(0,6),C+FVector2D(-6,0)};
                for (int32 I=0;I<4;++I) Line(Diamond[I],Diamond[(I+1)%4],Lancemate,1.25f);
                const float CardY=FMath::Max(36.f,static_cast<float>(C.Y)-30.f);
                NameCard(C,CardY,TEXT("UAV"),*FString::Printf(TEXT("%.0f s"),S.UavLeft),Lancemate);
                RangeCard(C,CardY,FVector::Distance(Pilot.GetSightOrigin(),Uav)*.01,Lancemate);
            }
        }
    }
    if (!S.bFriendlyIcons && !bOverlay) return;
    // Friendly 'Mechs come from team data rather than sensors, so each is marked wherever it is on screen, with its
    // designation. Its full card appears while the sight is over it or the overlay is held.
    TArray<TPair<const ARangeWalker*,FString>,TInlineAllocator<3>> Allies;
    if (Range && Range->GetRangeFriendly()) Allies.Add({Range->GetRangeFriendly(),TEXT("Service pilot")});
    if (const auto* Battle = Range ? Range->GetCanyonBattle() : nullptr)
    {
        const int32 Team = Battle->TeamOf(&Pilot);
        int32 WingNumber = 0;
        for (const ARangeWalker* Wing : Battle->GetPilots())
        {
            if (!Wing || Wing == &Pilot || Battle->TeamOf(Wing) != Team) continue;
            Allies.Add({Wing,FString::Printf(TEXT("Wing %d"),++WingNumber)});
        }
    }
    const auto* Board = Duel ? GetWorld()->GetGameState<ARangeDuelGameState>() : nullptr;
    if (Board && Board->IsTeamMatch())
        for (TActorIterator<ARangeDuelWalker> It(GetWorld()); It; ++It)
            if (Board->AreAllies(&Pilot,*It)) Allies.Add({*It,It->GetPlayerState() ? It->GetPlayerState()->GetPlayerName() : FString(TEXT("Pilot"))});
    for (const auto& [Ally,Name] : Allies)
    {
        if (!IsValid(Ally) || Ally->GetDamageModel().IsMechDestroyed()) continue;
        const FVector Loc=Ally->GetActorLocation();
        FVector2D C;
        double HH;
        if (!Projection.MechBounds(Loc, Ally->ActualHalfHeight(), C, HH)) continue;
        if (C.X<12 || C.X>W-12 || C.Y<30 || C.Y>H-21) continue;
        const double HW=FMath::Max(12.,HH*.89);
        const double Meters=FVector::Distance(Pilot.GetSightOrigin(),Loc)*.01;
        FVector2D Aim;
        const bool Over=Projection.Project(Pilot.GetSightOrigin()+Pilot.GetSightDirection()*Meters*100.,Aim) > 0. &&
            FMath::Abs(Aim.X-C.X)<=HW && FMath::Abs(Aim.Y-C.Y)<=HH;
        const float MarkerY=C.Y-HH-5;
        FillPoly({{C.X-5.5,MarkerY-9},{C.X+5.5,MarkerY-9},{C.X,MarkerY}},Lancemate);
        const float CardY=FMath::Max(36.f,MarkerY-38);
        if (Board) CenteredLabel(FString::Chr(ContactLetter(Duel,Ally,0)),{C.X,CardY+5},Lancemate,1.02f);
        if (!Over && !bOverlay) continue;
        NameCard(C,CardY,Name,Ally->GetChassisLabel(),Lancemate);
        RangeCard(C,CardY,Meters,Lancemate);
        HealthCard(C,CardY,*Ally,Lancemate);
    }
}
