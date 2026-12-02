#include "Misc/NetworkVersion.h"
#include "Modules/ModuleManager.h"

#include "RangeMaps.h"
#include "RangeVideoSettings.h"
#include "GameMapsSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"

#if PLATFORM_WINDOWS && !WITH_EDITOR && !UE_SERVER
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"

namespace
{
constexpr const TCHAR* RendererPreferenceSection = TEXT("D3DRHIPreference");
FDelegateHandle CanyonStartupDrawHandle;

void SetRecoveredRenderer()
{
    GConfig->SetString(RendererPreferenceSection, TEXT("PreferredRHI"), TEXT("dx11"), GGameUserSettingsIni);
    GConfig->SetString(RendererPreferenceSection, TEXT("PreferredFeatureLevel"), TEXT("sm5"), GGameUserSettingsIni);
}

// The packaged Windows game is monolithic. Register before RHI selection so recovery
// also works when players start the executable directly.
FDelayedAutoRegisterHelper BeginCanyonRendererStartup(EDelayedRegisterRunPhase::PreRHIInit, []
{
    if (!FApp::CanEverRender() || IsRunningCommandlet()) return;
    const TCHAR* Args = FCommandLine::Get();
    for (const TCHAR* Flag : {TEXT("d3d11"), TEXT("dx11"), TEXT("d3d12"), TEXT("dx12"), TEXT("vulkan"),
        TEXT("opengl"), TEXT("platformrhi"), TEXT("nullrhi"), TEXT("sm5"), TEXT("sm6"),
        TEXT("es31"), TEXT("FeatureLevelES31"), TEXT("FeatureLevelES3_1")})
    {
        if (FParse::Param(Args, Flag)) return;
    }

    FString Backend;
    if (!GConfig->GetString(RendererPreferenceSection, TEXT("PreferredRHI"), Backend, GGameUserSettingsIni))
    {
        GConfig->GetString(TEXT("/Script/WindowsTargetPlatform.WindowsTargetSettings"), TEXT("DefaultGraphicsRHI"), Backend, GEngineIni);
    }
    FString FeatureLevel;
    GConfig->GetString(RendererPreferenceSection, TEXT("PreferredFeatureLevel"), FeatureLevel, GGameUserSettingsIni);
    if ((!Backend.Equals(TEXT("dx12"), ESearchCase::IgnoreCase) && Backend != TEXT("DefaultGraphicsRHI_DX12")) ||
        (!FeatureLevel.IsEmpty() && !FeatureLevel.Equals(TEXT("sm6"), ESearchCase::IgnoreCase))) return;

    IFileManager& Files = IFileManager::Get();
    Files.MakeDirectory(*FPaths::ProjectSavedDir(), true);
    const FString Path = Files.ConvertToAbsolutePathForExternalAppForWrite(*(FPaths::ProjectSavedDir() / TEXT("DX12Startup.pending")));
    // OPEN_ALWAYS detects a previous interrupted boot. A second live process cannot open this
    // profile's marker while its owner is starting up and must leave that owner's choice alone.
    HANDLE Marker = ::CreateFileW(*Path, GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    const DWORD Result = ::GetLastError();
    if (Marker == INVALID_HANDLE_VALUE)
    {
        if (Result == ERROR_SHARING_VIOLATION)
        {
            UE_LOG(LogInit, Display, TEXT("Canyon renderer startup already in progress for this profile"));
        }
        else
        {
            UE_LOG(LogInit, Warning, TEXT("Canyon could not track renderer startup (%lu)"), Result);
        }
        return;
    }
    const bool bRecover = Result == ERROR_ALREADY_EXISTS;
    if (bRecover)
    {
        SetRecoveredRenderer();
        UE_LOG(LogInit, Warning, TEXT("Canyon recovered an interrupted DX12 startup. Using DirectX 11 / SM5. DX12 can be selected again in Video settings."));
    }

    CanyonStartupDrawHandle = UGameViewportClient::OnViewportRendered().AddLambda(
        [Marker, bRecover, Frames = 0](FViewport* Viewport) mutable
        {
            UGameViewportClient* Game = GEngine ? GEngine->GameViewport.Get() : nullptr;
            if (!Game || Game->Viewport != Viewport || !Game->GetWorld() || !Game->GetWorld()->HasBegunPlay()) return;
            if (++Frames < 2) return;
            if (bRecover)
            {
                // First-run settings validation can reload the ini after RHI selection.
                SetRecoveredRenderer();
                GConfig->Flush(false, GGameUserSettingsIni);
            }
            // Delete through the owned handle so another launch cannot race the cleanup.
            FILE_DISPOSITION_INFO Disposition = {true};
            if (!::SetFileInformationByHandle(Marker, FileDispositionInfo, &Disposition, sizeof(Disposition)))
            {
                UE_LOG(LogInit, Warning, TEXT("Canyon could not clear its renderer startup marker (%lu)"), ::GetLastError());
            }
            ::CloseHandle(Marker);
            UE_LOG(LogInit, Display, TEXT("Canyon renderer startup complete after gameplay viewport draw"));
            UGameViewportClient::OnViewportRendered().Remove(CanyonStartupDrawHandle);
        });
});
}
#endif

#if WITH_EDITOR
#include "UObject/ICookInfo.h"
#endif

class FMechPrototypeModule final : public FDefaultGameModuleImpl
{
#if WITH_EDITOR
    FDelegateHandle MapCookHandle;
#endif

