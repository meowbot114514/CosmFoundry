using UnrealBuildTool;

public class CosmVessel : ModuleRules
{
	public CosmVessel(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("ProceduralMeshComponent");
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"PhysicsCore",
			"MeshDescription",
			"StaticMeshDescription",
			"Json",
			"CosmCore",
			"CosmOrbital",
			"CosmPlanetary"
		});
	}
}
