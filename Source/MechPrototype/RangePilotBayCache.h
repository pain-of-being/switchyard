#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformMutex.h"

// The working INI is written by the Mech Lab. The last acknowledged copy lets us
// distinguish offline edits from a newer bay downloaded on the next sign-in.
struct FRangePilotBayCache
{
    FString Filename;
    FString Acknowledged;
    int32 Revision = 0;

    bool Open(const FString& Identity, int32 ServerRevision, const FString& ServerBay, FString& Notice);
    bool ReadWorking(FString& Bay) const;
    bool Acknowledge(int32 ServerRevision, const FString& ServerBay);

private:
    TUniquePtr<UE::FPlatformSystemWideMutex> Lock;
    FString MetadataFile;
};