    void StartupModule() override
    {
        FDefaultGameModuleImpl::StartupModule();
        // Bump both versions when the duel's replicated fields or input interpretation change.
        FNetworkVersion::RegisterNetworkCustomVersion(FGuid(0x21C79EC8,0x5302450D,0x9F17D681,0xBA45D033),13,13,TEXT("CanyonDuel"));
        // Bare automation commands need their measured distances even in an extracted build.
        // An explicit travel URL (for example a cockpit capture on the 2017 map) still wins.
        const TCHAR* Args = FCommandLine::Get();
        if (FParse::Param(Args, TEXT("CanyonMaxGraphics")))
        {
            // The engine has loaded the pilot's profile at this point, before starting the first map.
            FCoreDelegates::GetOnPostEngineInit().AddStatic(&RangeVideoSettings::ApplyLauncherQuality);
        }
        const bool bCourse = FParse::Param(Args, TEXT("RangeParitySmoke")) || FParse::Param(Args, TEXT("RangeSightSmoke")) ||
            FParse::Param(Args, TEXT("RangeCanyonSmoke")) || FParse::Param(Args, TEXT("RangeMechLabSmoke")) ||
            FParse::Param(Args, TEXT("RangeWeaponShowcase")) || FParse::Param(Args, TEXT("RangeImpactDemo")) ||
            (FParse::Param(Args, TEXT("RangeSmoke")) && !FParse::Param(Args, TEXT("RangeCockpitView")) &&
                !FParse::Param(Args, TEXT("RangeClassicAmbience")) && !FParse::Param(Args, TEXT("RangeBeamSides")) &&
                !FParse::Param(Args, TEXT("RangeDragonSlayerSmoke")) && !FParse::Param(Args, TEXT("RangeLaserPreview")) &&
                !FParse::Param(Args, TEXT("RangeDrivePreview")));
        if (bCourse) UGameMapsSettings::SetGameDefaultMap(RangeMaps::ControlCourse().ToString());
#if WITH_EDITOR
        MapCookHandle = UE::Cook::FDelegates::ModifyCook.AddLambda(
            [](UE::Cook::ICookInfo& Cook, TArray<UE::Cook::FPackageCookRule>& Rules)
            {
                const FString DLC = Cook.GetDLCName();
                const FString ContentRoot = FString::Printf(TEXT("/%s/"), *DLC);
                for (const FName Map : RangeMaps::Installed())
                {
                    const FString Path = Map.ToString();
                    // Locally imported retail playtests can be cooked explicitly in a private build.
                    if (Path.StartsWith(TEXT("/Game/LocalPlaytests/"))) continue;
                    if (!DLC.IsEmpty() && !Path.StartsWith(ContentRoot)) continue;
                    Rules.Add({Map, TEXT("SwitchyardRangeMaps"), UE::Cook::EPackageCookRule::AddToCook});
                }
            });
#endif
    }

#if WITH_EDITOR
    void ShutdownModule() override
    {
        UE::Cook::FDelegates::ModifyCook.Remove(MapCookHandle);
        FDefaultGameModuleImpl::ShutdownModule();
    }
#endif
};

IMPLEMENT_PRIMARY_GAME_MODULE(FMechPrototypeModule, MechPrototype, "MechPrototype");
