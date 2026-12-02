#pragma once
#include "RangeWalker.h"
#include "RangeDuelHistory.h"
#include "RangeDuelDisplay.h"
#include "RangeDuelWalker.generated.h"

class ARangeDuelGameMode;

USTRUCT()
struct FRangeDuelInput
{
    GENERATED_BODY()
    UPROPERTY() int32 Seq = 0;
    UPROPERTY() float ViewTime = 0.f;
    UPROPERTY() FRangeDuelPeerViews Views;
    UPROPERTY() TWeakObjectPtr<ARangeDuelWalker> Tracked;
    UPROPERTY() int32 SelectionCommand = 0;
    UPROPERTY() float AimYaw = 0.f;
    UPROPERTY() float AimPitch = 0.f;
    UPROPERTY() int8 Drive = 0;
    UPROPERTY() int8 Turn = 0;
    UPROPERTY() uint8 Held = 0;
    UPROPERTY() uint8 Pressed = 0;
    UPROPERTY() uint8 Flags = 0;
};

USTRUCT()
struct FRangeDuelJoint
{
    GENERATED_BODY()
    UPROPERTY() FVector_NetQuantize10 Position;
    UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
};

USTRUCT()
struct FRangeDuelPose
{
    GENERATED_BODY()
    UPROPERTY() float Time = 0.f;
    UPROPERTY() int32 Ack = 0;
    UPROPERTY() FVector_NetQuantize10 Position;
    UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
    UPROPERTY() float TorsoYaw = 0.f;
    UPROPERTY() float TorsoPitch = 0.f;
    UPROPERTY() float ArmYaw = 0.f;
    UPROPERTY() float ArmPitch = 0.f;
    UPROPERTY() float Speed = 0.f;
    UPROPERTY() float AirTravelYaw = 0.f;
    UPROPERTY() float Throttle = 0.f;
    UPROPERTY() float Vertical = 0.f;
    UPROPERTY() float Fuel = 1.f;
    UPROPERTY() bool Ground = false;
    UPROPERTY() bool Jets = false;
    UPROPERTY() FRotator FootTilt = FRotator::ZeroRotator;
    UPROPERTY() TArray<FRangeDuelJoint> Joints;
    UPROPERTY() FRangeDuelSnapshot Snapshot;
};

USTRUCT()
struct FRangeDuelFlight
{
    GENERATED_BODY()
    UPROPERTY() FVector_NetQuantize10 Tip;
    UPROPERTY() FVector_NetQuantizeNormal Axis;
    UPROPERTY() float Distance = 0.f;
    UPROPERTY() uint8 Mount = 0;
    UPROPERTY() bool Missile = false;
    UPROPERTY() int32 Release = 0;
};

USTRUCT()
struct FRangeDuelBarrel
{
    GENERATED_BODY()
    UPROPERTY() int32 Mount = 0;
    UPROPERTY() int32 Serial = 0;
    UPROPERTY() FVector_NetQuantize10 End;
    UPROPERTY() bool Beam = false;
    UPROPERTY() bool bLastRound = false;
};

USTRUCT()
struct FRangeDuelImpact
{
    GENERATED_BODY()
    UPROPERTY() FVector_NetQuantize10 Point;
    UPROPERTY() FVector_NetQuantizeNormal Normal;
    UPROPERTY() FName Bone;
    UPROPERTY() int8 Module = -1;
    UPROPERTY() uint8 Mount = 0;
    UPROPERTY() bool OnArmor = false;
    UPROPERTY() bool ContinueBurn = false;
    UPROPERTY() int32 Release = 0;
};

// A hostile hit that damaged the receiving pilot's mech, as the host forwards it to that pilot (RangeIncomingHits.cpp).
USTRUCT()
struct FRangeIncomingHit
{
    GENERATED_BODY()
    UPROPERTY() FVector_NetQuantizeNormal Travel;
    UPROPERTY() float Impulse = 0.f;
    UPROPERTY() uint8 Weapon = 0; // Armory::Catalogue index of the hardest-hitting weapon, for the hull cue.
};

USTRUCT()
struct FRangeDuelSensors
{
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<ARangeDuelWalker> Target;
    UPROPERTY() int32 SelectionCommand = 0;
    UPROPERTY() float Scan = 0.f;
    UPROPERTY() float Lock = 0.f;
    UPROPERTY() uint8 Level = 1;
    UPROPERTY() bool Held = false;
    UPROPERTY() FVector_NetQuantize10 LastSeen;
};

