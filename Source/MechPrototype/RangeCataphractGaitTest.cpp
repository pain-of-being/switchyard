#include "RangeCataphractGait.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCataphractFootContactTest, "Switchyard.Cataphract.Gait",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCataphractFootContactTest::RunTest(const FString& Parameters)
{
    // October CTF-3D joint centres, converted to UE centimetres.
    const FVector RestHip(-.3, -250.4, 798.3), RestKnee(-219.6, -248.6, 551.6), RestAnkle(8.7, -247., 83.6);
    const FVector RestSoles[] = {FVector(8.7,-247.,0.), FVector(8.8,247.,0.)};
    const auto Height = [](const FVector& P) { return .05*P.X-.03*P.Y; };
    const auto Floor = [&Height](const FVector& Sole, const FVector& Forward)
    {
        const FQuat Rotation = FRotationMatrix::MakeFromZX(FVector(-.05,.03,1.).GetSafeNormal(), Forward).ToQuat();
        return FTransform(Rotation, FVector(Sole.X, Sole.Y, Height(Sole)));
    };
    const auto Position = [&Height](double T)
    {
        const double Yaw = 30.*FMath::Clamp(T-4.25, 0., 3.);
        FVector P(340.*FMath::Clamp(T-.5, 0., 2.5), -200.*FMath::Clamp(T-7.75, 0., 2.), 0.);
        P.Z = Height(P);
        return FTransform(FRotator(0.,Yaw,0.), P);
    };
    int32 ReferenceContacts = 0;
    for (int32 Rate : {30, 60, 120, 12, 0}) // Zero alternates short and long renders.
    {
        const FString Mode = Rate ? FString::Printf(TEXT("%d fps"), Rate) : TEXT("irregular frames");
        FCataphractGait Gait;
        int32 Contacts[2]{}, Counts[3]{};
        Gait.Advance(0., Position(0.), RestSoles, RestHip.Z, Floor, Contacts);
        double MaxDrift = 0., MaxRotation = 0., MaxSupportHeight = 0., MaxLift = 0., MaxLegLengthError = 0.;
        double MinSway = 0., MaxSway = 0.;
        bool bAlwaysSupported = true;
        double T = 0.;
        int32 FrameNumber = 0;
        while (T < 13.)
        {
            const double FrameTime = Rate ? 1./Rate : (FrameNumber++ % 2 ? 1./14. : 1./95.);
            const double Dt = FMath::Min(FrameTime, 13.-T);
            T += Dt;
            const FTransform Frame = Position(T);
            const bool PreviousSupport[] = {Gait.IsPlanted(0), Gait.IsPlanted(1)};
            const FTransform Previous[] = {Gait.Foot[0], Gait.Foot[1]};
            Gait.Advance(Dt, Frame, RestSoles, RestHip.Z, Floor, Contacts);
            bAlwaysSupported &= Gait.IsPlanted(0) || Gait.IsPlanted(1);
            Counts[T<4.25 ? 0 : (T<7.75 ? 1 : 2)] += Contacts[0]+Contacts[1];
            MinSway = FMath::Min(MinSway, Gait.BodyOffset.Y);
            MaxSway = FMath::Max(MaxSway, Gait.BodyOffset.Y);
            for (int32 I = 0; I < 2; ++I)
            {
                const FVector Sole = Gait.Foot[I].GetTranslation();
                const double Elevation = Sole.Z-Height(Sole);
                MaxLift = FMath::Max(MaxLift, Elevation);
                if (Gait.IsPlanted(I))
                {
                    MaxSupportHeight = FMath::Max(MaxSupportHeight, FMath::Abs(Elevation));
                    if (PreviousSupport[I] && !Contacts[I])
                    {
                        MaxDrift = FMath::Max(MaxDrift, FVector::Distance(Sole, Previous[I].GetTranslation()));
                        MaxRotation = FMath::Max(MaxRotation, Gait.Foot[I].GetRotation().AngularDistance(Previous[I].GetRotation()));
                    }
                }
            }
            const FVector Hip = RestHip+Gait.BodyOffset;
            const FVector Ankle = Frame.InverseTransformPosition(Gait.Foot[0].TransformPositionNoScale(FVector(0.,0.,RestAnkle.Z)));
            const FVector Knee = FCataphractGait::SolveKnee(RestHip, RestKnee, RestAnkle, Hip, Ankle);
            MaxLegLengthError = FMath::Max3(MaxLegLengthError,
                FMath::Abs(FVector::Distance(Hip,Knee)-FVector::Distance(RestHip,RestKnee)),
                FMath::Abs(FVector::Distance(Ankle,Knee)-FVector::Distance(RestAnkle,RestKnee)));
        }
        TestTrue(Mode+TEXT(" keeps a supporting leg"), bAlwaysSupported);
        TestTrue(Mode+TEXT(" locks tread position and heading throughout support"), MaxDrift < .001 && MaxRotation < .001);
        TestTrue(Mode+TEXT(" places both treads on the slope"), MaxSupportHeight < .001);
        TestTrue(Mode+TEXT(" clears and loads the swinging legs"), MaxLift > 35. && MinSway < -8. && MaxSway > 8.);
        TestTrue(Mode+TEXT(" preserves rigid upper and lower leg lengths"), MaxLegLengthError < .1);
        TestTrue(Mode+TEXT(" steps in forward travel, turning in place and reversing"), Counts[0]>=2 && Counts[1]>=2 && Counts[2]>=2);
        TestTrue(Mode+TEXT(" settles both legs and pelvis when stopped"),
            Gait.IsPlanted(0) && Gait.IsPlanted(1) && Gait.Weight < .001 && Gait.BodyOffset.Size() < .05);
        const int32 Total = Counts[0]+Counts[1]+Counts[2];
        if (ReferenceContacts)
            TestTrue(Mode+TEXT(" has consistent cadence"), FMath::Abs(Total-ReferenceContacts) <= 2);
        else ReferenceContacts = Total;
        AddInfo(FString::Printf(TEXT("%s: %d/%d/%d landings, %.6f cm planted drift, %.3f cm maximum lift, %.6f cm link error"),
            *Mode, Counts[0], Counts[1], Counts[2], MaxDrift, MaxLift, MaxLegLengthError));

        FTransform ResetFrame = Position(13.);
        ResetFrame.AddToTranslation(FVector(9000.,-1000.,480.));
        Gait.Advance(.02, ResetFrame, RestSoles, RestHip.Z, Floor, Contacts);
        TestTrue(Mode+TEXT(" teleports into double support without a footfall"),
            Gait.Weight==0. && Gait.IsPlanted(0) && Gait.IsPlanted(1) && Contacts[0]+Contacts[1]==0 &&
            FVector::Dist2D(Gait.Foot[0].GetLocation(), ResetFrame.TransformPosition(RestSoles[0])) < .001);
    }
    TestTrue(TEXT("two-link solution recovers the original backward knee at neutral"),
        FCataphractGait::SolveKnee(RestHip, RestKnee, RestAnkle, RestHip, RestAnkle).Equals(RestKnee,.001));
    return true;
}
#endif
