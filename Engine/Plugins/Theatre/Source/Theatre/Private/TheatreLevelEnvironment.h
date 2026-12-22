// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class UWorld;
class AUsdStageActor;
struct FTheatreSkyGradient;
class AActor;
class ULightComponentBase;
class UMaterial;
class UMaterialInterface;
class USkyLightComponent;
class UTexture2D;
#include "UsdWrappers/ForwardDeclarations.h"
#include "TheatreSky.h"

/**
 * Theatre levels carry no fog, atmosphere or clouds.
 *
 * The level under a Theatre scene is an UNSAVED copy of a template (Template_Default by default): the shell's start-up
 * level (TheatreEditorRun.cpp, FEditorFileUtils::LoadMap(..., LoadAsTemplate=true)) and the render child's level
 * (StepCreateLevel, UEditorLoadingAndSavingUtils::NewMapFromTemplate, which also goes through LoadMap). Both broadcast
 * FEditorDelegates::OnMapOpened with bAsTemplate=true, and this removes the template's ASkyAtmosphere,
 * AExponentialHeightFog and AVolumetricCloud actors right there, so the editor, PIE (a copy of the editor world) and
 * the render all start without them. FTheatreModule binds it, and the render child runs that module too.
 *
 * The template's sky sphere (SM_SkySphere with M_SimpleSkyDome) only displays what the Sky Atmosphere computes (its
 * material is the SkyAtmosphereViewLuminance + LightDiskLuminance nodes), so without the atmosphere it draws black, and
 * the real-time-capture Sky Light that lights the scene from it captures black. It gets a fixed gradient sky instead
 * (zenith blue -> pale horizon -> dark ground, built in code like the Matte View material), with the same flags as
 * the original (Unlit, one-sided, Is Sky), so depth, normals and the Sky Light capture treat it the same way.
 *
 * The time-of-day sky (TheatreSky::EMode::TimeOfDay) brings its own atmosphere, clouds and fog back - one transient actor
 * Theatre owns (ApplyTimeOfDay), out of the Outliner, made from the dome's inputs and gone again in HDRI or gradient mode.
 *
 * Only template loads are touched: a saved map (an external show project's own level, bAsTemplate=false) is never
 * edited, so nothing on disk can lose its actors. Nothing is saved; the actors come back only with a new template load,
 * which removes them again.
 */
namespace TheatreLevelEnvironment
{
	void Startup();
	void Shutdown();

	/** Destroys every fog / atmosphere / cloud actor in World's levels. Returns how many were removed. */
	int32 RemoveFogAtmosphereAndClouds(UWorld* World);

	/** Puts the gradient sky on every mesh slot in World that uses M_SimpleSkyDome. Returns how many slots changed. */
	int32 ApplyGradientSky(UWorld* World);

	/**
	 * Makes sure World has the sky mesh with the gradient sky: re-applies the gradient to the template's sky sphere, or
	 * spawns one like it (SM_SkySphere at x400) when there is none. Returns true when it spawned one.
	 */
	bool EnsureGradientSkyMesh(UWorld* World);

	/** The gradient sky material (transient, built once, compiles asynchronously). */
	class UMaterial* GetGradientSkyMaterial();

	// --- Level lights vs the USD light rig ---------------------------------------------------------------------------
	//
	// The template's DirectionalLight and SkyLight are the scene's light until the USD light rig has its own: a
	// DistantLight ("sun") and a DomeLight ("sky", see TheatreDefaultLightRig). One sun and one sky: a level light is
	// deleted (its actor; the template level is unsaved) once the stage has a light of that kind under /world/*/lightrig
	// or master carries the rig's marker - so a scene that never had the rig, or a render of a master saved before it
	// was added, still renders with the level lights instead of black. Checked whenever a stage actor's stage changes
	// or a lightrig prim resyncs, in the editor and in the render child.

	/** The template level's DirectionalLight / SkyLight components, recorded when the template loaded. */
	TArray<class ULightComponentBase*> GetTemplateLights();

	/**
	 * Detached copies of the template's DirectionalLight / SkyLight, taken when it loaded: the values "sun" and "sky"
	 * are made from (TheatreDefaultLightRig), still there after SyncLevelLights deletes the template's own.
	 */
	TArray<class ULightComponentBase*> GetTemplateLightDefaults();

	/** What the stage's light rig holds. */
	struct FRigLights
	{
		int32 NumDistant = 0;
		int32 NumDome = 0;
	};
	FRigLights CountRigLights(const UE::FUsdStage& Stage);

