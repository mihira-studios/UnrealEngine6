// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "UsdWrappers/ForwardDeclarations.h"

class AUsdStageActor;
class UTextureCube;
class UWorld;

/**
 * The scene's sky, owned by the light rig's dome ("sky", TheatreDefaultLightRig).
 *
 * Gradient mode (step 2): the dome carries the gradient as light inputs -
 *   color3f inputs:theatre:sky:zenithColor / horizonColor / groundColor, float inputs:theatre:sky:blend
 * - so they are saved in USD, can be overridden per shot (the shot-exit keying covers inputs:*), and reach renders.
 * Theatre shows them on the sky mesh (TheatreLevelEnvironment) and lights the scene from a cube built from the same
 * gradient (Unreal's sky light, specified-cubemap mode), so what you see and what lights the scene agree. The dome's
 * intensity and colour scale both.
 *
 * Other USD apps do not know these inputs. For them the gradient is baked into a lat-long EXR next to master
 * (master/lights/<dome>_gradient.exr) and set as the dome's inputs:texture:file in master, so Houdini/Karma show and
 * light the same sky. The bake follows master's values; a per-shot gradient override shows in Theatre only.
 */
struct FTheatreSkyGradient
{
	FLinearColor Zenith = FLinearColor(0.16f, 0.26f, 0.48f);
	FLinearColor Horizon = FLinearColor(0.48f, 0.54f, 0.60f);
	FLinearColor Ground = FLinearColor(0.10f, 0.09f, 0.08f);
	/** How fast the zenith colour takes over above the horizon: <1 sooner, >1 later. */
	float Blend = 0.6f;

	bool operator==(const FTheatreSkyGradient& Other) const
	{
		return Zenith == Other.Zenith && Horizon == Other.Horizon && Ground == Other.Ground && Blend == Other.Blend;
	}
	bool operator!=(const FTheatreSkyGradient& Other) const
	{
		return !(*this == Other);
	}
};

namespace TheatreSky
{
	/** Light input names on the dome. */
	THEATRE_API extern const TCHAR* ZenithAttr;
	THEATRE_API extern const TCHAR* HorizonAttr;
	THEATRE_API extern const TCHAR* GroundAttr;
	THEATRE_API extern const TCHAR* BlendAttr;

	/** The gradient's colour for a direction whose up component (sine of elevation) is Up. Same as the sky mesh. */
	THEATRE_API FLinearColor Evaluate(const FTheatreSkyGradient& Gradient, float Up);

	/** Lat-long image of the gradient, top row straight up, Width x Width/2, linear. */
	THEATRE_API TArray<FLinearColor> MakeLatLong(const FTheatreSkyGradient& Gradient, int32 Width);

	/** Writes a float RGBA EXR. */
	THEATRE_API bool WriteExr(const TArray<FLinearColor>& Pixels, int32 Width, int32 Height, const FString& FilePath);

	/**
	 * A transient cubemap from a lat-long image (built by the engine's long-lat cube path, as for a .hdr import). It has
	 * no import data, so the stage actor's write-back never authors a texture path from it.
	 */
	THEATRE_API UTextureCube* MakeCubeFromLatLong(const TArray<FLinearColor>& Pixels, int32 Width, int32 Height);

	/** Path of the first DomeLight directly under a /world/<scope>/lightrig, or empty. */
	THEATRE_API FString FindRigDome(const UE::FUsdStage& Stage);

	/** The dome's gradient at Time (inputs missing on the prim keep the defaults). False if there is no such prim. */
	THEATRE_API bool ReadGradient(const UE::FUsdStage& Stage, const FString& DomePath, double Time, FTheatreSkyGradient& OutGradient);

	/** Whether the dome has an image (inputs:texture:file authored and not empty). */
	THEATRE_API bool HasTexture(const UE::FUsdStage& Stage, const FString& DomePath);

	/** The dome's colour x intensity x 2^exposure at Time (white if absent). */
	THEATRE_API FLinearColor ReadTint(const UE::FUsdStage& Stage, const FString& DomePath, double Time);

	/** Writes the gradient inputs (defaults, not samples) on the stage's current edit target. */
	THEATRE_API bool WriteGradient(const UE::FUsdStage& Stage, const FString& DomePath, const FTheatreSkyGradient& Gradient);

