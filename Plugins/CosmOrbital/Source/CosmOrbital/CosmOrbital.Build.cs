using UnrealBuildTool;

public class CosmOrbital : ModuleRules
{
	public CosmOrbital(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"CosmCore",
			"CosmPlanetary"
		});
	}
}
