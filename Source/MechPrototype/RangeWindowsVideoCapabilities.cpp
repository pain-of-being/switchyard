// UE 5.8's inactive D3D RHI modules overwrite the running adapter globals during FindAdapter().
// Query the startup-selected Windows adapter directly so opening Settings cannot change a live RHI.
#include "RangeVideoSettings.h"

#if PLATFORM_WINDOWS
#include "HAL/IConsoleManager.h"
#include "IHeadMountedDisplayModule.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "RHICore.h"
#include "RHIStrings.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Windows/WindowsD3D.h"
#include "Windows/WindowsD3D12ThirdParty.h"
#include "Windows/D3DIntelExtensions.h"
#undef INITGUID

namespace RangeVideoSettings
{
namespace
{
uint64 DesiredAdapterLuid()
{
    return IHeadMountedDisplayModule::IsAvailable() ? IHeadMountedDisplayModule::Get().GetGraphicsAdapterLuid() : 0;
}

bool SupportsTypedAtomics(ID3D12Device* Device, const DXGI_ADAPTER_DESC& Adapter)
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS9 Caps{};
    if (SUCCEEDED(Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS9, &Caps, sizeof(Caps))) &&
        Caps.AtomicInt64OnTypedResourceSupported) return true;
#if INTEL_EXTENSIONS
    // UE also accepts Intel's emulated typed atomics on DG2. Query a temporary context without enabling the feature.
    if (Adapter.VendorId != static_cast<uint32>(EGpuVendorId::Intel) || !UE::RHICore::AllowVendorDevice() ||
        FAILED(INTC_LoadExtensionsLibrary(false, Adapter.VendorId, Adapter.DeviceId))) return false;
    uint32 Count = 0;
    if (FAILED(INTC_D3D12_GetSupportedVersions(Device, nullptr, &Count)) || !Count || Count > MAX_int32) return false;
    TArray<INTCExtensionVersion> Versions;
    Versions.SetNumZeroed(static_cast<int32>(Count));
    if (FAILED(INTC_D3D12_GetSupportedVersions(Device, Versions.GetData(), &Count))) return false;
    const auto* Dumps = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GPUCrashDebugging.IntelCrashDumps"));
    INTCExtensionInfo Info{};
    for (const auto& Version : Versions)
        if (Version.HWFeatureLevel == 4 && Version.Revision == 0 &&
            (Version.APIVersion == 8 || (Version.APIVersion == 14 && Dumps && Dumps->GetInt())))
            Info.RequestedExtensionVersion = Version;
    if (!Info.RequestedExtensionVersion.HWFeatureLevel) return false;
    INTCExtensionContext* Context = nullptr;
    auto App = GetIntelApplicationInfo();
    const HRESULT Result = INTC_D3D12_CreateDeviceExtensionContext1(Device, &Context, &Info, &App);
    ON_SCOPE_EXIT { if (Context) INTC_DestroyDeviceExtensionContext(&Context); };
    INTC_D3D12_FEATURE_DATA_D3D12_OPTIONS1 IntelCaps{};
    return SUCCEEDED(Result) && Context && SUCCEEDED(INTC_D3D12_CheckFeatureSupport(
        Context, INTC_D3D12_FEATURE_D3D12_OPTIONS1, &IntelCaps, sizeof(IntelCaps))) && IntelCaps.EmulatedTyped64bitAtomics;
#else
    return false;
#endif
}

struct FD3D12Levels { bool SM5 = false, SM6 = false; };

FD3D12Levels Direct3D12Levels()
{
    if (!FPlatformMisc::VerifyWindowsVersion(10, 0, 15063)) return {};
    const uint64 Luid = FWindowsD3D::ChooseD3D12Adapter(DesiredAdapterLuid());
    ON_SCOPE_EXIT { FWindowsD3D::ReleaseCachedAdapterDevices(); };
    TRefCountPtr<IDXGIFactory4> Factory;
    TRefCountPtr<IDXGIAdapter> Adapter;
    if (!Luid || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(Factory.GetInitReference()))) ||
        FAILED(Factory->EnumAdapterByLuid(BitCast<LUID>(Luid), IID_PPV_ARGS(Adapter.GetInitReference())))) return {};
    DXGI_ADAPTER_DESC Desc{};
    if (FAILED(Adapter->GetDesc(&Desc))) return {};
#if !UE_BUILD_SHIPPING
    FString Blocked;
    if (GConfig->GetString(TEXT("SystemSettings"), TEXT("RHI.BlockIHVD3D12"), Blocked, GEngineIni))
    {
        TArray<FString> Vendors;
        Blocked.ParseIntoArray(Vendors, TEXT(","));
        if (Vendors.Contains(RHIVendorIdToString(RHIConvertToGpuVendorId(Desc.VendorId)))) return {};
    }
#endif
    TRefCountPtr<ID3D12Device> Device(FWindowsD3D::FindCachedD3D12AdapterDevice(Luid));
    if (!Device && FAILED(D3D12CreateDevice(Adapter.GetReference(), D3D_FEATURE_LEVEL_11_0,
                                             IID_PPV_ARGS(Device.GetInitReference())))) return {};

    // Same UE SM6 requirements as WindowsD3D12Device.cpp::FindMaxRHIFeatureLevel.
    const D3D_FEATURE_LEVEL Level = D3D_FEATURE_LEVEL_12_0;
    D3D12_FEATURE_DATA_FEATURE_LEVELS Levels{1, &Level, D3D_FEATURE_LEVEL_11_0};
    D3D12_FEATURE_DATA_SHADER_MODEL Shader{D3D_SHADER_MODEL_6_6};
    D3D12_FEATURE_DATA_D3D12_OPTIONS Binding{};
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 Wave{};
    const auto Tier = UE::RHICore::GetBindlessConfigurationOnStartup(SP_PCD3D_SM6) > ERHIBindlessConfiguration::RayTracing
        ? D3D12_RESOURCE_BINDING_TIER_3 : D3D12_RESOURCE_BINDING_TIER_2;
    const bool SM6 = !FParse::Param(FCommandLine::Get(), TEXT("ForceDisableSM6")) &&
        SUCCEEDED(Device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &Levels, sizeof(Levels))) && Levels.MaxSupportedFeatureLevel >= Level &&
        SUCCEEDED(Device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &Shader, sizeof(Shader))) && Shader.HighestShaderModel >= D3D_SHADER_MODEL_6_6 &&
        SUCCEEDED(Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &Binding, sizeof(Binding))) && Binding.ResourceBindingTier >= Tier &&
        SUCCEEDED(Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &Wave, sizeof(Wave))) && Wave.WaveOps &&
        SupportsTypedAtomics(Device.GetReference(), Desc);
    return {true, SM6};
}
}

bool WindowsDirect3DAvailable(EBackend Backend)
{
    check(IsInGameThread());
    if (Backend == EBackend::DX11)
    {
        // ChooseD3D11Adapter accepts devices supporting at least feature level 11_0.
        const bool Supported = FWindowsD3D::ChooseD3D11Adapter(DesiredAdapterLuid()) != 0;
        FWindowsD3D::ReleaseCachedAdapterDevices();
        return Supported;
    }
    static const FD3D12Levels Levels = Direct3D12Levels();
    return Backend == EBackend::DX12 ? Levels.SM6 : Levels.SM5;
}
}
#endif