	// --- The sky (TheatreSky) ---------------------------------------------------------------------------------------

	/** The HDRI sky material: the dome's image, rotated like the dome, times the tint (transient, built once). */
	class UMaterial* GetHdriSkyMaterial();

	/** Whether Material is (an instance of) the gradient or the HDRI sky material. */
	bool IsTheatreSkyMaterial(class UMaterialInterface* Material);

	/**
	 * Puts State on every Theatre sky mesh slot in World: the HDRI material with HdriTexture in HDRI mode (when there is
	 * a texture), else the gradient. Returns the slots updated.
	 */
	int32 SetSkyMesh(UWorld* World, const TheatreSky::FState& State, class UTexture2D* HdriTexture);

	/**
	 * "Show sky" (viewport top bar): whether the sky mesh - the gradient or the HDRI behind the scene - is drawn. Per user
	 * (GEditorPerProjectIni [Theatre.Viewport] bShowSkyBackground, default on). Viewport only: always on in the render
	 * child, and never written to USD. The scene's light does not change with it: the rig's sky light lights from its
	 * own cube of the same image (SyncSky), not from the mesh. A level sky light with no rig dome captures the mesh in
	 * real time, so in such a scene hiding it also takes the sky's light away.
	 */
	bool IsSkyBackgroundShown();

	/**
	 * Shows or hides every Theatre sky mesh in World: shown when IsSkyBackgroundShown and the rig dome is not hidden in USD
	 * (SyncSky records that per world; a hidden dome is black behind the scene in renders too). Returns the meshes changed.
	 */
	int32 ApplySkyBackgroundVisibility(UWorld* World);

	/**
	 * The stage's rig dome, at the stage actor's current time, onto the sky mesh in its world and onto the sky light the
	 * dome became (lit from a cube of the same gradient). Runs on stage, light-rig and time changes.
	 */
	void SyncSky(AUsdStageActor* StageActor);

	/**
	 * SyncSky for a TIME change: only when the dome's state read at the new time differs from the last one synced this way.
	 * SyncSky's sky-mesh pass walks every actor, mesh and material slot in the world, and playback changes time every
	 * frame step - on a large set (cor sc_02, thousands of components) that froze playback for seconds per tick, then the
	 * timeline's fixed-step catch-up made it spiral (main agent 2026-11-04, Insights trace). Stage / light-rig changes still
	 * call SyncSky directly.
	 */
	void SyncSkyIfChanged(AUsdStageActor* StageActor);

	/**
	 * One sun and one sky: deletes each template level light (its actor) once the rig has its kind, or once the scene's
	 * lights live in USD (TheatreDefaultLightRig::HasMarker) - so a "sun" or "sky" deleted from the rig stays deleted.
	 * A scene that never had the rig keeps them (on), so it does not render black. Returns the rig counts.
	 */
	FRigLights SyncLevelLights(const TArray<class ULightComponentBase*>& LevelLights, const UE::FUsdStage& Stage);

	// --- Time of day (TheatreSky::EMode::TimeOfDay) -------------------------------------------------------------------

	/** World's time-of-day actor (sky atmosphere + volumetric clouds + height fog), or null. */
	class AActor* FindTimeOfDayActor(UWorld* World);

	/**
	 * Makes World's time-of-day actor (transient, not in the Outliner, never saved) if it has none and sets it from
	 * TimeOfDay: haze and dust in the atmosphere, cloud coverage, fog density. Returns the actor.
	 */
	class AActor* ApplyTimeOfDay(UWorld* World, const TheatreSky::FTimeOfDay& TimeOfDay);

	/** Destroys World's time-of-day actor: an HDRI or gradient sky has no atmosphere, clouds or fog. */
	void RemoveTimeOfDay(UWorld* World);

	/** The rig's sky light captures the atmosphere in real time, and the rig sun becomes the atmosphere's sun. */
	void UseTimeOfDayLights(AUsdStageActor* StageActor, class USkyLightComponent* Sky);

	/**
	 * Points the rig sun and sets its intensity from what drives it - the time of day, or the sun found in the HDRI seen
	 * through the dome's rotation - when that changed since it last did (TheatreSky::SunKeyAttr). Writes the stage's
	 * edit target. Not in a render child, not for a gradient sky. Returns true when it wrote.
	 */
	bool DriveSun(AUsdStageActor* StageActor);

	/** DriveSun on the next tick (never from inside a USD change notice). */
	void ScheduleDriveSun(AUsdStageActor* StageActor);
}
