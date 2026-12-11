using UnrealBuildTool;

// Flight HUD adds a runtime Slate navball widget (CosmNavBallWidgetRender.cpp).
public class CosmFoundry : ModuleRules
{
	public CosmFoundry(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"Slate",
			"SlateCore",
			"CosmCore",
			"CosmPlanetary",
			"CosmOrbital",
			"CosmVessel",
			"CosmColony",
			"CosmSignal"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Json",
			"JsonUtilities",
			"RenderCore",
			"RHI",
			"ProceduralMeshComponent"
		});
	}
}
