using UnrealBuildTool;

public class CosmColony : ModuleRules
{
	public CosmColony(ReadOnlyTargetRules Target) : base(Target)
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

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// Runtime content-pack ruleset discovery (mods ship data assets).
			"AssetRegistry"
		});
	}
}
