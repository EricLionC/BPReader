using UnrealBuildTool;

public class BPReaderEditor : ModuleRules
{
    public BPReaderEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[] {
            "Core",
            "CoreUObject",
            "Engine",
            "UnrealEd" });

        PrivateDependencyModuleNames.AddRange(new string[] {
            "BlueprintGraph",
            "Json",
            "JsonUtilities",
            "Blutility",
            "DesktopPlatform",
            "Slate",
            "SlateCore" });
    }
}