UCLASS()
class ARangeDuelWalker : public ARangeWalker
{
    GENERATED_BODY()
public:
    ARangeDuelWalker();
    virtual void Tick(float Seconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
    void SimulateServerStep(double Now);
    void SaveServerPose(double Now);
    void FireServerStep(ARangeDuelGameMode& Mode, double Now);
    void ResolveFlight(ARangeDuelGameMode& Mode, double Now);
    void Publish();
    void NoteContact(const FRangeContact& Hit, int32 Mount, const MechChassis::FDamageResult& DamageResult);
    // Host: batches incoming hits for this mech's own pilot, sending at most ten messages a second.
    void QueueIncomingHit(const Armory::FWeaponDefinition& Weapon, const FVector& Travel);
    bool HistoricalTrace(const FVector& Start, const FVector& End, double From, double To, FTimberWolfSurfaceHit& Hit) const;
    FRangeContact LocalSight(bool Arm) const;
    ARangeDuelWalker* Opponent() const;
    bool IsOpponent(const ARangeDuelWalker* Other) const;
    bool CanSeePilot(const ARangeWalker* Other) const;
    TConstArrayView<ARangeWalker*> VisibleContacts() const { return ServerVisiblePilots; }
    void CycleVisibleContact(int32 Direction);
    void BeginLocalScan() { LocalSelectionCommand = Sequence + 1; }
    float DisplayTime() const { return RenderedTime; }
    bool ReadyForCombat() const { return !InstalledFit.IsEmpty(); }
    bool AllowsNewCycles() const { return bInputFresh; }
    void QueueTrigger(unsigned Mask) { Tapped |= uint8(Mask); }
    // Diagnostics: the duel host's last accepted command and the view it was aimed in.
    int32 AcceptedCommand() const { return Ack; }
    double AcceptedView() const { return LastView; }
    // Diagnostics: the opponent's trace reference joint as this host saw it at View, while View is still in history.
    bool TraceReferenceJoint(double View, FVector& Joint, const ARangeDuelWalker* Reference = nullptr) const;
    // Lands a contact the duel host held back until every pilot had fired this tick.
    void LandContact(const FRangeContact& Contact, int32 Mount, float Amount, double FlightTime) { RecordImpact(Contact, Mount, Amount, FlightTime); }
    // Drill only (-DuelTradeFixture=AB|BA, compiled out of Shipping): two client-less pilots on the host trade lethal
    // laser samples admitted to one authority tick. Without the flag these do nothing.
    static FString TradeFixtureOrder();
    static TArray<ARangeDuelWalker*> SpawnTradeFixture(UWorld& World, const FVector& SeatA, const FVector& SeatB);
    static void TradeFixtureBeforeStep(double Now);
    static void TradeFixtureAfterStep(const ARangeDuelGameMode& Mode);
    friend class ARangeDuelGameMode;
private:
    UPROPERTY(ReplicatedUsing=ReceivePose) FRangeDuelPose NetPose;
    UPROPERTY(ReplicatedUsing=ReceiveFit) TArray<uint8> InstalledFit;
    UPROPERTY(ReplicatedUsing=ReceiveArmor) TArray<float> Armor;
    UPROPERTY(Replicated) TArray<FRangeDuelBarrel> Barrels;
    UPROPERTY(Replicated) TArray<FRangeDuelFlight> Flight;
    UPROPERTY(ReplicatedUsing=ReceiveReactor) float ServerHeat = 0.f;
    UPROPERTY(ReplicatedUsing=ReceiveReactor) bool ServerShutdown = false;
    UPROPERTY(ReplicatedUsing=ReceiveAmmo) TArray<uint16> ServerRounds;
    UPROPERTY(Replicated) TArray<ARangeWalker*> ServerVisiblePilots;
    UPROPERTY(Replicated) FRangeDuelSensors ServerSensors;
    UPROPERTY(Replicated) uint8 HitArm = 0;
    UPROPERTY(Replicated) uint8 HitTorso = 0;
    UFUNCTION() void ReceivePose();
    UFUNCTION() void ReceiveFit();
    UFUNCTION() void ReceiveArmor();
    UFUNCTION() void ReceiveReactor();
    UFUNCTION() void ReceiveAmmo();
    UFUNCTION(Server, Reliable) void ServerLoadout(const TArray<uint8>& Bytes);
    UFUNCTION(Client, Reliable) void ClientFitRefused(const FString& Reason);
    UFUNCTION(Server, Unreliable) void ServerInputs(FRangeDuelInput Old, FRangeDuelInput Previous, FRangeDuelInput Current, FRangeDuelInput RecentEdge);
    UFUNCTION(Server, Reliable) void ServerTriggerEdge(FRangeDuelInput Command);
    UFUNCTION(NetMulticast, Unreliable) void MulticastSurface(ARangeDuelWalker* Victim, FRangeDuelImpact Impact);
    UFUNCTION(Client, Unreliable) void ClientIncomingHits(const TArray<FRangeIncomingHit>& Hits);
    void FlushIncomingHits();
    TArray<FRangeIncomingHit> PendingIncoming;
    double LastIncomingSent = -100.;
    bool bIncomingFlushQueued = false;
    FTimerHandle IncomingTimer;
    void BroadcastSurface(const FRangeContact& Contact, int32 Mount);
    void QueueServerTap(const FRangeDuelInput& Command);
    bool Install(const TArray<uint8>& Bytes);
    FRangeDuelInput ReadControls(int32 StepsRemaining);
    void SimulateControls(const FRangeDuelInput& Command, bool Replay);
    void UpdateServerContacts(ARangeDuelGameMode& Mode);
    void RestorePose(const FRangeDuelPose& Pose);
    void InterpolateRemote(float Seconds);
    void Present(float Seconds);
    void PredictWeapons(float Seconds);
    void PresentBeam(int32 Mount, const FVector& End, bool Active);
    void RunDrillControls();
    void TracePresentation(int32 Mount, const FRangeContact& Predicted) const;
    void TraceVerdict(int32 Mount, const FRangeContact& Contact, const MechChassis::FDamageResult& Result) const;
    void CheckDrill(float Seconds);
#if !UE_BUILD_SHIPPING
    void CheckSeriesDrill(float Seconds);
#endif
    friend struct FRangeDuelSnapshot;
    friend class FRangeDuelDisplayHistory;
    friend class FRangeDuelShotPose;
    friend class URangeDuelTargetCheck;
    void AimTeamTargetCheckAt(const FVector& Point);
    FName ReplayReferenceJoint() const;
    uint8 DisplayShed() const { return ShedSections; }
    FRangeDuelDisplayHistory DisplayHistory;
    uint64 ShownFirst = 0, ShownLast = 0;
    uint32 DisplayFitKey = 0;
    double ShotWindow = 0.;
    bool FreshShotView = false;
    mutable bool TriedShotView = false;
    struct FShotTarget { TWeakObjectPtr<ARangeDuelWalker> Target; FRangeDuelDisplayFrame Frame; };
    mutable FShotTarget ShotViews[FRangeDuelPeerViews::MaxPeers];
    TMap<int32, float> PeerViewWatermarks;
    const FRangeDuelDisplayFrame* ActiveShotView = nullptr;
    FRangeDuelHistory History;
    FRangeDuelInput LastInput;
    FRangeDuelInput LatestEdge;
    TArray<FRangeDuelInput> UnsentEdges;
    TArray<FRangeDuelInput> Pending, Received;
    TArray<FRangeDuelPose> Snapshots;
    TArray<int32> SeenBarrels;
    std::array<double,TimberWolf::Hardpoints.size()> LastSurfaceTime{};
    struct FPredictedBolt
    {
        FVector Start, Direction;
        double StartTime, Limit;
        int32 Mount, Command;
    };
    TArray<FPredictedBolt> PredictedBolts;
    TMap<FIntPoint, TPair<TWeakObjectPtr<ARangeDuelWalker>, FVector>> TraceReleaseJoints;
    int32 Sequence = 0, Ack = 0, LastTap = 0;
    int32 LocalSelectionCommand = 0;
    uint8 Tapped = 0, SeenArm = 0, SeenTorso = 0;
    double LocalRemainder = 0., LastArrival = 0., LastInputTime = -1.;
    float RenderedTime = 0.f;
    double ViewStamp = 0., LastView = 0.;
    bool bSentFit = false;
    bool bRoundEffectsStopped = false;
    bool bInputFresh = false;
    double RetryFitAt = 0.;
    bool ServerSecondSeat = false;
    double DrillAge = 0.;
    bool bDrillSawArmor = false;
    bool bDrillSawStockPort = false;
    bool bDrillSawIncoming = false;
    bool bDrillReported = false;
};
