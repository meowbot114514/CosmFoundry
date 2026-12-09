using UnrealBuildTool;

public class CosmSignal : ModuleRules
{
	public CosmSignal(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"CosmCore",
			"CosmOrbital",
			"CosmVessel"
		});
	}
}