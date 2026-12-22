// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreCharacterActivation.h"

#include "Misc/Paths.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h" // UTheatreTakeBase is only forward-declared by TheatreShots.h

namespace TheatreCharacterActivation
{
	bool ActivateArtifact(UTheatreShots* Shot, const FString& TakePrimPath, const FString& CharacterPrimPath,
		const FString& CachePath, TFunctionRef<bool(FString& OutFailure)> ConfirmActive, TFunctionRef<void()> AfterRollback, FString& OutError)
	{
		// ---- Every check BEFORE anything is unloaded: the OD8 deactivation below really unloads the previous
		// take from USD, so a refusal after it left the character with no animation at all.
		// The take view reports the cache anchored to the genanim file (absolute). A relative path here would be
		// resolved against the editor's CWD (Engine/Binaries/Win64) and authored as a broken lay payload - which is
		// exactly what the first real bake did (2026-09-26). Refuse instead of guessing an anchor.
		if (FPaths::IsRelative(CachePath))
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s's bake cache path is relative (%s) - refusing to resolve it against the working directory"),
				*TakePrimPath, *CachePath);
			return false;
		}
		if (!FPaths::FileExists(CachePath))
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s's bake cache %s does not exist"), *TakePrimPath, *CachePath);
			return false;
		}
		const FString LayoutLayerPath = Shot->GetShotLayoutLayerPath();
		if (LayoutLayerPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has no layout (lay) layer to author the payload into"), *Shot->ShotName.ToString());
			return false;
		}

		// OD8: deactivate a conflicting active take on the same character prim. Structurally this can only ever be
		// a non-GenAnim take (GetActiveTakeForPrim only ever sees ActorTakesMap/CameraTakesMap, which GenAnimTakes
		// are never added to). Remembered so a failure below can put it back.
		UTheatreTakeBase* DeactivatedPrior = nullptr;
		if (UTheatreTakeBase* ActivePrior = Shot->GetActiveTakeForPrim(CharacterPrimPath))
		{
			if (ActivePrior->IsTakeActive())
			{
				ActivePrior->SetTakeActiveState(false);
				Shot->MarkPackageDirty();
				DeactivatedPrior = ActivePrior;
			}
		}

		const FString LoadResult = UTheatreStatics::AddAnimationToLayer(LayoutLayerPath, CharacterPrimPath, CachePath, static_cast<float>(Shot->ShotStartFrame.Value));
		FString Failure;
		if (!LoadResult.Equals(TEXT("true"), ESearchCase::IgnoreCase))
		{
			// load_skel_anim_to_layer returns True or raises; theatre_dispatch json.dumps a bool, so it arrives as
			// "true" (repr-unwrapped by AddAnimationToLayer) - compared case-insensitively to be safe either way.
			Failure = FString::Printf(TEXT("load_skel_anim_to_layer did not succeed (returned '%s')"), *LoadResult);
		}
		else
		{
			// The caller's confirmation: refresh its projection and check the take reports active.
			if (!ConfirmActive(Failure) && Failure.IsEmpty())
			{
				Failure = TEXT("the caller could not confirm the activation");
			}
		}

		if (!Failure.IsEmpty())
		{
			// Put the character back the way it was: drop whatever this call authored, then re-activate the take
			// OD8 unloaded, rather than leave it with no animation behind an error message.
			// KNOWN, TICKETED, NOT FIXED HERE: this cannot restore a previously active GenAnim/Route payload -- the swap
			// already removed it (load_skel_anim_to_layer.py:126-129); only an OD8 ActorTakes take comes back.
			UTheatreStatics::UnloadAnimationFromLayer(LayoutLayerPath, CharacterPrimPath);
			if (DeactivatedPrior)
			{
				DeactivatedPrior->SetTakeActiveState(true);
				Shot->MarkPackageDirty();
			}
			AfterRollback(); // the caller re-derives its projection from the rolled-back USD
			OutError = FString::Printf(TEXT("ActivateTake: activating %s failed: %s%s"), *TakePrimPath, *Failure,
				DeactivatedPrior ? TEXT(" - the previously active take was restored") : TEXT(""));
			return false;
		}
		return true;
	}
}
