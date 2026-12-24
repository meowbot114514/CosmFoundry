using UnrealBuildTool;

public class CosmVessel : ModuleRules
{
	public CosmVessel(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"PhysicsCore",
			"CosmCore",
			"CosmOrbital",
			"CosmPlanetary"
		});
	}
}
