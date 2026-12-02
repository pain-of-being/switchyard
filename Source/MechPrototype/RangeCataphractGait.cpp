#include "RangeCataphractGait.h"

namespace
{
double Ease(double T)
{
    T = FMath::Clamp(T, 0., 1.);
    return T*T*T*(10. + T*(-15. + 6.*T));
}
}

void FCataphractGait::Reset()
{
    *this = FCataphractGait();
}

void FCataphractGait::PlantBoth(const FTransform& Frame, TConstArrayView<FVector> RestSoles, FGroundQuery Ground)
{
    Reset();
    PreviousFrame = Frame;
    for (int32 I = 0; I < 2; ++I)
        Foot[I] = Ground(Frame.TransformPosition(RestSoles[I]), Frame.GetRotation().GetForwardVector());
    bInitialized = true;
}

void FCataphractGait::Advance(double Dt, const FTransform& Frame, TConstArrayView<FVector> RestSoles,
    double HipHeight, FGroundQuery Ground, int32 (&Landings)[2])
{
    Landings[0] = Landings[1] = 0;
    const FVector Delta = Frame.GetTranslation() - PreviousFrame.GetTranslation();
    const double Yaw = FMath::FindDeltaAngleDegrees(PreviousFrame.Rotator().Yaw, Frame.Rotator().Yaw);
    // A respawn, resize or discontinuous world correction must never drag the planted leg to the new chassis.
    if (!bInitialized || !Frame.GetScale3D().Equals(PreviousFrame.GetScale3D(), .001) ||
        Delta.Size() > HipHeight*1.4 || (Delta.Size() > HipHeight*.1 && Delta.Size() > FMath::Max(Dt, 0.)*2600.) ||
        FMath::Abs(Yaw) > 100. || (FMath::Abs(Yaw) > 12. && FMath::Abs(Yaw) > FMath::Max(Dt, 0.)*220.) || Dt > 3.)
    {
        PlantBoth(Frame, RestSoles, Ground);
        return;
    }
    if (Dt <= UE_SMALL_NUMBER) return;
    // Integrate contact boundaries between renders. Both speed and turning come from the actual mesh displacement.
    const int32 Parts = FMath::Max(1, FMath::CeilToInt(Dt*90. - 1.e-5));
    const FVector Velocity(Delta.X/Dt, Delta.Y/Dt, 0.);
    for (int32 I = 1; I <= Parts; ++I)
    {
        FTransform At;
        At.Blend(PreviousFrame, Frame, static_cast<double>(I)/Parts);
        Step(Dt/Parts, At, Velocity, Yaw/Dt, RestSoles, HipHeight, Ground, Landings);
    }
    PreviousFrame = Frame;
}

