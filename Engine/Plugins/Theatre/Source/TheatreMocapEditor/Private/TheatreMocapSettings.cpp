// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapSettings.h"

UTheatreMocapSettings::UTheatreMocapSettings()
{
	// The dev location until the tool has a shipped home; change it in Editor Preferences per machine.
	ToolExe.FilePath = TEXT("C:/dev/Test/mocap-to-metahuman/mocap-to-metahuman.exe");
	SolverProject.FilePath = TEXT("C:/dev/Test/MocapSolver/MocapSolver.uproject");
}
