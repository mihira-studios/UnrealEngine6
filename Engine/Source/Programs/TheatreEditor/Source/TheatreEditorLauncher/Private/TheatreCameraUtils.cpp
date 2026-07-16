// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreCameraUtils.h"

#include "Camera/CameraComponent.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "Selection.h"

namespace TheatreCameraUtils
{
	AActor* ResolveMostRecentlySelectedCameraActor()
	{
		if (!GEditor)
		{
			return nullptr;
		}

		USelection* SelectedActors = GEditor->GetSelectedActors();
		if (!SelectedActors)
		{
			return nullptr;
		}

		TArray<AActor*> Actors;
		SelectedActors->GetSelectedObjects<AActor>(Actors);

		// Reverse-iterate: selection is stored in selection order, so the last camera-bearing actor is
		// the most recently selected. (Deliberately not USelection::GetBottom<AActor>(), which returns
		// the last actor of the TYPE ignoring whether it actually has a camera - a multi-select ending
		// on a non-camera would then wrongly report "no camera".)
		for (int32 Index = Actors.Num() - 1; Index >= 0; --Index)
		{
			AActor* Actor = Actors[Index];
			if (Actor && Actor->FindComponentByClass<UCameraComponent>())
			{
				return Actor;
			}
		}

		return nullptr;
	}
}
