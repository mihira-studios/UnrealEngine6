// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;

/**
 * Small selection queries for the launcher's camera features (PIP + pilot hotkey).
 *
 * This deliberately does NOT own or duplicate selection state - FTheatreSelectionBridge already
 * makes GEditor's selection functional in the standalone shell. These helpers only READ that live
 * selection to answer "which camera does the user mean right now".
 */
namespace TheatreCameraUtils
{
	/**
	 * The most-recently-selected actor that carries a UCameraComponent, or nullptr if none is
	 * selected. GEditor's selection is kept in selection order, so we reverse-iterate and return the
	 * last-selected camera-bearing actor (matching the "PIP tracks the most recent camera" rule).
	 * Uses the UCameraComponent base class, so both plain cameras and CineCameras qualify.
	 */
	AActor* ResolveMostRecentlySelectedCameraActor();
}
