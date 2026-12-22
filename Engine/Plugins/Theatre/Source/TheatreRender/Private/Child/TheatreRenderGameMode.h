// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"

#include "TheatreRenderGameMode.generated.h"

/**
 * The render child's PIE game mode: NO pawn (ADR 58 world.gameMode, MANDATORY).
 *
 * PIE's default game mode spawns ADefaultPawn, a 35 cm sphere, at the template's PlayerStart (the "stray sphere" of the
 * 2026-10-01 spike renders). On cor it is worse: GlobalDefaultGameMode is BP_ThirdPersonGameMode, which would spawn a
 * third-person character into every frame. MRQ's own AMoviePipelineGameMode only HIDES its pawn. Spawning nothing is
 * stricter: no actor, no collision, no BeginPlay timing. A PlayerController is still spawned, because MRQ dereferences
 * GetFirstPlayerController() without a null check (MovieGraphCoreTimeStep.cpp:785).
 *
 * Class path /Script/TheatreRender.TheatreRenderGameMode; the child refuses a manifest whose gameMode spawns a pawn.
 */
UCLASS(Transient, NotBlueprintable)
class ATheatreRenderGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ATheatreRenderGameMode()
	{
		DefaultPawnClass = nullptr;
		SpectatorClass = nullptr;
		HUDClass = nullptr;
	}
};
