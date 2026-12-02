using UnrealBuildTool;

public class MechPrototypeTarget : TargetRules
{
    public MechPrototypeTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("MechPrototype");
    }
}
