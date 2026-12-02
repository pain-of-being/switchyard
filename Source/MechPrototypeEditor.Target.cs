using UnrealBuildTool;

public class MechPrototypeEditorTarget : TargetRules
{
    public MechPrototypeEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("MechPrototype");
    }
}
