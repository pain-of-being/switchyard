#include "RangeDuelBookmarks.h"

#include "Async/Async.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
FString XYZ(const FVector& P)
{
    return FString::Printf(TEXT("%.2f,%.2f,%.2f"), P.X, P.Y, P.Z);
}
}

FString FRangeDuelTraceRow::ToLine() const
{
    const TCHAR* Contact = Surface == EDuelTraceSurface::Mech ? TEXT("MECH") :
        Surface == EDuelTraceSurface::Cover ? TEXT("COVER") : TEXT("MISS");
    if (Kind == EDuelTraceKind::Seen)
        return FString::Printf(TEXT("Duel seen | pilot=%d cmd=%d mount=%d view=%.6f muzzle=%s impact=%s joint=%s contact=%s region=%d facing=%d pair=%d round=%d target=%d tick=%.6f anchor=%d jointValid=%d"),
            Pilot,Command,Mount,View,*XYZ(Muzzle),*XYZ(Impact),*XYZ(Joint),Contact,Region,Facing,Pair,Round,Target,Tick,Anchor,int(bJoint));
    if (Kind == EDuelTraceKind::Launch)
        return FString::Printf(TEXT("Duel missile launch | pilot=%d cmd=%d mount=%d tube=%d view=%.6f muzzle=%s joint=%s pair=%d round=%d target=%d tick=%.6f"),
            Pilot,Command,Mount,Tube,View,*XYZ(Muzzle),bJoint ? *XYZ(Joint) : TEXT("none"),Pair,Round,Target,Tick);
    if (Kind == EDuelTraceKind::Arrival)
        return FString::Printf(TEXT("Duel missile arrival | pilot=%d cmd=%d mount=%d tube=%d launchView=%.6f arrivalCmd=%d arrivalView=%.6f muzzle=%s impact=%s contact=%s pair=%d round=%d target=%d tick=%.6f"),
            Pilot,Command,Mount,Tube,View,ArrivalCommand,Test,*XYZ(Muzzle),*XYZ(Impact),Contact,Pair,Round,Target,Tick);

    static constexpr const TCHAR* Inputs[] = {TEXT("fresh"), TEXT("held"), TEXT("arrival"), TEXT("unpaired")};
    const FString Flight = bMissile ? FString::Printf(TEXT(" flight=missile tube=%d"),Tube) : FString();
    return FString::Printf(TEXT("Duel shot | pilot=%d cmd=%d mount=%d tick=%.6f view=%.6f test=%.6f muzzle=%s impact=%s joint=%s atImpact=%s contact=%s region=%d facing=%d armor=%.4f structure=%.4f sample=%s pair=%d round=%d%s pose=%s target=%d anchor=%d jointValid=%d atImpactValid=%d"),
        Pilot,Command,Mount,Tick,View,Test,*XYZ(Muzzle),*XYZ(Impact),*XYZ(Joint),*XYZ(AtImpact),Contact,Region,Facing,
        Armor,Structure,Inputs[static_cast<uint8>(Input)],Pair,Round,*Flight,bDisplayed ? TEXT("display") : TEXT("history"),Target,Anchor,int(bJoint),int(bAtImpact));
}

void URangeDuelBookmarks::Record(FRangeDuelTraceRow Row)
{
    static const bool bLog = FParse::Param(FCommandLine::Get(),TEXT("DuelTrace"));
    if (bLog) UE_LOG(LogTemp,Display,TEXT("%s"),*Row.ToLine());
    // Allow late bookmark delivery and a brief loss of connectivity. Also bound a full four-pilot alpha.
    while (!Rows.IsEmpty() && (Rows.First().Tick < Row.Tick - 12. || Rows.Num() >= 32768))
        Rows.PopFront();
    Rows.Add(MoveTemp(Row));
}

void URangeDuelBookmarks::Save(const FRangeDuelBookmark& Mark, int32 Observer, TFunction<void(bool)> Finished)
{
    const bool bServer = GetWorld()->GetNetMode() != NM_Client;
    FString Directory;
    if (!bServer || !FParse::Value(FCommandLine::Get(),TEXT("DuelBookmarkDir="),Directory))
        Directory = FPaths::ProjectSavedDir() / TEXT("DuelBookmarks");
    const FString Id = Mark.Id.ToString(EGuidFormats::DigitsWithHyphensLower);
    const FString Side = bServer ? TEXT("server") : TEXT("client");
    const FString Filename = FPaths::ConvertRelativePathToFull(Directory / FString::Printf(TEXT("%s-%s-%d.duelclip"),*Id,*Side,Observer));
    TArray<FRangeDuelTraceRow> Window;
    for (const FRangeDuelTraceRow& Row : Rows)
        if (Row.Tick >= Mark.Tick - ClipSeconds && Row.Tick <= Mark.Tick)
            Window.Add(Row);
    // Copy just the marked interval on the game thread. Text formatting and disk I/O run off the simulation.
    Async(EAsyncExecution::ThreadPool, [Mark, Id, Side, Filename, Observer, Window = MoveTemp(Window), Finished = MoveTemp(Finished)]() mutable
    {
        FString Body = FString::Printf(TEXT("Duel bookmark | id=%s pilot=%d pair=%d round=%d tick=%.6f seconds=6 side=%s observer=%d utc=%s rows=%d\n"),
            *Id,Mark.Pilot,Mark.Pair,Mark.Round,Mark.Tick,*Side,Observer,*Mark.Utc.ToIso8601(),Window.Num());
        for (const auto& Row : Window) { Body += Row.ToLine(); Body += TEXT("\n"); }
        auto& Files = IFileManager::Get();
        const FString Temp = Filename + TEXT(".tmp");
        const bool bSaved = Files.MakeDirectory(*FPaths::GetPath(Filename),true) &&
            FFileHelper::SaveStringToFile(Body,*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
            Files.Move(*Filename,*Temp,true);
        if (!bSaved) Files.Delete(*Temp,false,true,true);
        UE_LOG(LogTemp,Display,TEXT("Duel bookmark %s | id=%s side=%s observer=%d rows=%d"),bSaved ? TEXT("saved") : TEXT("write failed"),*Id,*Side,Observer,Window.Num());
        AsyncTask(ENamedThreads::GameThread,[Finished = MoveTemp(Finished),bSaved]() { if (Finished) Finished(bSaved); });
    });
}
