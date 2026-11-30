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
			"CosmOrbital"
		});
	}
}
