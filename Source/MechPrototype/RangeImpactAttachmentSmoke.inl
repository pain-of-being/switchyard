// Include at translation-unit scope in a development diagnostic. Run on Canyon with
// -SkipHangar -ExecCmds="sy.AuditImpactAttachment" -RangeShots="<private evidence directory>".
#if !UE_BUILD_SHIPPING
#include "RangeArena.h"
#include "RangeGameMode.h"
#include "RangeImpactFXComponent.h"
#include "RangeWalker.h"
#include "TimberWolfMeshComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DecalComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace RangeImpactAttachmentAudit
{
using MechChassis::ERegion;

class FFixture
{
    enum class EStep
    {
        Ready,
        Stage,
        Trigger,
        Arm,
        Torso,
        Camera,
        Freeze,
        Shown,
        Hidden,
        Next,
        FinishTake
    };
    EStep Step = EStep::Ready;
    UWorld *World = nullptr;
    ARangeGameMode *Game = nullptr;
    APlayerController *PC = nullptr;
    ARangeWalker *Pilot = nullptr;
    ARangeWalker *Target = nullptr;
    ACameraActor *Camera = nullptr;
    UPrimitiveComponent *Cliff = nullptr;
    UDecalComponent *Mark = nullptr;
    USceneComponent *Parent = nullptr;
    FName Socket;
    FTransform Relative, LastFrame;
    FVector Ray, Wall, NormalAtHit;
    double Deadline = FPlatformTime::Seconds() + 60., NextTime = 0., PreviousShot = 0., ArmorBefore = 0.;
    int32 Take = 0, Errors = 0;
    FString Folder;
    const TCHAR *Label() const { return Take == 0 ? TEXT("Armor") : Take == 1 ? TEXT("Gun") : TEXT("Cover"); }
    FTransform Frame() const
    {
        return Socket.IsNone() ? Parent->GetComponentTransform() : Parent->GetSocketTransform(Socket);
    }
    double Now() const { return FPlatformTime::Seconds(); }

    void Check(bool Good, const TCHAR *Description)
    {
        if (!Good) ++Errors;
        UE_LOG(LogTemp, Display, TEXT("Impact attachment | %s | %s | %s"), Label(), Good ? TEXT("PASS") : TEXT("FAIL"),
               Description);
    }
    void Advance(EStep State, double Delay = 0.)
    {
        Step = State;
        NextTime = Now() + Delay;
        Deadline = NextTime + 20.;
    }
    void Trigger(bool Down)
    {
        PC->InputKey(
            FInputKeyEventArgs::CreateSimulated(EKeys::One, Down ? IE_Pressed : IE_Released, Down ? 1.f : 0.f));
    }
    double Health() const
    {
        const auto &H = Target->GetDamageModel().GetHealth(ERegion::LeftArm);
        return H.FrontArmor + H.RearArmor + H.Structure;
    }
    bool Stop(const TCHAR *Reason = nullptr)
    {
        if (Reason) Check(false, Reason);
        if (PC) Trigger(false);
        if (World) UGameplayStatics::SetGamePaused(World, false);
        UE_LOG(LogTemp, Display, TEXT("Impact attachment %s | %d failed assertions"),
               Errors ? TEXT("FAILED") : TEXT("PASSED"), Errors);
        FPlatformMisc::RequestExitWithStatus(false, Errors ? 1 : 0);
        return false;
    }

    bool FindGround()
    {
        const FVector Eye = Pilot->GetSightOrigin();
        FHitResult Best;
        double Distance = 90000.;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ImpactAuditGround), true, Pilot);
        Query.AddIgnoredActor(Target);
        for (int32 Yaw = -180; Yaw < 180; Yaw += 2)
        {
            const FVector Direction = FRotator(0., Yaw, 0.).Vector();
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit, Eye, Eye + Direction * Distance, ECC_Visibility, Query)) continue;
            const auto *Actor = Hit.GetActor();
            const bool Ground =
                Actor && (Actor->ActorHasTag(TEXT("CanyonGround")) ||
                          (Actor == Game->GetArena() && Hit.GetComponent()->GetName() == TEXT("Bedrock")));
            if (!Ground || Hit.Distance < 9000. || Hit.ImpactNormal.Z > .8) continue;
            Distance = Hit.Distance;
            Best = Hit;
        }
        if (!Best.GetComponent()) return false;
        Pilot->SetActorRotation((Best.ImpactPoint - Eye).GetSafeNormal2D().Rotation());
        Ray = Pilot->GetSightDirection().GetSafeNormal();
        FHitResult Confirm;
        const FVector Start = Pilot->GetSightOrigin();
        if (!World->LineTraceSingleByChannel(Confirm, Start, Start + Ray * 100000., ECC_Visibility, Query) ||
            Confirm.GetComponent() != Best.GetComponent())
            return false;
        Wall = Confirm.ImpactPoint;
        Cliff = Confirm.GetComponent();
        UE_LOG(LogTemp, Display, TEXT("Impact attachment | Canyon ground %s | sight %.2f m | pilot %s"),
               *Cliff->GetPathName(), Confirm.Distance * .01, *Pilot->GetActorLocation().ToCompactString());
        return true;
    }

    bool TraceBody(const FVector &Start, const FVector &End, FTimberWolfSurfaceHit &Result) const
    {
        if (!Target->IntersectBody(Start, End, Result)) return false;
        // The rigid skin trace supplies the bone. Only separately fitted static meshes override its component.
        if (!Result.Surface) Result.Surface = Target->GetChassisMesh();
        return true;
    }

    bool Wanted(const FTimberWolfSurfaceHit &Body) const
    {
        if (Body.Region != ERegion::LeftArm || !Body.Surface) return false;
        return Take == 1 ? Body.Surface->IsA<UStaticMeshComponent>() : Body.Surface == Target->GetChassisMesh();
    }

    bool PlaceTarget()
    {
        const FVector Eye = Pilot->GetSightOrigin();
        const double Range = Take == 2 ? FVector::Dist(Eye, Wall) + 3500. : 4800.;
        const FVector Intended = Eye + Ray * Range;
        Target->SetActorLocationAndRotation(Intended - FVector(0, 0, 380), (-Ray).GetSafeNormal2D().Rotation(), false,
                                            nullptr, ETeleportType::TeleportPhysics);
        Target->GetChassisMesh()->Pose(0., 0., 0., 0., 0., 0., false, false);
        const FVector Center = Target->GetRegionCenter(ERegion::LeftArm);
        const FVector Side = FVector::CrossProduct(FVector::UpVector, Ray).GetSafeNormal();
        // Find an interior point on the rendered plates or on an actual fitted gun, seen from the pilot.
        FTimberWolfSurfaceHit Best;
        double Score = TNumericLimits<double>::Max();
        for (int32 H = -16; H <= 16; ++H)
            for (int32 V = -18; V <= 18; ++V)
            {
                const FVector Point = Center + Side * H * 15. + FVector::UpVector * V * 15.;
                FTimberWolfSurfaceHit Hit;
                if (!TraceBody(Point - Ray * 1800., Point + Ray * 1800., Hit) || !Wanted(Hit)) continue;
                const double Cos = -FVector::DotProduct(Hit.Normal, Ray);
                if (Cos < .38) continue;
                const double Rank = H * H + V * V + 35. * (1. - Cos);
                if (Rank < Score)
                {
                    Score = Rank;
                    Best = Hit;
                }
            }
        if (!Best.Surface) return false;
        Target->AddActorWorldOffset(Intended - Best.Point, false, nullptr, ETeleportType::TeleportPhysics);
        FTimberWolfSurfaceHit Body;
        const bool BodyFound = TraceBody(Eye, Eye + Ray * (Range + 2300.), Body) && Wanted(Body);
        const FRangeContact First = Game->TraceRange(Eye, Eye + Ray * (Range + 2300.), Pilot);
        const bool Order = Take == 2 ? First.bWorld && First.Surface == Cliff && !First.Walker
                                     : First.Walker == Target && First.Surface == Body.Surface;
        UE_LOG(LogTemp, Display,
               TEXT("Impact attachment | %s | unobstructed mesh ray %s/%s at %.2f m | first %s at %.2f m"), Label(),
               *GetNameSafe(Body.Surface), *Body.Bone.ToString(), FVector::Dist(Body.Point, Eye) * .01,
               *GetNameSafe(First.Surface), FVector::Dist(First.Point, Eye) * .01);
        return BodyFound && Order;
    }

    UDecalComponent *NearestMark(AActor *Owner, const FVector &Impact, USceneComponent *Surface, FName Bone) const
    {
        TInlineComponentArray<UDecalComponent *> Decals(Owner);
        UDecalComponent *Best = nullptr;
        double Error = 100.;
        for (auto *Decal : Decals)
        {
            if (!Decal->IsVisible() || Decal->GetAttachParent() != Surface || Decal->GetAttachSocketName() != Bone)
                continue;
            const double D = FVector::Dist(Decal->GetComponentLocation(), Impact);
            if (D < Error)
            {
                Best = Decal;
                Error = D;
            }
        }
        return Best;
    }

    bool Record()
    {
        const FRangeShot &Shot = Pilot->GetLastShot();
        const FVector Muzzle = Pilot->GetMuzzleLocation(Shot.Hardpoint);
        const FVector Direction = (Shot.Impact - Muzzle).GetSafeNormal();
        const FVector End = Shot.Impact + Direction * 5000.;
        if (Take == 2)
        {
            FHitResult First;
            const bool Covered = World->LineTraceSingleByChannel(
                                     First, Muzzle, End, ECC_Visibility,
                                     FCollisionQueryParams(SCENE_QUERY_STAT(ImpactAuditFirst), true, Pilot)) &&
                                 First.GetComponent() == Cliff;
            Check(Covered && Shot.bHitWorld && !Shot.Victim.IsValid() &&
                      FVector::Dist(First.ImpactPoint, Shot.Impact) < 2.,
                  TEXT("actual trigger struck the first terrain triangle from the firing muzzle"));
            UE_LOG(LogTemp, Display,
                   TEXT("Impact attachment | Cover | muzzle to first ground %.2f m | terrain hit error %.3f cm | arm "
                        "damage %.3f | arm marks %d"),
                   First.Distance * .01, FVector::Dist(First.ImpactPoint, Shot.Impact), ArmorBefore - Health(),
                   Target->GetImpactEffects()->GetActiveScorchCount());
            Check(FMath::Abs(ArmorBefore - Health()) < .001 && !Target->GetImpactEffects()->GetActiveScorchCount(),
                  TEXT("screened arm received neither damage nor a mark"));
            Parent = Cliff;
            Socket = NAME_None;
        }
        else
        {
            FTimberWolfSurfaceHit Body;
            const bool Landed = TraceBody(Muzzle, End, Body) && Wanted(Body) && Shot.Victim.Get() == Target &&
                                Shot.bHitChassis && Body.Bone == Shot.Bone &&
                                FVector::Dist(Body.Point, Shot.Impact) < 2.;
            Check(Landed,
                  TEXT("actual trigger and independent rendered-triangle trace agree on part, bone and hit point"));
            if (!Landed) return false;
            Parent = Body.Surface;
            Socket = Take == 0 ? Body.Bone : NAME_None;
        }
        Mark = NearestMark(Take == 2 ? Pilot : Target, Shot.Impact, Parent, Socket);
        if (!Mark) return false;
        auto *Primitive = Cast<UPrimitiveComponent>(Parent);
        Check(Primitive && Primitive->IsVisible() && Primitive->bReceivesDecals && Mark->GetDecalMaterial(),
              TEXT("projector is visible, has its material, and is attached to the struck component"));
        LastFrame = Frame();
        Relative = Mark->GetComponentTransform().GetRelativeTransform(LastFrame);
        NormalAtHit = LastFrame.InverseTransformVectorNoScale(Shot.Normal).GetSafeNormal();
        UE_LOG(LogTemp, Display,
               TEXT("Impact attachment | %s | trigger slot %d | decal %s | surface %s | receipt bone %s | attached "
                    "socket %s | local %s | quat %s | impact delta %.3f cm"),
               Label(), Shot.Hardpoint, *Mark->GetName(), *Parent->GetName(), *Shot.Bone.ToString(), *Socket.ToString(),
               *Relative.GetLocation().ToString(), *Relative.GetRotation().ToString(),
               FVector::Dist(Shot.Impact, Mark->GetComponentLocation()));
        return true;
    }

    void MeasurePose(const TCHAR *Stage)
    {
        const FTransform Current = Frame();
        const FTransform Expected = Relative * Current;
        const FTransform Actual = Mark->GetComponentTransform();
        const double Drift = FVector::Dist(Expected.GetLocation(), Actual.GetLocation());
        const double RotationDrift =
            FMath::RadiansToDegrees(Expected.GetRotation().AngularDistance(Actual.GetRotation()));
        const double Travel = FVector::Dist((Relative * LastFrame).GetLocation(), Expected.GetLocation());
        const auto Local = Actual.GetRelativeTransform(Current);
        const FVector Normal = Current.TransformVectorNoScale(NormalAtHit).GetSafeNormal();
        FTimberWolfSurfaceHit Triangle;
        const bool Under =
            TraceBody(Actual.GetLocation() + Normal * 10., Actual.GetLocation() - Normal * 10., Triangle) &&
            Triangle.Surface == Parent && (Socket.IsNone() || Triangle.Bone == Socket);
        const double Error = Under ? FVector::Dist(Triangle.Point, Actual.GetLocation()) : -1.;
        UE_LOG(LogTemp, Display,
               TEXT("Impact attachment | %s %s | frame travel %.3f cm | local %s | quat %s | position drift %.4f cm | "
                    "rotation drift %.5f deg | rendered triangle error %.4f cm"),
               Label(), Stage, Travel, *Local.GetLocation().ToString(), *Local.GetRotation().ToString(), Drift,
               RotationDrift, Error);
        Check(Travel > 5. && Drift < .5 && RotationDrift < .2 && Under && Error < 2.,
              TEXT("articulation moved the receiving triangle and carried the same live decal at its original local "
                   "transform"));
        LastFrame = Current;
    }

    bool SetCamera()
    {
        // Stock group one has two lasers. Isolate this actual projector so a mark from the
        // second emitter cannot mask its disappearance in the frozen-frame control.
        TInlineComponentArray<UDecalComponent *> Decals(Mark->GetOwner());
        for (auto *Other : Decals)
            if (Other != Mark) Other->SetVisibility(false);
        const FVector Focus = Mark->GetComponentLocation();
        const FVector Normal = Frame().TransformVectorNoScale(NormalAtHit).GetSafeNormal();
        FVector Tangent, Across;
        Normal.FindBestAxisVectors(Tangent, Across);
        bool Visible = false;
        for (const FVector &Look :
             {Normal, Normal + Tangent * .4, Normal - Tangent * .4, Normal + Across * .4, Normal - Across * .4})
        {
            const FVector Out = Look.GetSafeNormal();
            const FVector CameraPoint = Focus + Out * 230.;
            const auto First = Game->TraceRange(CameraPoint, Focus - Out * 8., Pilot);
            if (First.Surface != Parent || FVector::Dist(First.Point, Focus) > 2.) continue;
            Camera->SetActorLocationAndRotation(CameraPoint, (-Out).Rotation());
            Visible = true;
            break;
        }
        if (!Visible) return false;
        Camera->GetCameraComponent()->SetFieldOfView(42.f);
        PC->SetViewTarget(Camera);
        if (auto *HUD = PC->GetHUD()) HUD->bShowHUD = false;
        return true;
    }
    FString ImagePath(const TCHAR *Visibility) const
    {
        return Folder / FString::Printf(TEXT("%s-%s.png"), Label(), Visibility);
    }
    void Shot(const TCHAR *Visibility) const
    {
        FScreenshotRequest::RequestScreenshot(ImagePath(Visibility), false, false);
    }

    bool CheckVisiblePixels()
    {
        FImage Shown, Hidden;
        if (!FImageUtils::LoadImage(*ImagePath(TEXT("shown")), Shown) ||
            !FImageUtils::LoadImage(*ImagePath(TEXT("hidden")), Hidden) || Shown.Format != ERawImageFormat::BGRA8 ||
            Hidden.Format != ERawImageFormat::BGRA8 || Shown.SizeX != Hidden.SizeX || Shown.SizeY != Hidden.SizeY)
            return false;
        const FIntPoint Size(Shown.SizeX, Shown.SizeY);
        const auto ShownPixels = Shown.AsBGRA8(), HiddenPixels = Hidden.AsBGRA8();
        int32 Center = 0, Background = 0, Peak = 0;
        const double Radius = FMath::Min(Size.X, Size.Y);
        for (int32 Y = 0; Y < Size.Y; ++Y)
            for (int32 X = 0; X < Size.X; ++X)
            {
                const int32 Index = Y * Size.X + X;
                const FColor A = ShownPixels[Index], B = HiddenPixels[Index];
                const int32 Delta = FMath::Max3(FMath::Abs(int32(A.R) - B.R), FMath::Abs(int32(A.G) - B.G),
                                                FMath::Abs(int32(A.B) - B.B));
                const double D = FMath::Square(X - (Size.X - 1) * .5) + FMath::Square(Y - (Size.Y - 1) * .5);
                if (D < FMath::Square(Radius * .22))
                {
                    Peak = FMath::Max(Peak, Delta);
                    if (Delta >= 4) ++Center;
                }
                else if (D > FMath::Square(Radius * .34) && Delta >= 4)
                    ++Background;
            }
        UE_LOG(LogTemp, Display,
               TEXT("Impact attachment | %s | frozen visibility difference: %d marked pixels, %d background pixels, "
                    "peak %d/255"),
               Label(), Center, Background, Peak);
        return Center >= 15 && Peak >= 12 && Center > 10 * Background;
    }

  public:
    bool Tick(float)
    {
        if (Now() < NextTime) return true;
        if (Deadline && Now() > Deadline) return Stop(TEXT("fixture timed out awaiting its stated condition"));
        switch (Step)
        {
        case EStep::Ready:
            World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            Game = World ? World->GetAuthGameMode<ARangeGameMode>() : nullptr;
            PC = World ? World->GetFirstPlayerController() : nullptr;
            Pilot = PC ? Cast<ARangeWalker>(PC->GetPawn()) : nullptr;
            Target = Game ? Game->GetRangeTarget() : nullptr;
            if (!Target || !Pilot || World->GetTimeSeconds() < 1.) return true;
            if (World->GetPackage()->GetName() != TEXT("/Game/LocalPlaytests/CanyonNetwork2017") ||
                Pilot->IsDragonSlayer() || Target->IsDragonSlayer())
                return Stop(TEXT("fixture requires the existing October Canyon and two Timber Wolves"));
            FParse::Value(FCommandLine::Get(), TEXT("RangeShots="), Folder);
            if (Folder.IsEmpty()) Folder = FPaths::ProjectSavedDir() / TEXT("ImpactAttachment");
            IFileManager::Get().MakeDirectory(*Folder, true);
            Target->SetActorTickEnabled(false);
            Camera = World->SpawnActor<ACameraActor>();
            if (!Camera || !FindGround()) return Stop(TEXT("could not establish a clear lane to real Canyon terrain"));
            Advance(EStep::Stage, .1);
            break;
        case EStep::Stage:
            Target->FindComponentByClass<URangeImpactFXComponent>()->ClearEffects();
            Pilot->FindComponentByClass<URangeImpactFXComponent>()->ClearEffects();
            if (!PlaceTarget())
                return Stop(TEXT("fixture could not align the selected visible part along the real sight line"));
            ArmorBefore = Health();
            PreviousShot = Pilot->GetLastShot().Time;
            Trigger(true);
            Advance(EStep::Trigger);
            break;
        case EStep::Trigger:
            if (Pilot->GetLastShot().Time <= PreviousShot) break;
            Trigger(false);
            if (!Record()) return Stop(TEXT("shot did not produce a live projector on the expected mesh or socket"));
            if (Take == 2)
                Advance(EStep::Camera, 1.2);
            else
            {
                Target->GetChassisMesh()->Pose(0., 0., 12., 24., 0., 0., false, false);
                Advance(EStep::Arm, .1);
            }
            break;
        case EStep::Arm:
            MeasurePose(TEXT("arm"));
            Target->GetChassisMesh()->Pose(0., 36., 12., 24., 0., 0., false, false);
            Advance(EStep::Torso, .1);
            break;
        case EStep::Torso:
            MeasurePose(TEXT("torso"));
            Advance(EStep::Camera, 1.2);
            break;
        case EStep::Camera:
            if (!SetCamera()) return Stop(TEXT("camera could not see the actual marked triangle"));
            Advance(EStep::Freeze, .35);
            break;
        case EStep::Freeze:
        {
            const double ViewError =
                FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), Camera->GetActorLocation());
            FVector2D Screen;
            const bool Projected = PC->ProjectWorldLocationToScreen(Mark->GetComponentLocation(), Screen);
            int32 Width = 0, Height = 0;
            PC->GetViewportSize(Width, Height);
            UE_LOG(LogTemp, Display,
                   TEXT("Impact attachment | %s | live camera error %.2f cm | marked pixel %.1f, %.1f of %d x %d"),
                   Label(), ViewError, Screen.X, Screen.Y, Width, Height);
            if (ViewError > 1. || !Projected || FVector2D::Distance(Screen, FVector2D(Width * .5, Height * .5)) > 3. ||
                !Mark->IsVisible())
                return Stop(TEXT("capture must see the marked surface at screen center before freezing"));
            if (!UGameplayStatics::SetGamePaused(World, true))
                return Stop(TEXT("could not freeze the frame for the visibility control"));
            Advance(EStep::Shown, .2);
            break;
        }
        case EStep::Shown:
            Shot(TEXT("shown"));
            Advance(EStep::Hidden, .25);
            break;
        case EStep::Hidden:
            if (FScreenshotRequest::IsScreenshotRequested()) break;
            Mark->SetVisibility(false);
            Advance(EStep::Next, .3);
            break;
        case EStep::Next:
            Shot(TEXT("hidden"));
            Advance(EStep::FinishTake, .15);
            break;
        case EStep::FinishTake:
            if (FScreenshotRequest::IsScreenshotRequested() ||
                IFileManager::Get().FileSize(*ImagePath(TEXT("hidden"))) <= 0)
                break;
            Check(CheckVisiblePixels(),
                  TEXT("toggling only the struck projector changes visible pixels at its predicted position"));
            Mark->SetVisibility(true);
            UGameplayStatics::SetGamePaused(World, false);
            PC->SetViewTarget(Pilot);
            if (++Take == 3) return Stop();
            Advance(EStep::Stage, 1.5);
            break;
        }
        return true;
    }
};

static FAutoConsoleCommand Start(TEXT("sy.AuditImpactAttachment"),
                                 TEXT("Measure live Timber Wolf hit marks on 2017 Canyon."),
                                 FConsoleCommandDelegate::CreateLambda(
                                     []
                                     {
                                         // This command retains the fixture through the last screenshot.
                                         const auto Audit = MakeShared<FFixture>();
                                         FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
                                             [Audit](float Dt) { return Audit->Tick(Dt); }));
                                     }));
} // namespace RangeImpactAttachmentAudit
#endif
