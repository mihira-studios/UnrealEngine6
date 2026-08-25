// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildTool;

public class NVAPI : ModuleRules
{
    public NVAPI(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		/*string nvApiNoRedistLibrary = System.IO.Path.Combine(EngineDirectory,
			"Restricted/NoRedist/Source/ThirdParty/NVIDIA/nvapi/amd64/nvapi64.lib");

		// Check if we should redirect to a beta version of nvapi
		bool bHaveNoRedistnvApi = System.IO.File.Exists(nvApiNoRedistLibrary);
		bool bCompilingForProject = Target.ProjectFile != null;*/
		bool bUseNoRedistnvApi = false;//bHaveNoRedistnvApi && bCompilingForProject;

		string nvApiPath = Path.Combine(Target.UEThirdPartySourceDirectory, "NVIDIA", "nvapi");

		if (bUseNoRedistnvApi)
		{
			nvApiPath = Path.Combine(EngineDirectory, "Restricted", "NoRedist", "Source", "ThirdParty", "NVIDIA", "nvapi");
		}

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			string ArchDir = Target.Architecture == UnrealArch.Arm64 ? "aarch64"      : "amd64";
			string LibName = Target.Architecture == UnrealArch.Arm64 ? "nvapia64.lib" : "nvapi64.lib";
			if (Target.Architecture == UnrealArch.Arm64 && !File.Exists(Path.Combine(Path.Combine(nvApiPath, ArchDir, LibName))))
			{
				PublicDefinitions.Add("WITH_NVAPI=0"); // arm64 nvapi not found
			}
			else
			{
				PublicSystemIncludePaths.Add(nvApiPath);
				PublicAdditionalLibraries.Add(Path.Combine(nvApiPath, ArchDir, LibName));
				PublicDefinitions.Add("WITH_NVAPI=1");
			}
		}
		else
		{
			PublicDefinitions.Add("WITH_NVAPI=0");
		}
	}
}