	/**
	 * Bakes master's gradient for the dome (its inputs as authored in the *_master.usda layer, defaults where unset) to
	 * <master dir>/lights/<dome name>_gradient.exr and points the dome's texture:file (latlong) at it, in master.
	 * Returns the file written, or empty on failure.
	 */
	THEATRE_API FString BakeMasterGradient(const UE::FUsdStage& Stage, const FString& DomePath);

	/** UpdateMasterTexture for the editor stage actor, half a second after the last call (gradient drags call it a lot). */
	THEATRE_API void ScheduleBake(AUsdStageActor* StageActor, const FString& DomePath);

	/** The first USD stage actor in World. */
	THEATRE_API AUsdStageActor* FindStageActor(UWorld* World);

	// --- HDRI mode (step 3) and the dome's rotation (step 4) ------------------------------------------------------------
	//
	// inputs:theatre:sky:mode   token "gradient" | "hdri" | "timeofday" (per shot: keyed like any light input)
	// inputs:theatre:sky:hdri   asset, the chosen HDRI (.exr / .hdr, lat-long), authored in master - an asset path
	//                           cannot travel through the shot clips, so every shot shares one image
	// inputs:texture:file       what other apps use: master's HDRI in hdri mode, the baked gradient otherwise
	//
	// Orientation follows USD (OpenEXR lat-long, pole +Y in the dome's own space, longitude 0 = +Z, the dome's full
	// transform applied), so Houdini/Karma and Theatre point the image the same way. Unreal's own long-lat convention
	// differs (a half turn, and its up is Z), so Theatre resamples the image into Unreal's convention for the lighting
	// cube and the sky mesh samples the original with the same mapping.

	THEATRE_API extern const TCHAR* ModeAttr;
	THEATRE_API extern const TCHAR* HdriAttr;

	enum class EMode : uint8
	{
		Gradient,
		Hdri,
		/** Time of day: Unreal's sky atmosphere, volumetric clouds and height fog, the sun placed from date, time and place. */
		TimeOfDay
	};

	// --- Time of day ---------------------------------------------------------------------------------------------------
	//
	// inputs:theatre:sky:mode = "timeofday". The setup is light inputs on the dome too (inputs:theatre:tod:*), so it is
	// saved in USD, keyed per shot like the gradient and reaches renders. Theatre shows it with an atmosphere, clouds and
	// fog that are not in USD (TheatreLevelEnvironment, one transient actor kept out of the Outliner) and drives the rig's
	// sun from it: direction from the sun's position for the date, time and place, intensity = the clear-sky sun
	// intensity, dimmed by clouds and off at night. Unreal's atmosphere adds the low-sun dimming and colour itself; other
	// apps get the sun's direction and intensity, not the atmosphere.
	//
	// What last drove the sun is kept as inputs:theatre:sky:sunKey on the dome. The sun is re-driven only when what drives
	// it (the time of day, or the HDRI and its rotation) no longer matches the key, so a hand edit to the sun sticks
	// until one of those changes.

	THEATRE_API extern const TCHAR* SunKeyAttr;

	struct FLatLongImage;

	struct FTimeOfDay
	{
		/** Degrees, north positive. */
		float Latitude = 34.05f;
		/** Degrees, east positive. */
		float Longitude = -118.25f;
		/** Local time zone, hours from UTC (no daylight saving: put it in the offset). */
		float UtcOffset = -8.f;
		int32 Year = 2026;
		int32 Month = 6;
		int32 Day = 21;
		/** Local clock time, hours 0..24. */
		float Hour = 12.f;
		/** The compass heading of Unreal's +X axis, degrees clockwise from north (0: +X is north, +Y east). */
		float North = 0.f;
		/** 0 clear .. 1 overcast. */
		float Clouds = 0.f;
		// Fixed at Unreal's own defaults: not read from or written to USD, and not shown in Details.
		/** 0 none .. 1 thick ground fog. 0.3 = Unreal's default height fog (density 0.02). */
		float Fog = 0.3f;
		/** 0 clean air .. 1 heavy haze. 0 = Unreal's default atmosphere. */
		float Haze = 0.f;
		/** 0 none .. 1 desert dust (warm, absorbing haze). 0 = Unreal's default atmosphere. */
		float Dust = 0.f;
		/** The sun's intensity under a clear sky with the sun up high. 10 = Unreal's default directional light. */
		float SunIntensity = 10.f;

		bool operator==(const FTimeOfDay& Other) const = default;
	};

	/** The dome's time of day at Time (inputs missing keep the defaults). False if there is no such prim. */
	THEATRE_API bool ReadTimeOfDay(const UE::FUsdStage& Stage, const FString& DomePath, double Time, FTimeOfDay& OutTimeOfDay);

