// Copyright Mihira Visual Labs Pvt Ltd.

using UnrealBuildTool;

public class TheatreAgentBridge : ModuleRules
{
	public TheatreAgentBridge(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Json",
				"JsonUtilities",
				"Projects",
				"DeveloperSettings",
				"HTTPServer",
				"Sockets",
				"Theatre",
				"PythonScriptPlugin",
				"TheatreMeshTranslator"   // FTheatreMeshDispatchBatchScope around the /exec dispatch
			}
		);
	}
}
