// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreRouteRigLibrary.generated.h"

/**
 * B5 (2026-12-14): the capability theatre_py asks before it lets a CONVERTED DCC character's Route take bake
 * (`animlib/_route_shot.py`, `_rig_retarget_available`). A converted character is castable in choreoGRAPH either way; its
 * Play / Record needs this plugin's own retarget (TheatreRouteRig), which an older plugin does not have. The answer comes from the
 * plugin itself, never from a build number theatre_py keeps, so a theatre_py newer than the plugin cannot unlock a bake the plugin
 * cannot do. No library / 0 = not available: the take stays RIG_NOT_BAKEABLE.
 */
UCLASS()
class THEATRE_API UTheatreRouteRigLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The converted-character retarget's version (1 = route-rig/1, TheatreShotSim::GRouteRigCodeVersion). */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Theatre|Route")
	static int32 GetRouteRigRetargetVersion();
};
