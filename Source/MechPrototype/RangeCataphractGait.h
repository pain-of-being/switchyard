#pragma once

#include "CoreMinimal.h"

// Foot transforms are world-space sole contacts. Their X axis points along the tread and Z follows the ground.
class FCataphractGait
{
public:
    using FGroundQuery = TFunctionRef<FTransform(const FVector& Sole, const FVector& Forward)>;
    void Reset();
    void Advance(double Dt, const FTransform& Frame, TConstArrayView<FVector> RestSoles, double HipHeight,
        FGroundQuery Ground, int32 (&Landings)[2]);

    FTransform Foot[2];
    FVector BodyOffset = FVector::ZeroVector; // Chassis axes, cm.
    double Swing[2]{};
    double Weight = 0.;
    double Cycle = 0.;
    bool IsPlanted(int32 Side) const { return SwingLeg != Side; }
    bool IsInitialized() const { return bInitialized; }

    static FVector SolveKnee(const FVector& RestHip, const FVector& RestKnee, const FVector& RestAnkle,
        const FVector& Hip, const FVector& Ankle);

private:
    void PlantBoth(const FTransform& Frame, TConstArrayView<FVector> RestSoles, FGroundQuery Ground);
    void Step(double Dt, const FTransform& Frame, const FVector& Velocity, double YawRate, TConstArrayView<FVector> RestSoles,
        double HipHeight, FGroundQuery Ground, int32 (&Landings)[2]);

    FTransform PreviousFrame = FTransform::Identity;
    FTransform Takeoff = FTransform::Identity;
    FTransform Landing = FTransform::Identity;
    int32 SwingLeg = INDEX_NONE;
    int32 NextLeg = 0;
    double SwingTime = 0.;
    double Duration = .48;
    double SinceLanding = 1.;
    bool bInitialized = false;
};
