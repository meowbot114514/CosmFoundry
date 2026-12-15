using UnrealBuildTool;

public class CosmCore : ModuleRules
{
	public CosmCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// Performance report export (JSON/CSV) is an implementation detail;
			// the public Perf API does not expose Json types.
			"Json", "RHI", "RenderCore"
		});
	}
}
