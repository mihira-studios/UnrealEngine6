// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/** Drives the whole program: FCommandLine, GEngineLoop PreInit/Init/Tick, teardown. */
int32 RunTheatreEditor(const TCHAR* CommandLine);
