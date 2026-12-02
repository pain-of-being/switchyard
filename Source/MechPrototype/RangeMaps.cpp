#include "RangeMaps.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace RangeMaps
{
FName DefaultPackage()
{
    static const FName Canyon(TEXT("/Game/LocalPlaytests/CanyonNetwork2017"));
    return Canyon;
}

FName ControlCourse()
{
    static const FName Course(TEXT("/Game/Automation/ControlCourse"));
    return Course;
}

FString DisplayName(FName Package)
{
    if (Package.IsNone()) return TEXT("No installed maps");
    const FString Path = Package.ToString();
    if (Path == TEXT("/Game/Switchyard/Maps/SiltbreakCanyon")) return TEXT("Redwater Canyon");
    if (Path == TEXT("/Game/LocalPlaytests/CanyonNetwork2017")) return TEXT("Canyon Network (2017)");
    if (Path == TEXT("/Game/LocalPlaytests/ForestColony2017")) return TEXT("Forest Colony (2017)");
    if (Path == TEXT("/Game/LocalPlaytests/CanyonNetworkRetail")) return TEXT("Canyon Network (Retail)");
    return FName::NameToDisplayString(FPackageName::GetShortName(Path), false);
}

TArray<FName> Installed()
{
    TArray<FString> Mounts;
    FPackageName::QueryRootContentPaths(Mounts);
    TArray<FString> MapPaths{TEXT("/Game/LocalPlaytests")};
    for (const FString& Mount : Mounts)
        if (Mount != TEXT("/Engine/")) MapPaths.Add(Mount + TEXT("Switchyard/Maps"));

    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
#if WITH_EDITOR
    // Newly imported local worlds may not have been seen by the initial background scan yet.
    TArray<FString> MapFiles;
    for (const FString& Path : MapPaths)
    {
        const FString Directory = FPackageName::LongPackageNameToFilename(Path);
        TArray<FString> Files;
        IFileManager::Get().FindFiles(Files, *(Directory / TEXT("*.umap")), true, false);
        for (const FString& File : Files) MapFiles.Add(Directory / File);
    }
    if (!MapFiles.IsEmpty()) Registry.ScanFilesSynchronous(MapFiles);
#endif
    FARFilter Filter;
    Filter.ClassPaths.Add(UWorld::StaticClass()->GetClassPathName());
    Filter.bIncludeOnlyOnDiskAssets = true;
    Filter.WithoutPackageFlags = PKG_EditorOnly | PKG_PlayInEditor | PKG_CookGenerated;
    for (const FString& Path : MapPaths) Filter.PackagePaths.Add(FName(*Path));
    TArray<FAssetData> Worlds;
    Registry.GetAssets(Filter, Worlds);
    TArray<FName> Packages;
    for (const FAssetData& World : Worlds)
        if (FPackageName::DoesPackageExist(World.PackageName.ToString())) Packages.AddUnique(World.PackageName);
    Packages.Sort([](FName A, FName B)
    {
        const int32 Order = DisplayName(A).Compare(DisplayName(B));
        return Order == 0 ? A.LexicalLess(B) : Order < 0;
    });
    return Packages;
}
}