	/** Whether the dome has a time of day set (its time input has a value). */
	THEATRE_API bool HasTimeOfDay(const UE::FUsdStage& Stage, const FString& DomePath);

	/** Writes every time-of-day input (defaults) on the stage's current edit target. */
	THEATRE_API bool WriteTimeOfDay(const UE::FUsdStage& Stage, const FString& DomePath, const FTimeOfDay& TimeOfDay);

	/** The sun's elevation (degrees above the horizon) and azimuth (degrees clockwise from north) - NOAA's formulae. */
	THEATRE_API void SunPosition(const FTimeOfDay& TimeOfDay, double& OutElevation, double& OutAzimuth);

	/** Unit Unreal world direction towards the sun for the time of day (through FTimeOfDay::North). */
	THEATRE_API FVector SunDirection(const FTimeOfDay& TimeOfDay);

	/** The intensity the sun gets for the time of day: SunIntensity, dimmed by clouds, fading to 0 just below the horizon. */
	THEATRE_API float SunIntensityFor(const FTimeOfDay& TimeOfDay);

	/** The key of a time of day (see SunKeyAttr). */
	THEATRE_API FString MakeSunKey(const FTimeOfDay& TimeOfDay);

	// --- The sun in an HDRI ----------------------------------------------------------------------------------------------

	struct FSunEstimate
	{
		/** False when the image has no clear sun (overcast): no direction worth using, intensity 0. */
		bool bFound = false;
		/** Centre of the sun in the image (USD lat-long UV). */
		FVector2D UV = FVector2D::ZeroVector;
		/** Angular radius it covers, degrees (what PaintOutSun replaces). */
		double RadiusDegrees = 0.0;
		/** Illuminance the sun adds above the sky around it (radiance x solid angle, the image's own units). */
		double Illuminance = 0.0;
		/** The sun's colour, brightest channel 1. */
		FLinearColor Color = FLinearColor::White;
		/** The sky around the sun, painted in its place by PaintOutSun. */
		FLinearColor Background = FLinearColor::Black;
	};

	/** Finds the sun in a lat-long image (USD convention): the brightest region, if it stands out from the sky. */
	THEATRE_API FSunEstimate FindSun(const FLatLongImage& Image);

	/** Replaces the sun's disc (and a soft edge) with the sky around it, so lighting from the image carries no second sun. */
	THEATRE_API void PaintOutSun(FLatLongImage& Image, const FSunEstimate& Sun);

	/** The Unreal world direction of a USD lat-long UV, through DomeFromUe (inverse of DomeUV). */
	THEATRE_API FVector DirectionFromDomeUV(const FVector2D& UV, const FMatrix44d& DomeFromUe);

	/** The key of an HDRI sun (see SunKeyAttr): the file, its time stamp, the dome's rotation and its intensity. */
	THEATRE_API FString MakeHdriSunKey(const FString& File, const FDateTime& FileTime, const FMatrix44d& DomeFromUe, const FLinearColor& Tint);

	/** The dome's sunKey at Time, or empty. */
	THEATRE_API FString ReadSunKey(const UE::FUsdStage& Stage, const FString& DomePath, double Time);

	/**
	 * Points the rig sun (DistantLight at SunPath) at the sun - its light travels opposite Direction (Unreal world, towards
	 * the sun) - keeping its position and scale, sets its intensity (and colour, when given), and records Key on the dome.
	 * All on the stage's current edit target. The sun must have a single xformOp:transform or a translate/rotate/scale
	 * stack (Theatre's rig and add_light write those); anything else is left as it is and false returned.
	 */
	THEATRE_API bool WriteSun(const UE::FUsdStage& Stage, const FString& SunPath, const FVector& Direction, float Intensity,
		const FLinearColor* Color, const FString& DomePath, const FString& Key);

	/** Path of the first DistantLight directly under a /world/<scope>/lightrig, or empty. */
	THEATRE_API FString FindRigSun(const UE::FUsdStage& Stage);

	/** The way the sun light points at the sun (its local +Z) in Unreal's world at Time. False if there is no such light. */
	THEATRE_API bool ReadSunDirection(const UE::FUsdStage& Stage, const FString& SunPath, double Time, FVector& OutDirection);

	/** A named place for the time of day: where it is and its clock (standard offset, plus its daylight-saving rule). */
	struct FPlace
	{
		enum class EDaylightSaving : uint8 { None, UnitedStates, Europe };

