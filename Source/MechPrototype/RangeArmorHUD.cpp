#include "RangeHUD.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "RangeWalker.h"
#include "TextureResource.h"

namespace
{
using MechChassis::ERegion;

// A horizontal section through one plate. Each hand-authored profile is shared
// between both sides of the mech and both facings.
struct FArmorRow
{
    float Y;
    float Left;
    float Right;
};

using FArmorTriangles = TArray<FVector2D>;

void AddArmorQuad(FArmorTriangles& Out, FVector2D A, FVector2D B, FVector2D C, FVector2D D)
{
    Out.Append({A, B, C, A, C, D});
}

struct FArmorPlate
{
    FArmorTriangles Face;
    FArmorTriangles Rim;
    FArmorTriangles RearSilhouette;

    FArmorPlate() = default;
    FArmorPlate(TConstArrayView<FArmorRow> Rows)
    {
        TArray<FVector2D> Outline;
        const auto AppendCorner = [&](FVector2D P)
        {
            if (Outline.IsEmpty() || Outline.Last() != P)
            {
                Outline.Add(P);
            }
        };
        for (const FArmorRow& Row : Rows)
        {
            AppendCorner({Row.Right, Row.Y});
        }
        for (int32 I = Rows.Num() - 1; I >= 0; --I)
        {
            AppendCorner({Rows[I].Left, Rows[I].Y});
        }
        // The inset face and its rim leave a transparent keyline, so the scenery
        // behind the cockpit shows through even along the inside of each plate.
        TArray<FVector2D> Inward;
        TArray<FVector2D> Inset;
        TArray<double> Heights;
        for (int32 I = 0; I < Outline.Num(); ++I)
        {
            const FVector2D Into = (Outline[I] - Outline[(I + Outline.Num() - 1) % Outline.Num()]).GetSafeNormal();
            const FVector2D Away = (Outline[(I + 1) % Outline.Num()] - Outline[I]).GetSafeNormal();
            Inward.Emplace(FVector2D(-Into.Y - Away.Y, Into.X + Away.X)
                / FMath::Max(0.35, 1.0 + FVector2D::DotProduct(Into, Away)));
            Inset.Add(Outline[I] + Inward[I] * 2.8);
            Heights.Add(Inset.Last().Y);
        }
        for (int32 I = 0; I < Outline.Num(); ++I)
        {
            const int32 J = (I + 1) % Outline.Num();
            AddArmorQuad(Rim, Outline[I] - Inward[I] * 0.8, Outline[J] - Inward[J] * 0.8,
                Outline[J] + Inward[J] * 1.8, Outline[I] + Inward[I] * 1.8);
            AddArmorQuad(RearSilhouette, Outline[I] - Inward[I] * 0.55, Outline[J] - Inward[J] * 0.55,
                Outline[J] + Inward[J] * 0.68, Outline[I] + Inward[I] * 0.68);
        }

        // Triangulate between the heights of successive inset corners. The inset
        // shifts the two ends of a shoulder step by different amounts vertically.
        Heights.Sort();
        for (int32 I = 1; I < Heights.Num(); ++I)
        {
            const double Top = Heights[I - 1];
            const double Bottom = Heights[I];
            if (Bottom - Top < 0.0001)
            {
                continue;
            }
            const double Mid = (Top + Bottom) * 0.5;
            TArray<FVector2D, TInlineAllocator<4>> Crossings;
            for (int32 J = 0; J < Inset.Num(); ++J)
            {
                const FVector2D A = Inset[J], B = Inset[(J + 1) % Inset.Num()];
                if ((A.Y > Mid) != (B.Y > Mid))
                {
                    const double Slope = (B.X - A.X) / (B.Y - A.Y);
                    Crossings.Emplace(A.X + (Top - A.Y) * Slope, A.X + (Bottom - A.Y) * Slope);
                }
            }
            Crossings.Sort([](FVector2D A, FVector2D B) { return A.X + A.Y < B.X + B.Y; });
            for (int32 J = 1; J < Crossings.Num(); J += 2)
            {
                const FVector2D Left = Crossings[J - 1], Right = Crossings[J];
                AddArmorQuad(Face, {Left.X, Top}, {Right.X, Top}, {Right.Y, Bottom}, {Left.Y, Bottom});
            }
        }

    }
};

struct FArmorSilhouette
{
    FArmorPlate Cockpit;
    FArmorPlate CenterTorso;
    FArmorPlate SideTorso;
    FArmorPlate Arm;
    FArmorPlate Leg;
};

const FArmorSilhouette& GetArmorSilhouette()
{
    static constexpr FArmorRow Cockpit[] = {
        {1.f, -4.0f, 4.0f}, {2.6f, -5.6f, 5.6f}, {12.8f, -5.6f, 5.6f}
    };
    static constexpr FArmorRow CenterTorso[] = {
        {16.f, -5.7f, 5.7f}, {29.f, -5.7f, 5.7f}, {29.f, -11.8f, 11.8f},
        {32.5f, -11.8f, 11.8f}, {39.3f, -6.1f, 6.1f}, {52.2f, -6.1f, 6.1f}
    };
    static constexpr FArmorRow SideTorso[] = {
        {6.4f, 8.4f, 12.5f}, {7.6f, 8.4f, 19.2f}, {9.2f, 8.4f, 21.4f},
        {22.5f, 8.4f, 21.4f}, {27.2f, 8.4f, 16.1f}
    };
    static constexpr FArmorRow Arm[] = {
        {7.7f, 24.9f, 34.8f}, {10.1f, 24.9f, 40.4f}, {17.2f, 24.9f, 40.4f},
        {18.7f, 24.9f, 42.f}, {22.3f, 24.9f, 42.f}, {22.3f, 32.5f, 42.f},
        {30.8f, 32.5f, 42.f}, {32.2f, 32.5f, 43.2f}, {44.6f, 32.5f, 43.2f},
        {48.3f, 35.5f, 43.2f}, {50.7f, 35.5f, 43.2f}, {51.8f, 33.8f, 43.2f},
        {57.8f, 33.8f, 40.1f}, {61.2f, 35.1f, 38.4f}
    };
    static constexpr FArmorRow Leg[] = {
        {37.5f, 16.1f, 26.1f}, {39.2f, 13.5f, 29.2f}, {41.6f, 13.5f, 30.9f},
        {41.6f, 9.5f, 30.9f}, {51.0f, 9.5f, 30.9f}, {51.0f, 12.9f, 30.9f},
        {63.3f, 12.9f, 30.1f}, {63.3f, 15.f, 28.7f}, {65.7f, 15.f, 28.7f},
        {66.3f, 13.9f, 29.4f}, {78.1f, 14.3f, 28.8f}, {79.2f, 16.1f, 27.2f},
        {82.1f, 16.1f, 27.2f}, {83.2f, 15.2f, 28.1f}, {85.3f, 15.2f, 28.1f},
        {88.0f, 12.3f, 30.4f}, {90.3f, 9.6f, 34.6f}, {94.0f, 9.6f, 34.6f}
    };
    static const FArmorSilhouette Art{
        {Cockpit}, {CenterTorso}, {SideTorso}, {Arm}, {Leg}
    };
    return Art;
}

// The October HUD interpolates its damage palette before converting sRGB to display light.
FLinearColor HealthInk(float Fraction, bool bInner, float Pulse, bool bClan)
{
    if (Fraction <= 0.f) return FLinearColor::Transparent;
    FColor Color = bClan ? (bInner ? FColor(22,202,234) : FColor::Cyan) : FColor(231,196,107);
    if (Fraction < 1.f)
    {
        const FColor Mid(255,136,20);
        const FColor Low = Fraction < .5f ? FColor(235,6,6) : Mid;
        const FColor High = Fraction < .5f ? Mid : FColor(252,199,23);
        const float T = Fraction < .5f ? Fraction * 2.f : Fraction * 2.f - 1.f;
        const auto Channel = [T](uint8 A, uint8 B) { return static_cast<uint8>(FMath::Lerp(float(A), float(B), T)); };
        Color = FColor(Channel(Low.R,High.R), Channel(Low.G,High.G), Channel(Low.B,High.B));
    }
    FLinearColor Ink = FMath::Lerp(FLinearColor(Color), FLinearColor(FColor(204,0,51)), Pulse);
    Ink.A = Fraction >= 1.f ? .30f : 1.f;
    return Ink;
}
}

