#include "GameFramework/SpectatorPawn.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "TimerManager.h"

namespace
{
void CheckCanyonFreeFly(APlayerController& PC)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("CanyonFreeCameraCheck"))) return;

    struct FCheck
    {
        FTimerHandle Timer;
        int32 Phase = 0;
        FVector Start = FVector::ZeroVector, Direction = FVector::ZeroVector;
        FRotator BeforeLook = FRotator::ZeroRotator;
        double Forward = 0., Right = 0., Up = 0., Down = 0., Yaw = 0., Pitch = 0.;
    };
    const auto S = MakeShared<FCheck>();
    auto Step = FTimerDelegate::CreateWeakLambda(&PC, [&PC, S]()
    {
        if (!Cast<ASpectatorPawn>(PC.GetPawn()) || PC.GetViewTarget() != PC.GetPawn())
        {
            UE_LOG(LogTemp, Error, TEXT("CanyonFreeCameraCheck FAIL | spectator lost possession or view target"));
            PC.GetWorldTimerManager().ClearTimer(S->Timer);
            return;
        }
        FVector Eye;
        FRotator View;
        PC.GetPlayerViewPoint(Eye, View);
        auto Key = [&PC](const FKey& K, bool bPressed)
        {
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(K, bPressed ? IE_Pressed : IE_Released, bPressed ? 1.f : 0.f));
        };
        switch (S->Phase++)
        {
        case 0:
            S->Start = Eye;
            S->Direction = View.Vector();
            Key(EKeys::W, true);
            break;
        case 1:
            S->Forward = FVector::DotProduct(Eye - S->Start, S->Direction);
            Key(EKeys::W, false);
            break;
        case 2:
            S->Start = Eye;
            S->Direction = FRotationMatrix(View).GetUnitAxis(EAxis::Y);
            Key(EKeys::D, true);
            break;
        case 3:
            S->Right = FVector::DotProduct(Eye - S->Start, S->Direction);
            Key(EKeys::D, false);
            break;
        case 4:
            S->Start = Eye;
            Key(EKeys::E, true);
            break;
        case 5:
            S->Up = Eye.Z - S->Start.Z;
            Key(EKeys::E, false);
            break;
        case 6:
            S->Start = Eye;
            Key(EKeys::Q, true);
            break;
        case 7:
            S->Down = S->Start.Z - Eye.Z;
            Key(EKeys::Q, false);
            break;
        case 8:
            S->BeforeLook = View;
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseX, IE_Axis, 48.f, 1));
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseY, IE_Axis, 32.f, 1));
            break;
        case 9:
            S->Yaw = FMath::Abs(FMath::FindDeltaAngleDegrees(S->BeforeLook.Yaw, View.Yaw));
            S->Pitch = FMath::Abs(FMath::FindDeltaAngleDegrees(S->BeforeLook.Pitch, View.Pitch));
            S->BeforeLook = View;
            S->Start = Eye;
            break;
        default:
        {
            const double Drift = FVector::Distance(S->Start, Eye);
            const bool bGood = S->Forward > 25. && S->Right > 25. && S->Up > 25. && S->Down > 25.
                && S->Yaw > 0.25 && S->Pitch > 0.25 && Drift < 2. && S->BeforeLook.Equals(View, 0.1);
            UE_LOG(LogTemp, Display, TEXT("CanyonFreeCameraCheck %s | forward %.1f right %.1f up %.1f down %.1f cm | mouse yaw %.2f pitch %.2f deg | released drift %.2f cm"),
                bGood ? TEXT("PASS") : TEXT("FAIL"), S->Forward, S->Right, S->Up, S->Down, S->Yaw, S->Pitch, Drift);
            PC.GetWorldTimerManager().ClearTimer(S->Timer);
            break;
        }
        }
    });
    PC.GetWorldTimerManager().SetTimer(S->Timer, Step, 0.6f, true);
}
}