		const TCHAR* Name;
		float Latitude;
		float Longitude;
		/** Hours from UTC outside daylight saving. */
		float StandardOffset;
		EDaylightSaving DaylightSaving;
	};

	/** The places offered in the Sky's Place list, in order. */
	THEATRE_API TConstArrayView<FPlace> GetPlaces();

	/** The place at this latitude/longitude (within ~1 km), or INDEX_NONE. */
	THEATRE_API int32 FindPlace(float Latitude, float Longitude);

	/** The place's clock offset from UTC on a date: its standard offset, plus 1 inside its daylight-saving period. */
	THEATRE_API float PlaceUtcOffset(const FPlace& Place, int32 Year, int32 Month, int32 Day);

	/** Everything Theatre shows for the dome at one time. */
	struct FState
	{
		EMode Mode = EMode::Gradient;
		FTheatreSkyGradient Gradient;
		FTimeOfDay TimeOfDay;
		/** colour x intensity x 2^exposure. */
		FLinearColor Tint = FLinearColor::White;
		/** Resolved absolute path of the HDRI, empty if none. */
		FString HdriFile;
		/**
		 * Rows map an Unreal world direction to the dome's local USD direction (rotation only). The default is an
		 * unrotated dome on a Y-up stage: USD (x, y, z) is Unreal (x, z, y), so its pole (local +Y) is Unreal up.
		 */
		FMatrix44d DomeFromUe = FMatrix44d(
			FPlane4d(1, 0, 0, 0), FPlane4d(0, 0, 1, 0), FPlane4d(0, 1, 0, 0), FPlane4d(0, 0, 0, 1));
		/** The dome's USD visibility at the time (inherited, as the light translator reads it). Hidden: no sky shown. */
		bool bVisible = true;
	};

	THEATRE_API bool ReadState(const UE::FUsdStage& Stage, const FString& DomePath, double Time, FState& OutState);

	/** USD lat-long UV (u right, v down, both 0..1) of an Unreal world direction, through DomeFromUe. */
	THEATRE_API FVector2D DomeUV(const FVector& UeDirection, const FMatrix44d& DomeFromUe);

	/** The Unreal world direction the engine's long-lat cube build reads pixel (U, V) for (inverse of its lookup). */
	THEATRE_API FVector UeLatLongDirection(double U, double V);

	struct FLatLongImage
	{
		TArray<FLinearColor> Pixels;
		int32 Width = 0;
		int32 Height = 0;

		/** Bilinear, u wrapping, v clamped. */
		THEATRE_API FLinearColor Sample(const FVector2D& UV) const;
	};

	/** Loads an .exr/.hdr (or any image the engine reads) as linear float, box-shrunk to at most MaxWidth wide. */
	THEATRE_API bool LoadLatLong(const FString& FilePath, FLatLongImage& OutImage, int32 MaxWidth = 4096);

	/** Src (USD convention) seen through DomeFromUe, as a Width x Width/2 lat-long in Unreal's convention. */
	THEATRE_API TArray<FLinearColor> ResampleForUnreal(const FLatLongImage& Src, const FMatrix44d& DomeFromUe, int32 Width);

	/** A transient float texture of the image for the sky mesh (no mips: the u seam must not blur). */
	THEATRE_API class UTexture2D* MakeSkyTexture(const FLatLongImage& Image);

	/** Sets the mode on the current edit target. */
	THEATRE_API bool WriteMode(const UE::FUsdStage& Stage, const FString& DomePath, EMode Mode);

	/** Sets the HDRI in master (relative to master when it lives under master's folder), or clears it (empty). */
	THEATRE_API bool WriteHdri(const UE::FUsdStage& Stage, const FString& DomePath, const FString& AbsoluteFile);

	/**
	 * Points the dome's texture:file in master at what other apps should see: master's HDRI in hdri mode, otherwise the
	 * baked gradient (BakeMasterGradient). Returns the file used.
	 */
	THEATRE_API FString UpdateMasterTexture(const UE::FUsdStage& Stage, const FString& DomePath);

	/**
	 * Makes the dome's image show as the background in Karma (Houdini), not only light the scene: authors
	 * inputs:karma:light:renderlightgeo = true in master unless master already has an opinion on it (so turning it
	 * off in Houdini sticks). Blender and Unreal ignore the attribute. Returns true when it wrote.
	 */
	THEATRE_API bool EnsureVisibleToCamera(const UE::FUsdStage& Stage, const FString& DomePath);
}
