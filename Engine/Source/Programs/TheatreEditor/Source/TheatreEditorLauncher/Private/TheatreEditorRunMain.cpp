// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/Platform.h"
#include "RequiredProgramMainCPPInclude.h"

// This target is TargetType.Editor (not Program), so IS_PROGRAM is 0 and we must
// provide the global FEngineLoop ourselves - exactly as LiveLinkHubRunMain.cpp does.
// (For a Program-type target the IMPLEMENT_APPLICATION branch would apply instead.)
#if IS_PROGRAM
IMPLEMENT_APPLICATION(TheatreEditorLauncher, "TheatreEditor");
#else
FEngineLoop GEngineLoop;
#endif
