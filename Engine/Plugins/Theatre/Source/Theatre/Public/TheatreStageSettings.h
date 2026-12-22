// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Animation/AnimInstance.h"
#include "Data/FoleyDataBank.h"
#include "TheatreStageSettings.generated.h"

class ATheatreCharacterProxy;
class USkeletalMesh;

/**
 * 
 */
UCLASS(Config=Theatre, DefaultConfig, DisplayName = "Theatre Stage Settings")
class THEATRE_API UTheatreStageSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:

	static const UTheatreStageSettings& Get()
	{
		return *UTheatreStageSettings::StaticClass()->GetDefaultObject<UTheatreStageSettings>();
	}
	
	virtual FName GetCategoryName() const override final { return TEXT("Theatre"); }
	
	UPROPERTY(EditAnywhere, Config, Category = Preview)
	FDirectoryPath RootPath;

	// Root of the on-disk UE-content packages tree for shows (NOT the USD publish tree in
	// RootPath). The standalone Theatre shell repoints its /Game mount to
	// <PackagesRoot>/<MVL_PROJECT>/Content so the plugin's hardcoded /Game/sequences/... paths
	// resolve to a show's real sequence/shot data assets. See B1 in TheatreEditorRun.cpp.
	// NOTE: the launcher reads this value via the "Theatre" config hierarchy, not
	// GetDefault<UTheatreStageSettings>(), because TheatreEditorLauncher must not link the
	// Theatre plugin module (see TheatreEditorLauncher.Build.cs). This UPROPERTY is the schema
	// + editor-UI + config source of truth.
	UPROPERTY(EditAnywhere, Config, Category = Preview)
	FDirectoryPath PackagesRoot;

	// Periodically invoke Theatre's own stage save - the same path as the toolbar Save button
	// (UTheatreStatics::SaveStage), so an autosave and a manual save write exactly the same thing.
	// This REPLACES the engine's package autosave, which is turned off in the Theatre shell: that one
	// writes UE map/asset packages, and none of Theatre's work lives there.
	UPROPERTY(EditAnywhere, Config, Category = AutoSave, meta = (DisplayName = "Enable AutoSave"))
	bool bAutoSaveEnabled = true;

	UPROPERTY(EditAnywhere, Config, Category = AutoSave, meta = (DisplayName = "Frequency in Minutes", ClampMin = "1"))
	int32 AutoSaveIntervalMinutes = 5;

	// How long the countdown card is shown before the save runs, giving the user the chance to skip it
	// or bring it forward. 0 saves with no warning at all.
	UPROPERTY(EditAnywhere, Config, Category = AutoSave, meta = (DisplayName = "Warning in Seconds", ClampMin = "0", UIMax = "30"))
	int32 AutoSaveWarningSeconds = 10;

	/**
	 * TRANSITIONAL OVERRIDE - prefer leaving this unset. The anim class belongs on the
	 * SimulationProxyClass Blueprint's SkelComp: the locomotion ABP only works with the interface
	 * that Blueprint implements, so the two travel together. Set, it replaces the Blueprint's anim
	 * class on every proxy the nav drive dresses. It also makes this settings CDO hard-load the ABP's
	 * whole reference graph at config load, which is how the unmounted-plugin crash of 2026-09-22
	 * surfaced first here rather than at spawn.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Simulation)
	TSubclassOf<UAnimInstance> SimulationAnimBlueprintClass;

	/**
	 * The pawn class the nav drive spawns for each character.
	 *
	 * MUST be a BLUEPRINT child of ATheatreCharacterProxy for the locomotion ABP to do anything.
	 * SandboxCharacter_Mover_ABP reads S_CharacterPropertiesForAnimation through
	 * BPI_SandboxCharacter_Pawn, which is a Blueprint interface - C++ cannot implement one. The
	 * result of that read sets HasMover, and HasMover gates BOTH of the ABP's update events, so
	 * a proxy that does not implement the interface animates NOTHING, silently, in its reference
	 * pose with no error anywhere.
	 *
	 * Unset falls back to the bare C++ ATheatreCharacterProxy - correct for a nav measurement
	 * run, useless for animation. That fallback is deliberate: every formation result measured
	 * to date was produced without a mesh, and it has to stay reproducible.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Simulation)
	TSubclassOf<ATheatreCharacterProxy> SimulationProxyClass;

	/**
	 * OVERRIDE for the skeletal mesh worn by a nav-drive proxy. The DEFAULT mesh is whatever the
	 * SimulationProxyClass Blueprint sets on its SkelComp; this, if set, replaces it on every proxy.
	 *
	 * SOFT, and deliberately: the Theatre module must load in a shell with no locomotion content
	 * mounted at all. A hard reference here would make every proxy drag a mannequin and its skeleton
	 * into memory on module load, and would hard-fail the load outright when the content plugin is
	 * absent - which it is, on any machine that has not taken the TheatreLocomotion payload.
	 *
	 * UNSET MEANS "use the Blueprint's mesh", NOT "no mesh". For a bare collider (the state every
	 * measured formation result was produced in, which must stay reproducible), unset
	 * SimulationProxyClass instead: the bare C++ proxy's SkelComp has no asset.
	 *
	 * The drive logs what each proxy actually spawned with (class, mesh, anim) and warns on a mesh
	 * with no anim class - which renders in its reference pose and slides along the path.
	 */
	UPROPERTY(EditAnywhere, Config, Category = Simulation)
	TSoftObjectPtr<USkeletalMesh> SimulationSkeletalMesh;

	UPROPERTY(EditAnywhere, Config, Category = Audio)
	TSoftObjectPtr<UFoleyDataBank> DefaultFoleyDataBank;
	
};
