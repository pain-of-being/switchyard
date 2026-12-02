// Isolated development diagnostic. Only the sy.AuditAirAim console command starts it.
#if !UE_BUILD_SHIPPING
#include "RangeGameMode.h"
#include "RangeWalker.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "SceneView.h"
#include "UnrealClient.h"

namespace AirAimAudit
{
const TCHAR* Phases[] = {TEXT("Ground"),TEXT("Rising"),TEXT("Coast"),TEXT("Apex"),TEXT("Descending"),TEXT("Braking")};
enum class EState { Start, Settle, Charge, WarmPPC, Approach, Emission, Flight, Finish };

struct FSample
{
    FVector Eye, Muzzle, Arm, Torso, Point, Other, DisplayAxis, RawPoint;
    FMatrix Projection;
    FIntRect Rect;
    double Time=0., Step=0., Vz=0., Height=0.;
    bool Ground=false, Jets=false;
};
FString Vec(const FVector& P) { return FString::Printf(TEXT("%.9f,%.9f,%.9f"), P.X,P.Y,P.Z); }
FString Pixel(const FVector2D& P) { return FString::Printf(TEXT("%.6f,%.6f"),P.X,P.Y); }

class FRun
{
    UWorld* World=nullptr;
    ARangeGameMode* Game=nullptr;
    APlayerController* PC=nullptr;
    ARangeWalker* Pilot=nullptr;
    UBoxComponent* Wall=nullptr;
    FString Folder, Kind;
    TArray<int32> Mounts, PulseMounts;
    FKey Trigger;
    EState State=EState::Start;
    bool bMixed=false, bPulsesPressed=false, bMixedContact=false, bFree=false, bGauss=false, bProjectile=false, bFeather=false, bPrePhoto=false, bHoldPhoto=false, bCutPhoto=false, bJetHeld=false, bCut=false, bPull=false, bDone=false;
    int32 Phase=0, CompletedPhases=0, Errors=0, BurnFrames=0, FlightSamples=0;
    double LastDt=0., PlaneX=0., RestZ=0., WaitUntil=0., Deadline=0., PreviousStart=0., Begin=0., Speed=0.;
    FString Rows, Heads, Angles, Photos, Scheduler, Optical;
    bool bFlightClock=false, bShortStep=false, bRestoreStep=false;
    double RegularStep=0., WarmEmission=-1.;
    FSample Launch;
    double Now() const { return World->GetTimeSeconds(); }
    void Key(const FKey& K, EInputEvent Event, double Value)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,Event,Value));
    }
    void SetJet(bool Down)
    {
        if (bJetHeld!=Down) { Key(EKeys::SpaceBar,Down?IE_Pressed:IE_Released,Down?1.:0.);bJetHeld=Down; }
    }
    void Next(EState To,double Timeout=8.) { State=To; Deadline=Now()+Timeout; }
    void Check(bool Good,const TCHAR* Msg)
    {
        if (!Good) { ++Errors; UE_LOG(LogTemp,Error,TEXT("AIR AIM | %s | %d | %s"),*Kind,Phase,Msg); }
    }
    void End(const TCHAR* Reason=nullptr)
    {
        if (bDone) return;
        if (Reason) Check(false,Reason);
        if(bRestoreStep)FApp::SetFixedDeltaTime(RegularStep);
        if (PC) { SetJet(false);Key(Trigger,IE_Released,0.); }
        if (!Folder.IsEmpty())
        {
            if(bProjectile)
            {
                Check(FFileHelper::SaveStringToFile(Scheduler,*(Folder/TEXT("scheduler.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("write weapon scheduler"));
                Check(FFileHelper::SaveStringToFile(Optical,*(Folder/TEXT("optical.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("write displayed projectile"));
            }
            Check(FFileHelper::SaveStringToFile(Photos,*(Folder/TEXT("photos.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("write photos.csv"));
            Check(FFileHelper::SaveStringToFile(Angles,*(Folder/TEXT("sights.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("write sights.csv"));
            Check(FFileHelper::SaveStringToFile(Rows,*(Folder/TEXT("shots.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("write shots.csv"));
            Check(FFileHelper::SaveStringToFile(Heads,*(Folder/TEXT("flight.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM),TEXT("write flight.csv"));
        }
        UE_LOG(LogTemp,Display,TEXT("Airborne aim audit %s | %s | arms %s | completed %d phases, %d setup/receipt errors"),
            Errors?TEXT("FAILED"):TEXT("PASSED"),*Kind,bFree?TEXT("unlocked"):TEXT("locked"),CompletedPhases,Errors);
        bDone=true;
        FPlatformMisc::RequestExitWithStatus(false,Errors?1:0);
    }
    UBoxComponent* Box(FName Name,FVector At,FVector Extent,bool Floor)
    {
        auto* Part=NewObject<UBoxComponent>(Game,Name);
        Part->SetBoxExtent(Extent);
        Part->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Part->SetCollisionObjectType(ECC_WorldStatic);
        Part->SetCollisionResponseToAllChannels(ECR_Ignore);
        Part->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
        if (Floor) Part->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
        Game->AddInstanceComponent(Part);
        Part->RegisterComponent();
        Part->SetWorldLocation(At);
        return Part;
    }
    void Start()
    {
        FParse::Value(FCommandLine::Get(),TEXT("AirFit="),Kind);
        FParse::Value(FCommandLine::Get(),TEXT("RangeShots="),Folder);
        if (Folder.IsEmpty()) { End(TEXT("an output directory is required")); return; }
        IFileManager::Get().MakeDirectory(*Folder,true);
        bFree=FParse::Param(FCommandLine::Get(),TEXT("AirFree"));
        bFlightClock=FParse::Param(FCommandLine::Get(),TEXT("AirFlightClock"));
        if(bFlightClock && (Kind!=TEXT("PPC") || bFree)) {End(TEXT("use the ordinary locked Victor PPC for the release-clock trial"));return;}
        bMixed=Kind==TEXT("Overlap");
        if(bMixed) Phase=1;
        bGauss=Kind==TEXT("Gauss");
        bProjectile=bMixed || bGauss || Kind==TEXT("PPC");
        const bool Torso=Kind==TEXT("TorsoLaser");
        if (!(bProjectile || Torso || Kind==TEXT("ArmLaser"))) { End(TEXT("unknown AirFit")); return; }
        const auto& Rack=Pilot->GetArsenal();
        const int Group=bGauss?2:Torso?3:1;
        const char* Id=bGauss?Armory::ISGaussRifle.Id:bProjectile?Armory::PPC.Id:Torso?Armory::MediumPulseLaser.Id:Armory::ERLargeLaser.Id;
        for (int I=0;I<static_cast<int>(TimberWolf::Hardpoints.size());I++)
        {
            const auto* W=Rack.GetLoadout().WeaponAt(I);
            if (bMixed && W && Armory::SameId(W->Id,Armory::ISMediumPulseLaser.Id) && Rack.Groups.Has(I,4)) PulseMounts.Add(I);
            if (W && Armory::SameId(W->Id,Id) && Rack.Groups.Has(I,Group)) { Mounts.Add(I);Speed=W->Projectile.MetersPerSecond; }
        }
        if(bMixed && PulseMounts.Num()!=2) {End(TEXT("both Victor right torso pulse lasers must be fitted to group 4"));return;}
        Trigger=bGauss?EKeys::Two:Torso?EKeys::Three:EKeys::One;
        if (Mounts.Num()!=(Kind==TEXT("ArmLaser")?2:1) || Pilot->IsDragonSlayer()!=bProjectile) { End(TEXT("fitted weapon ID, chassis or group mismatch")); return; }
        if (Pilot->IsArmLocked()==bFree) { Key(EKeys::G,IE_Pressed,1.);Key(EKeys::G,IE_Released,0.); }
        const FVector Actor=Pilot->GetActorLocation();
        // Center both controls and flight on a fixed instrumented lane above the existing Canyon.
        const FVector Floor(Actor.X,Actor.Y,Actor.Z+20000.);
        Box(TEXT("AirAimFloor"),Floor-FVector(0,0,60),FVector(6500,6500,60),true);
        PlaneX=Floor.X+28000.;
        Wall=Box(TEXT("AirAimPlane"),FVector(PlaneX+25.,Floor.Y,Floor.Z+1800.),FVector(25.,88000.,28000.),false);
        for(int I=-24;I<=24;++I)
        {
            const double Y=Floor.Y+I*1000.;
            DrawDebugLine(World,FVector(PlaneX-1.,Y,Floor.Z-12000.),FVector(PlaneX-1.,Y,Floor.Z+14000.),FColor(85,128,141),true,-1.f,0,6.f);
        }
        for(int I=-12;I<=14;++I)
        {
            const double Z=Floor.Z+I*1000.;
            DrawDebugLine(World,FVector(PlaneX-1.,Floor.Y-24000.,Z),FVector(PlaneX-1.,Floor.Y+24000.,Z),FColor(85,128,141),true,-1.f,0,6.f);
        }
        Pilot->SetActorLocationAndRotation(Floor+FVector(0,0,Pilot->ActualHalfHeight()+16.),FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
        Rows=TEXT("fit,mode,phase,kind,mount,receipt,t,hit_t,dt,ground,jets,vz_cm_s,height_cm,plane_x,speed_m_s,eye_x,eye_y,eye_z,muzzle_x,muzzle_y,muzzle_z,arm_x,arm_y,arm_z,torso_x,torso_y,torso_z,ret_x,ret_y,ret_z,other_x,other_y,other_z,hit_x,hit_y,hit_z,ret_u,ret_v,hit_u,hit_v,other_u,other_v,current_ret_x,current_ret_y,current_ret_z,display_x,display_y,display_z,raw_u,raw_v\n");
        Angles=TEXT("phase,t,age,ground,jets,vz,beam,arm_right_deg,arm_up_deg,torso_right_deg,torso_up_deg\n");
        Photos=TEXT("phase,label,t,arm_u,arm_v,torso_u,torso_v,raw_u,raw_v\n");
        Scheduler=TEXT("phase,world_end,world_dt,arsenal_end,last_start,last_emission,ready_at\n");
        Optical=TEXT("phase,release_frame,t,kind,x,y,z,quad_width_cm,tint_r,tint_g,tint_b,profile\n");
        Heads=TEXT("fit,mode,phase,mount,emission_t,t,head_x,head_y,head_z\n");
        WaitUntil=Now()+1.;Next(EState::Settle,10.);
    }
    bool FreeFor(int M) const
    {
        const auto R=Pilot->GetArsenal().GetLoadout().RegionForMount(M);
        return bFree && (R==MechChassis::ERegion::LeftArm || R==MechChassis::ERegion::RightArm);
    }
    FVector FiringAxis(bool Arm) const
    {
#if __has_include("RangeJetAim.h")
        return Pilot->GetFiringSightDirection(Arm);
#else
        return Arm?Pilot->GetWeaponAimDirection():Pilot->GetSightDirection();
#endif
    }
    FRangeContact HudContact(bool Arm) const
    {
#if __has_include("RangeJetAim.h")
        return Pilot->TraceSightRay(*Game,FiringAxis(Arm));
#else
        return Pilot->GetAimContact(*Game,Arm);
#endif
    }
    FVector2D Deflection(bool Arm) const
    {
        const FVector Raw=Arm?Pilot->GetWeaponAimDirection():Pilot->GetSightDirection();
        const FVector Local=Raw.Rotation().Quaternion().UnrotateVector(FiringAxis(Arm));
        return FVector2D(FMath::RadiansToDegrees(FMath::Atan2(Local.Y,Local.X)),FMath::RadiansToDegrees(FMath::Atan2(Local.Z,Local.X)));
    }
    void RecordSights()
    {
        const auto& Sys=Pilot->GetSystems();
        const auto A=Deflection(true),T=Deflection(false);
        const auto& Cycle=Pilot->GetArsenal().Cycles[bMixed?PulseMounts[0]:Mounts[0]];
        Angles+=FString::Printf(TEXT("%s,%.9f,%.9f,%d,%d,%.8f,%d,%.9f,%.9f,%.9f,%.9f\n"),Phases[Phase],Now(),Now()-Begin,
            int32(Sys.bGrounded),int32(Sys.bJets),Sys.VerticalSpeed,int32(Cycle.BurnLeft>0.),A.X,A.Y,T.X,T.Y);
    }
    FSample Sample(int Mount,double Dt)
    {
        FSample S;
        S.Time=Now();S.Step=Dt;
        const auto& Sys=Pilot->GetSystems();
        S.Vz=Sys.VerticalSpeed;S.Jets=Sys.bJets;S.Ground=Sys.bGrounded;S.Height=Pilot->GetActorLocation().Z-RestZ;
        S.Eye=Pilot->GetSightOrigin();S.Muzzle=Pilot->GetMuzzleLocation(Mount);
        S.Arm=Pilot->GetWeaponAimDirection();S.Torso=Pilot->GetSightDirection();
        S.DisplayAxis=FiringAxis(FreeFor(Mount));
        const auto Raw=FreeFor(Mount)?S.Arm:S.Torso;
        S.RawPoint=S.Eye+Raw*((PlaneX-S.Eye.X)/Raw.X);
        const auto Hit=HudContact(FreeFor(Mount));
        const auto Other=HudContact(!FreeFor(Mount));
        Check(Hit.Surface==Wall && Other.Surface==Wall,TEXT("both player reticles see the same fixed measuring plane"));
        S.Point=Hit.Point;S.Other=Other.Point;
        auto* Player=PC->GetLocalPlayer();
        FSceneViewProjectionData View;
        const bool Project=Player && Player->ViewportClient && Player->GetProjectionData(Player->ViewportClient->Viewport,View);
        Check(Project,TEXT("real cockpit projection available"));
        if(Project){S.Projection=View.ComputeViewProjectionMatrix();S.Rect=View.GetConstrainedViewRect();}
        return S;
    }
    FVector2D Screen(const FSample& S,const FVector& Point)
    {
        FVector2D P{};
        Check(FSceneView::ProjectWorldToScreen(Point,S.Rect,S.Projection,P),TEXT("shot is in front of cockpit camera"));
        return P;
    }
    void Row(const FSample& S,const FVector& Hit,int M,const TCHAR* Type,bool Receipt)
    {
        const auto ActualRet=HudContact(FreeFor(M)).Point;
        Rows+=FString::Printf(TEXT("%s,%s,%s,%s,%d,%d,%.9f,%.9f,%.9f,%d,%d,%.7f,%.7f,%.7f,%.7f,"),
            *Kind,bFree?TEXT("Free"):TEXT("Locked"),Phases[Phase],Type,M,Receipt?1:0,S.Time,Now(),S.Step,S.Ground?1:0,S.Jets?1:0,S.Vz,S.Height,PlaneX,Speed);
        Rows+=Vec(S.Eye)+TEXT(",")+Vec(S.Muzzle)+TEXT(",")+Vec(S.Arm)+TEXT(",")+Vec(S.Torso)+TEXT(",")+Vec(S.Point)+TEXT(",")+Vec(S.Other)+TEXT(",")+Vec(Hit)+TEXT(",");
        Rows+=Pixel(Screen(S,S.Point))+TEXT(",")+Pixel(Screen(S,Hit))+TEXT(",")+Pixel(Screen(S,S.Other))+TEXT(",")+Vec(ActualRet)+TEXT(",")+Vec(S.DisplayAxis)+TEXT(",")+Pixel(Screen(S,S.RawPoint))+TEXT("\n");
    }
    void PhaseDone()
    {
        SetJet(false);Key(Trigger,IE_Released,0.);
        ++CompletedPhases;
        Phase=(bMixed || bFlightClock)?6:Phase+1;
        if(Phase==6) {WaitUntil=Now()+.15;Next(EState::Finish);return;}
        WaitUntil=Now()+.75;Next(EState::Settle,22.);
    }
    void ApplySweep()
    {
        if (bFree) Key(EKeys::MouseX,IE_Axis,(Phase%2?-1.:1.)*13200.*LastDt);
    }
    void Fire()
    {
        PreviousStart=Pilot->GetArsenal().Cycles[Mounts[0]].LastStart;
        bPull=!bGauss;Key(Trigger,bGauss?IE_Released:IE_Pressed,bGauss?0.:1.);Next(EState::Emission,.75);
    }
    void CheckPhase(const FSample& S)
    {
        const bool Good=Phase==0 ? S.Ground && !S.Jets && FMath::Abs(S.Vz)<2. :
            Phase==1 ? !S.Ground && S.Jets && S.Vz>350. :
            Phase==2 ? !S.Ground && !S.Jets && S.Vz>300. :
            Phase==3 ? !S.Ground && !S.Jets && FMath::Abs(S.Vz)<105. :
            Phase==4 ? !S.Ground && !S.Jets && S.Vz< -300. :
                       !S.Ground && S.Jets && S.Vz< -180.;
        Check(Good,TEXT("weapon really fired in the requested flight phase"));
        if(bFree) Check(FVector::Dist(S.Other,S.Point)>180.,TEXT("unlocked arm and torso reticles are measurably separated"));
    }
    void Photo(const TCHAR* Label, const FSample& S)
    {
        if (!FParse::Param(FCommandLine::Get(),TEXT("AirAimPhotos"))) return;
        const FString Name=FString(Phases[Phase])+TEXT("-")+Label;
        const bool Arm=FreeFor(Mounts[0]);
        const auto ArmPx=Screen(S,Arm?S.Point:S.Other);
        const auto TorsoPx=Screen(S,Arm?S.Other:S.Point);
        Photos+=FString::Printf(TEXT("%s,%s,%.9f,"),Phases[Phase],Label,Now())+
            Pixel(ArmPx)+TEXT(",")+Pixel(TorsoPx)+TEXT(",")+Pixel(Screen(S,S.RawPoint))+TEXT("\n");
        FScreenshotRequest::RequestScreenshot(Folder/(Name+TEXT(".png")),false,false);
    }
    bool MixedBeams(double Dt)
    {
        int32 Count=0;
        for(const int32 M:PulseMounts)
        {
            FVector Origin,Tip;
            if(!Pilot->GetActiveBeamSegment(M,Origin,Tip))continue;
            const auto SampleNow=Sample(M,Dt);
            Check(Origin.Equals(SampleNow.Muzzle,.1),TEXT("Victor pulse starts at its posed torso socket"));
            const auto& Last=Pilot->GetLastShot();
            const bool Receipt=Last.Hardpoint==M && FMath::Abs(Last.Time-Now())<.001 && Last.bHitWorld;
            if(Receipt)Check(FVector::Dist(Tip,Last.Impact)<.1,TEXT("Victor pulse contact matches visible end"));
            Row(SampleNow,Tip,M,TEXT("MixedBeam"),Receipt);
            ++Count;
        }
        Check(Count==0 || Count==2,TEXT("the two fitted Victor pulse beams overlap"));
        if(Count==2 && bPulsesPressed && BurnFrames++==0)Key(EKeys::Four,IE_Released,0.);
        return Count==2;
    }
    void RecordOpticalHead()
    {
        const auto* Batch=FindObject<UInstancedStaticMeshComponent>(Pilot,TEXT("WeaponFlightGlowAndSmoke"));
        if(!Batch || Batch->NumCustomDataFloats<5)return;
        for(int32 I=0;I<Batch->GetInstanceCount();++I)
        {
            const int32 N=I*Batch->NumCustomDataFloats;
            const auto& Data=Batch->PerInstanceSMCustomData;
            if(!Data.IsValidIndex(N+4))continue;
            // Gauss has a point glow on its true tip; its profile-4 halo is on the back of the slug.
            // The PPC's profile-3 quad is centered slightly behind its tip. Measure that quad as drawn.
            const bool SlugTip=bGauss && Data[N+4]==0.f && FMath::IsNearlyEqual(Data[N],7.f) &&
                FMath::IsNearlyEqual(Data[N+1],6.8f) && FMath::IsNearlyEqual(Data[N+2],4.f);
            if(!SlugTip && (bGauss || Data[N+4]!=3.f))continue;
            FTransform T;
            if(!Batch->GetInstanceTransform(I,T,true))continue;
            Optical+=FString::Printf(TEXT("%s,%.9f,%.9f,%s,"),Phases[Phase],Launch.Time,Now(),
                SlugTip?TEXT("GaussTip"):TEXT("PPCHalo"))+Vec(T.GetLocation())+
                FString::Printf(TEXT(",%.9f,%.6f,%.6f,%.6f,%.6f\n"),T.GetScale3D().X*100.,Data[N],Data[N+1],Data[N+2],Data[N+4]);
        }
    }
    void FlightHead(int M)
    {
        const auto* Batch=FindObject<UInstancedStaticMeshComponent>(Pilot,TEXT("WeaponFlightGlowAndSmoke"));
        if(!Batch)return;
        for (int I=0;I<Batch->GetInstanceCount();++I)
        {
            const int N=I*Batch->NumCustomDataFloats+4;
            if(!Batch->PerInstanceSMCustomData.IsValidIndex(N) || Batch->PerInstanceSMCustomData[N]!=(bGauss?4.f:3.f))continue;
            FTransform T;
            if(Batch->GetInstanceTransform(I,T,true))
            {
                const auto Center=T.GetLocation();
                Heads+=FString::Printf(TEXT("%s,%s,%s,%d,%.9f,%.9f,"),*Kind,bFree?TEXT("Free"):TEXT("Locked"),Phases[Phase],M,Launch.Time,Now())+Vec(Center)+TEXT("\n");
                ++FlightSamples;return;
            }
        }
    }
public:
    void Tick(UWorld* W,ELevelTick,float Dt)
    {
        if (bDone || !W || !W->IsGameWorld() || (World && World!=W)) return;
        if(!World)
        {
            PC=W->GetFirstPlayerController(); Game=W->GetAuthGameMode<ARangeGameMode>();Pilot=PC?Cast<ARangeWalker>(PC->GetPawn()):nullptr;
            if(!Game || !Pilot || W->GetTimeSeconds()<.85f)return;
            World=W;Start();return;
        }
        if(Now()>Deadline) {UE_LOG(LogTemp,Error,TEXT("AIR AIM timeout | state %d | vz %.3f | fuel %.3f"),int32(State),Pilot->GetSystems().VerticalSpeed,Pilot->GetSystems().Fuel);End(TEXT("bounded game-time wait expired"));return;}
        LastDt=Dt;
        const auto& Sys=Pilot->GetSystems();
        const auto& Rack=Pilot->GetArsenal();
        const auto& Instrumented=Rack.Cycles[Mounts[0]];
        if(bProjectile && State!=EState::Finish)
            Scheduler+=FString::Printf(TEXT("%s,%.9f,%.9f,%.12f,%.12f,%.12f,%.12f\n"),Phases[Phase],
                Now(),double(Dt),Rack.Time,Instrumented.LastStart,Instrumented.LastEmission,Instrumented.ReadyAt);
        const bool IsRecording=State==EState::Approach || State==EState::Emission || State==EState::Flight;
        if(IsRecording)RecordSights();
        const bool MixedActive=IsRecording && bMixed && MixedBeams(Dt);
        if(State==EState::Settle)
        {
            const auto& Cycle=Rack.Cycles[Mounts[0]];
            if(Now()<WaitUntil || !Sys.bGrounded || Sys.Fuel<.72 || Rack.Time<Cycle.ReadyAt+.12 || Rack.Shutdown)return;
            Check(Pilot->IsArmLocked()!=bFree,TEXT("actual pilot arm lock matches requested mode"));
            RestZ=Pilot->GetActorLocation().Z;Begin=Now();bCut=false;bPull=false;bFeather=false;bPrePhoto=false;bHoldPhoto=false;bCutPhoto=false;BurnFrames=0;FlightSamples=0;
            if(bFlightClock)
            {
                RegularStep=FApp::GetFixedDeltaTime();
                Check(FMath::Abs(RegularStep-1./30.)<1.e-6,TEXT("release-clock trial starts at 30 Hz"));
                WarmEmission=Cycle.LastStart;
                // Hold the normal trigger over its entire real cooldown. Its end is observable before
                // discharge. A single short frame during recycle moves the following 30 Hz boundary.
                Key(Trigger,IE_Pressed,1.);Next(EState::WarmPPC,10.);return;
            }
            if(bGauss) { Key(Trigger,IE_Pressed,1.);Next(EState::Charge,2.);return; }
            if(Phase>0) SetJet(true);
            Next(EState::Approach,4.);return;
        }
        if(State==EState::WarmPPC)
        {
            if(Instrumented.LastStart<=WarmEmission)return;
            if(!bShortStep && Rack.Time-Instrumented.LastStart>.5)
            {
                bShortStep=true;bRestoreStep=true;FApp::SetFixedDeltaTime(1./120.);return;
            }
            if(!bRestoreStep)return;
            Check(FMath::Abs(double(Dt)-1./120.)<1.e-6,TEXT("observed the short frame during PPC recycle"));
            FApp::SetFixedDeltaTime(RegularStep);bRestoreStep=false;
            PreviousStart=Instrumented.LastStart;bPull=true;Next(EState::Emission,8.);return;
        }
        if(State==EState::Charge)
        {
            if(!Rack.Cycles[Mounts[0]].bAtFullCharge)return;
            Begin=Now();if(Phase>0)SetJet(true);Next(EState::Approach,4.);return;
        }
        if(State==EState::Approach)
        {
            const double V=Sys.VerticalSpeed;
            if(Phase==0) {ApplySweep();if(Now()-Begin>=.14)Fire();}
            else if(Phase==1)
            {
                if(!bPrePhoto && V>205.) {Photo(TEXT("Pre"),Sample(Mounts[0],Dt));bPrePhoto=true;}
                if(V>325.)ApplySweep();
                if(bMixed)
                {
                    if(!bPulsesPressed && V>300.) {Key(EKeys::Four,IE_Pressed,1.);bPulsesPressed=true;}
                    if(MixedActive && Rack.Time-Rack.Cycles[PulseMounts[0]].LastStart>=.20)Fire();
                }
                else if(V>545.)Fire();
            }
            else
            {
                if(Phase==2 && V>685.) ApplySweep();
                if(!bCut && V>=920.) {SetJet(false);bCut=true;}
                if(!bCut || (Sys.bJets && !bFeather))return;
                if(Phase==2) {if(V>300.)Fire();}
                else if(Phase==3) {if(V<610.)ApplySweep();if(V<=1.5*3630.*Dt)Fire();}
                else
                {
                    if(V<60.)ApplySweep();
                    if(Phase==4 && V< -470.)Fire();
                    if(Phase==5 && !bFeather && V< -570.) { SetJet(true);bFeather=true; }
                    else if(Phase==5 && bFeather && Sys.bJets && V< -240.)Fire();
                }
            }
            return;
        }
        if(State==EState::Emission)
        {
            if(Rack.Cycles[Mounts[0]].LastStart<=PreviousStart)return;
            if(bPull) {Key(Trigger,IE_Released,0.);bPull=false;}
            Launch=Sample(Mounts[0],Dt);CheckPhase(Launch);if(bMixed)Check(MixedActive,TEXT("PPC leaves during both real pulse burns"));Photo(TEXT("Fire"),Launch);Next(EState::Flight,4.);
        }
        if(State==EState::Flight)
        {
            const auto& Receipt=Pilot->GetLastShot();
            const double Age=Now()-Launch.Time;
            if(Phase==1 && !bProjectile && Age>.08)
            {
                if(bFree && Age<.23)Key(EKeys::MouseY,IE_Axis,1700.*LastDt);
                if(!bHoldPhoto && Sys.bJets && Age>.21) {Photo(TEXT("Hold"),Sample(Mounts[0],Dt));bHoldPhoto=true;}
                if(!bCutPhoto && !Sys.bJets) {Photo(TEXT("Cut"),Sample(Mounts[0],Dt));bCutPhoto=true;}
            }
            if(bMixed && !bCutPhoto && !Sys.bJets)
            {
                Check(MixedActive,TEXT("cut restores aim during both real pulse beams"));
                Photo(TEXT("Cut"),Sample(Mounts[0],Dt));bCutPhoto=true;
            }
            if(bJetHeld && Now()-Launch.Time>(bProjectile?.04:(Kind==TEXT("ArmLaser")?.56:.34)))SetJet(false);
            if(bProjectile)
            {
                RecordOpticalHead();
                FlightHead(Mounts[0]);
                if(!bMixedContact && Receipt.Hardpoint==Mounts[0] && Receipt.Time>=Launch.Time-.0001 && Receipt.bHitWorld)
                {
                    Check(FlightSamples>=2,TEXT("at least two rendered projectile samples preceded impact"));
                    Row(Launch,Receipt.Impact,Mounts[0],bGauss?TEXT("Gauss"):TEXT("PPC"),true);
                    if(bMixed) {bMixedContact=true;Photo(TEXT("Arrival"),Sample(Mounts[0],Dt));}
                    else PhaseDone();
                }
                if(bMixedContact && !MixedActive)PhaseDone();
            }
            else
            {
                bool Active=false;
                for(int M:Mounts)
                {
                    FVector Start,EndPoint;
                    if(!Pilot->GetActiveBeamSegment(M,Start,EndPoint))continue;
                    Active=true;
                    const auto S=Sample(M,Dt);
                    Check(Start.Equals(S.Muzzle,.1),TEXT("actual fitted beam begins at the posed muzzle"));
                    const bool Got=Receipt.Hardpoint==M && FMath::Abs(Receipt.Time-Now())<.001 && Receipt.bHitWorld;
                    if(Got)Check(FVector::Dist(Receipt.Impact,EndPoint)<.1,TEXT("real laser strike coincides with the rendered beam end"));
                    Row(S,EndPoint,M,BurnFrames?TEXT("Burn"):TEXT("Laser"),Got);
                }
                if(Active)++BurnFrames;
                else if(BurnFrames>0)PhaseDone();
            }
            return;
        }
        if(State==EState::Finish && Now()>=WaitUntil)End();
    }
};
static FAutoConsoleCommand Command(TEXT("sy.AuditAirAim"),TEXT("Measure real fitted shots against both cockpit sights over a jump."),
 FConsoleCommandDelegate::CreateLambda([]()
 {
    const auto Run=MakeShared<FRun>();
    FWorldDelegates::OnWorldPostActorTick.AddLambda([Run](UWorld* W,ELevelTick T,float D){Run->Tick(W,T,D);});
 }));
}
#endif