void ARangeHUD::DrawArmorPair(const ARangeWalker& Mech, FVector2D Origin, float Width, bool bTarget)
{
    if (!Canvas || !Canvas->DefaultTexture || Width <= 0.f)
    {
        return;
    }
    const FTextureResource* White = Canvas->DefaultTexture->GetResource();
    if (!White)
    {
        return;
    }
    const FArmorSilhouette& Art = GetArmorSilhouette();
    const auto& Damage = Mech.GetDamageModel();
    const bool bClan = !bInnerSphereHUD;
    const double Now = GetWorld()->GetTimeSeconds();
    const float Scale = Width / 216.f;
    const FLinearColor Letter(0.91f, 0.96f, 0.96f, 0.95f);
    const auto Point = [&](double X, double Y)
    {
        return Origin + FVector2D(X + 0.14 * (Y - 42.0), 7.2 + Y - 0.040 * (X - 8.0)) * Scale;
    };
    FCanvasTriangleItem Surface(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, White);
    Surface.BlendMode = SE_BLEND_Translucent;
    Surface.TriangleList.Reset(480);

    for (bool bRear : {false, true})
    {
        const double Center = bRear ? 152.0 : 49.0;
        const bool bLeftOnLeft = bRear || !bTarget;
        const auto DrawPlate = [&](const FArmorPlate& Plate, ERegion Region, double Hand)
        {
            const auto DrawLayer = [&](const FArmorTriangles& Layer, FLinearColor Color)
            {
                if (Color.A <= 0.f) return;
                Color.A *= InkOpacity;
                const auto Vertex = [&](const FVector2D& P) { return Point(Center + Hand * P.X, P.Y) * Unit; };
                for (int32 I = 0; I < Layer.Num(); I += 3)
                {
                    FCanvasUVTri& Tri = Surface.TriangleList.AddDefaulted_GetRef();
                    Tri.V0_Pos = Vertex(Layer[I]);
                    Tri.V1_Pos = Vertex(Layer[I + 1]);
                    Tri.V2_Pos = Vertex(Layer[I + 2]);
                    Tri.V0_Color = Tri.V1_Color = Tri.V2_Color = Color;
                    Tri.V0_UV = Tri.V1_UV = Tri.V2_UV = FVector2D::ZeroVector;
                }
            };
            const float Armor = Damage.GetArmorFraction(Region, bRear);
            const float Structure = Damage.GetStructureFraction(Region);
            if (bRear && !MechChassis::HasSeparateRearArmor(Region))
            {
                if (Armor > 0.f && Structure > 0.f) DrawLayer(Plate.RearSilhouette, {0.74f, 0.79f, 0.80f, 0.49f});
                return;
            }
            const auto Hit = Mech.GetSectionHitFlash(Region, bRear, Now);
            DrawLayer(Plate.Rim, HealthInk(Armor, false, Hit.Armor, bClan));
            DrawLayer(Plate.Face, HealthInk(Structure, true, Hit.Structure, bClan));
        };
        DrawPlate(Art.Cockpit, ERegion::Cockpit, 1);
        DrawPlate(Art.CenterTorso, ERegion::Hull, 1);
        const double LeftHand = bLeftOnLeft ? -1.0 : 1.0;
        DrawPlate(Art.SideTorso, ERegion::LeftTorso, LeftHand);
        DrawPlate(Art.SideTorso, ERegion::RightTorso, -LeftHand);
        DrawPlate(Art.Arm, ERegion::LeftArm, LeftHand);
        DrawPlate(Art.Arm, ERegion::RightArm, -LeftHand);
        DrawPlate(Art.Leg, ERegion::LeftLeg, LeftHand);
        DrawPlate(Art.Leg, ERegion::RightLeg, -LeftHand);
    }
    Canvas->DrawItem(Surface);

    for (bool bRear : {false, true})
    {
        const double Center = bRear ? 152.0 : 49.0;
        const bool bLeftOnLeft = bRear || !bTarget;
        CenteredLabel(bLeftOnLeft ? TEXT("L") : TEXT("R"), Point(Center - 43.5, 78.0), Letter, 0.88f * Scale);
        CenteredLabel(bLeftOnLeft ? TEXT("R") : TEXT("L"), Point(Center + 44.5, 78.0), Letter, 0.88f * Scale);
        CenteredLabel(bRear ? TEXT("Rear") : TEXT("Front"), Point(Center, 103.0), Letter, 0.73f * Scale);
    }
}
