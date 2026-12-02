#pragma once

#include "CoreMinimal.h"
#include "Containers/RingBuffer.h"
#include "Subsystems/WorldSubsystem.h"
#include "RangeDuelBookmarks.generated.h"

enum class EDuelTraceKind : uint8 { Seen, Verdict, Launch, Arrival };
enum class EDuelTraceSurface : uint8 { Miss, Cover, Mech };
enum class EDuelTraceInput : uint8 { Fresh, Held, Arrival, Unpaired };

// Only format these samples as text when a pilot saves a clip or runs a verbose drill.
struct FRangeDuelTraceRow
{
    EDuelTraceKind Kind = EDuelTraceKind::Seen;
    EDuelTraceSurface Surface = EDuelTraceSurface::Miss;
    EDuelTraceInput Input = EDuelTraceInput::Fresh;
    int32 Pilot = INDEX_NONE, Target = INDEX_NONE, Anchor = INDEX_NONE, Pair = 0, Round = 0;
    int32 Command = 0, ArrivalCommand = 0, Mount = 0, Tube = INDEX_NONE, Region = 0, Facing = 0;
    double Tick = 0., View = 0., Test = 0.;
    FVector Muzzle = FVector::ZeroVector, Impact = FVector::ZeroVector;
    FVector Joint = FVector::ZeroVector, AtImpact = FVector::ZeroVector;
    float Armor = 0.f, Structure = 0.f;
    bool bDisplayed = false, bMissile = false, bJoint = false, bAtImpact = false;
    FString ToLine() const;
};

USTRUCT()
struct FRangeDuelBookmark
{
    GENERATED_BODY()
    UPROPERTY() FGuid Id;
    UPROPERTY() FDateTime Utc;
    UPROPERTY() double Tick = 0.;
    UPROPERTY() int32 Pilot = INDEX_NONE;
    UPROPERTY() int32 Pair = 0;
    UPROPERTY() int32 Round = 0;
};

// The journal belongs to the match world and survives pilot death and round restarts.
UCLASS()
class URangeDuelBookmarks : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    static constexpr double ClipSeconds = 6.;
    void Record(FRangeDuelTraceRow Row);
    void Save(const FRangeDuelBookmark& Mark, int32 Observer, TFunction<void(bool)> Finished);
private:
    TRingBuffer<FRangeDuelTraceRow> Rows;
};