void FCataphractGait::Step(double Dt, const FTransform& Frame, const FVector& Velocity, double YawRate,
    TConstArrayView<FVector> RestSoles, double HipHeight, FGroundQuery Ground, int32 (&Landings)[2])
{
    constexpr double DoubleSupport = .085;
    const FVector Forward = Frame.GetRotation().GetForwardVector();
    const double Speed = Velocity.Size() + FMath::DegreesToRadians(FMath::Abs(YawRate))*FMath::Abs(RestSoles[0].Y)*Frame.GetScale3D().Y;
    const double Activity = FMath::Clamp(Speed/(HipHeight*.48), 0., 1.);
    const double Response = 1. - FMath::Exp(-8.*Dt);
    Weight += (Activity-Weight)*Response;
    SinceLanding += Dt;

    const auto Forecast = [&](int32 I, double Seconds)
    {
        const FQuat Turn(FVector::UpVector, FMath::DegreesToRadians(YawRate*Seconds));
        const FVector Sole = Frame.GetTranslation() + Velocity*Seconds + Turn.RotateVector(Frame.TransformVector(RestSoles[I]));
        return FTransform(Turn*Frame.GetRotation(), Sole);
    };
    const auto OnSurface = [&Ground](const FTransform& Goal)
    {
        return Ground(Goal.GetTranslation(), Goal.GetRotation().GetForwardVector());
    };
    double Balance = 0.;
    if (SwingLeg == INDEX_NONE)
    {
        const double StepTime = FMath::Lerp(.53, .39, Activity);
        const double Threshold = FMath::Clamp(Speed*(StepTime+DoubleSupport)*.5, HipHeight*.018, HipHeight*.18);
        double Need[2];
        for (int32 I = 0; I < 2; ++I)
        {
            const FVector Home = Frame.TransformPosition(RestSoles[I]);
            const double HeadingError = FMath::Abs(FMath::FindDeltaAngleDegrees(Foot[I].Rotator().Yaw, Frame.Rotator().Yaw));
            Need[I] = FMath::Max(FVector::Dist2D(Home, Foot[I].GetTranslation())/Threshold, HeadingError/9.);
        }
        int32 Candidate = NextLeg;
        if (Need[Candidate] < 1. && Need[1-Candidate] > Need[Candidate]) Candidate = 1-Candidate;
        const double SupportSide = RestSoles[1-Candidate].Y < 0. ? -1. : 1.;
        Balance = SupportSide * .35 * Ease((Need[Candidate]-.35)/.65) * Weight;
        if (Need[Candidate] >= 1. && SinceLanding >= DoubleSupport)
        {
            SwingLeg = Candidate;
            Takeoff = Foot[Candidate];
            Duration = StepTime;
            SwingTime = 0.;
            Landing = OnSurface(Forecast(Candidate, Duration + (Duration+DoubleSupport)*.5));
        }
    }
    if (SwingLeg != INDEX_NONE)
    {
        const int32 I = SwingLeg;
        SwingTime += Dt;
        const double U = FMath::Min(SwingTime/Duration, 1.);
        // Accommodate braking and bends early. The final approach is to a fixed surface contact.
        if (U < .65)
        {
            const FTransform Goal = Forecast(I, Duration-SwingTime + (Duration+DoubleSupport)*.5);
            FTransform Adjusted;
            Adjusted.Blend(Landing, Goal, 1. - FMath::Exp(-15.*Dt));
            // Query at the filtered XY. Blending two ground heights could leave the tread hovering over uneven ground.
            Landing = OnSurface(Adjusted);
        }
        const double Lift = FMath::Square(FMath::Sin(UE_DOUBLE_PI*U));
        const double Clearance = FMath::Clamp(FVector::Dist2D(Takeoff.GetTranslation(), Landing.GetTranslation())*.19,
            HipHeight*.021, HipHeight*.105);
        Foot[I].Blend(Takeoff, Landing, Ease(U));
        Foot[I].AddToTranslation(FVector::UpVector*(Clearance*Lift));
        const double ForeAft = FVector::DotProduct(Landing.GetTranslation()-Takeoff.GetTranslation(), Forward);
        const double ToeLift = 4.*Lift*FMath::Clamp(ForeAft/(HipHeight*.22), -1., 1.);
        Foot[I].SetRotation((Foot[I].GetRotation()*FQuat(FVector::RightVector, FMath::DegreesToRadians(-ToeLift))).GetNormalized());
        Swing[I] = Lift;
        Cycle = FMath::Fmod((I == 0 ? .5 : 0.) + .5*U, 1.);
        Balance = (RestSoles[1-I].Y < 0. ? -1. : 1.) * Lift;
        if (U >= 1.)
        {
            Foot[I] = Landing;
            Swing[I] = 0.;
            ++Landings[I];
            NextLeg = 1-I;
            SwingLeg = INDEX_NONE;
            SinceLanding = 0.;
        }
    }
    const FVector DesiredBody(0., HipHeight*.031*Balance, HipHeight*(.014*FMath::Abs(Balance) - .008*Weight));
    BodyOffset += (DesiredBody-BodyOffset)*Response;
}

FVector FCataphractGait::SolveKnee(const FVector& RestHip, const FVector& RestKnee, const FVector& RestAnkle,
    const FVector& Hip, const FVector& Ankle)
{
    const FVector Upper = RestKnee-RestHip;
    const double L1 = Upper.Size(), L2 = FVector::Distance(RestKnee, RestAnkle);
    const FVector Reach = Ankle-Hip;
    const FVector Along = Reach.GetSafeNormal(UE_SMALL_NUMBER, FVector::DownVector);
    const double D = FMath::Clamp(Reach.Size(), FMath::Max(.01, FMath::Abs(L1-L2)), L1+L2);
    const double Projection = (L1*L1-L2*L2+D*D)/(2.*D);
    const FQuat Align = FQuat::FindBetweenNormals((RestAnkle-RestHip).GetSafeNormal(), Along);
    const FVector Bend = FVector::VectorPlaneProject(Align.RotateVector(Upper), Along).GetSafeNormal();
    return Hip + Along*Projection + Bend*FMath::Sqrt(FMath::Max(0., L1*L1-Projection*Projection));
}
