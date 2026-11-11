using UnrealBuildTool;

public class FPSGame : ModuleRules
{
	public FPSGame(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine", "AIModule", "PhysicsCore", "HTTP", "Json",
			"InputCore",
			"EnhancedInput",
			"AnimationCore",
			"UMG",
			"Slate",
			"SlateCore"
		});
	}
}
