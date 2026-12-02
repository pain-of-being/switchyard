using System.IO;
using UnrealBuildTool;

public class MechPrototype : ModuleRules
{
    public MechPrototype(ReadOnlyTargetRules Target) : base(Target)
    {
        // The portable Canyon geometry reader reports invalid bakes with std::runtime_error.
        bEnableExceptions = true;
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        if (Target.bBuildEditor) PrivateDependencyModuleNames.Add("Landscape");
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "HTTP", "Json" });
        PrivateDependencyModuleNames.AddRange(new[] { "Slate", "SlateCore", "UMG", "RenderCore", "RHI", "ImageWriteQueue", "AudioMixer", "SignalProcessing", "NonRealtimeAudioRenderer", "AssetRegistry", "EngineSettings" });

        if (Target.Platform == UnrealTargetPlatform.Win64)
        {
            // Query the same Windows adapter as startup, without asking an inactive RHI to replace live GPU globals.
            PrivateDependencyModuleNames.AddRange(new[] { "WindowsD3D", "RHICore", "HeadMountedDisplay", "DX12", "IntelExtensionsFramework" });
            PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Runtime", "Windows", "WindowsD3D", "Internal"));
        }
    }
}
