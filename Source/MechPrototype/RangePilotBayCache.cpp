#include "RangePilotBayCache.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"

namespace
{
bool WriteAtomic(const FString& Filename, const FString& Content)
{
    const FString Staging = Filename + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
    auto& Files = IFileManager::Get();
    if (FFileHelper::SaveStringToFile(Content, *Staging, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
        && Files.Move(*Filename, *Staging, true, false, false, true)) return true;
    Files.Delete(*Staging, false, false, true);
    return false;
}
}

bool FRangePilotBayCache::ReadWorking(FString& Bay) const
{
    return FFileHelper::LoadFileToString(Bay, *Filename);
}

bool FRangePilotBayCache::Acknowledge(int32 ServerRevision, const FString& ServerBay)
{
    auto Data = MakeShared<FJsonObject>();
    Data->SetNumberField(TEXT("revision"), ServerRevision);
    Data->SetStringField(TEXT("bay"), ServerBay);
    FString Text;
    FJsonSerializer::Serialize(Data, TJsonWriterFactory<>::Create(&Text));
    if (!WriteAtomic(MetadataFile, Text)) return false;
    Revision = ServerRevision;
    Acknowledged = ServerBay;
    return true;
}

bool FRangePilotBayCache::Open(const FString& Identity, int32 ServerRevision, const FString& ServerBay, FString& Notice)
{
    const FString Key = FMD5::HashAnsiString(*Identity);
    Lock = MakeUnique<UE::FPlatformSystemWideMutex>(TEXT("SwitchyardPilot-") + Key);
    if (!Lock->IsValid())
    {
        Notice = TEXT("This pilot already has an open game on this computer.");
        return false;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PilotProfiles"), Key));
    Filename = FConfigCacheIni::NormalizeConfigIniPath(FPaths::Combine(Folder, TEXT("Bays.ini")));
    MetadataFile = FPaths::Combine(Folder, TEXT("LastSync.json"));
    auto& Files = IFileManager::Get();
    Notice = TEXT("Could not open the local pilot save.");
    if (!Files.MakeDirectory(*Folder, true)) return false;

    FString Local;
    const bool bLocal = Files.FileExists(*Filename);
    if (bLocal && !ReadWorking(Local)) return false;
    FString PreviousText, Base;
    TSharedPtr<FJsonObject> Previous;
    const bool bKnownBase = FFileHelper::LoadFileToString(PreviousText, *MetadataFile)
        && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PreviousText), Previous)
        && Previous.IsValid() && Previous->TryGetStringField(TEXT("bay"), Base);
    const bool bLocalEdits = bLocal && Local != ServerBay && (!bKnownBase || Local != Base);
    const bool bResume = bLocalEdits && bKnownBase && ServerBay == Base;
    FString Backup;
    if (bLocalEdits && !bResume)
    {
        Backup = FPaths::Combine(Folder, TEXT("Bays-conflict-") + FGuid::NewGuid().ToString() + TEXT(".ini"));
        if (!WriteAtomic(Backup, Local)) return false;
    }
    if (!bResume && (!bLocal || Local != ServerBay) && !WriteAtomic(Filename, ServerBay)) return false;
    if (!Acknowledge(ServerRevision, ServerBay)) return false;

    GConfig->UnloadFile(Filename);
    FConfigFile Empty;
    GConfig->LoadFile(Filename, &Empty);
    if (!Backup.IsEmpty())
        Notice = TEXT("Loaded the newer online bay. Your previous local edits are in ") + Backup;
    else
        Notice = bResume ? TEXT("Signed in. Recovering changes from your previous session.") : TEXT("Pilot bay is up to date.");
    return true;
}
