using UnrealBuildTool;

public class CaveDiving : ModuleRules
{
	public CaveDiving(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"Niagara",
			"ProceduralMeshComponent"
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"WebSockets",
			"Json",
			"JsonUtilities",
			"RHI",
			"RenderCore"
		});
	}
}
