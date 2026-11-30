using UnrealBuildTool;
using System.Collections.Generic;

public class CosmFoundryTarget : TargetRules
{
	public CosmFoundryTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V7;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.AddRange(new string[] { "CosmFoundry" });
	}
}
