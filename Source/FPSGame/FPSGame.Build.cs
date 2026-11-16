using UnrealBuildTool;

public class FPSGame : ModuleRules
{
	public FPSGame(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Sockets",
			"Core",
			"CoreUObject",
			"Engine", "AIModule", "NavigationSystem", "GameplayTasks", "PhysicsCore", "HTTP", "Json",
			"InputCore",
			"EnhancedInput",
			"AnimationCore",
			"UMG",
			"Slate",
			"SlateCore"
		});
	}
}
