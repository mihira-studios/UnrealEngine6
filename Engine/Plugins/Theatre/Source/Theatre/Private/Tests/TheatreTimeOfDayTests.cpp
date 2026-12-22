// Copyright Mihira Visual Labs Pvt Ltd.

// The time-of-day sky and the sun it drives (TheatreSky, TheatreLevelEnvironment):
//   Theatre.Sky.SunPosition       NOAA sun position against reference values, and the north convention of SunDirection
//   Theatre.Sky.HdriSun           the sun found in a synthetic HDRI (direction, light, overcast), painted out, UV round trip
//   Theatre.Sky.TimeOfDayUsd      time-of-day inputs round trip, the mode token, WriteSun into the sun's transform and
//                                 back through the light translator (the Unreal light shines away from the sun)
//   Theatre.Level.TimeOfDayActor  the atmosphere/clouds/fog actor: transient, out of the Outliner, removed again

#include "TheatreLevelEnvironment.h"
#include "TheatreSky.h"

#if WITH_DEV_AUTOMATION_TESTS && USE_USD_SDK

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "USDAssetCache3.h"
#include "USDInfoCacheObject.h"
#include "USDPrimLinkCacheObject.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdGeomBBoxCache.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/UsdTyped.h"
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdLux/lightAPI.h"
#include "USDIncludesEnd.h"

namespace TheatreTimeOfDayTestsImpl
{
	TheatreSky::FTimeOfDay Make(float Latitude, float Longitude, float UtcOffset, int32 Year, int32 Month, int32 Day, float Hour)
	{
		TheatreSky::FTimeOfDay T;
		T.Latitude = Latitude;
		T.Longitude = Longitude;
		T.UtcOffset = UtcOffset;
		T.Year = Year;
		T.Month = Month;
		T.Day = Day;
		T.Hour = Hour;
		return T;
	}

	/** Uniform sky of Sky, plus a disc of Sun radiance RadiusDeg wide around the dome-local direction at UV. */
	TheatreSky::FLatLongImage MakeImage(int32 Width, float Sky, float Sun, const FVector2D& SunUV, double RadiusDeg)
	{
		TheatreSky::FLatLongImage Image;
		Image.Width = Width;
		Image.Height = Width / 2;
		Image.Pixels.Init(FLinearColor(Sky, Sky, Sky, 1.f), Image.Width * Image.Height);
		const FMatrix44d Identity = FMatrix44d::Identity;
		const FVector Centre = TheatreSky::DirectionFromDomeUV(SunUV, Identity);
		const double CosMax = FMath::Cos(FMath::DegreesToRadians(RadiusDeg));
		for (int32 Y = 0; Y < Image.Height; ++Y)
		{
			for (int32 X = 0; X < Image.Width; ++X)
			{
				const FVector D = TheatreSky::DirectionFromDomeUV(FVector2D((X + 0.5) / Image.Width, (Y + 0.5) / Image.Height), Identity);
				if (FVector::DotProduct(D, Centre) >= CosMax)
				{
					Image.Pixels[Y * Image.Width + X] = FLinearColor(Sun, Sun * 0.9f, Sun * 0.8f, 1.f);
				}
			}
		}
		return Image;
	}

	float MaxLuminanceNear(const TheatreSky::FLatLongImage& Image, const FVector2D& UV, double Degrees)
	{
		const FVector Centre = TheatreSky::DirectionFromDomeUV(UV, FMatrix44d::Identity);
		const double CosMax = FMath::Cos(FMath::DegreesToRadians(Degrees));
		float Max = 0.f;
		for (int32 Y = 0; Y < Image.Height; ++Y)
		{
			for (int32 X = 0; X < Image.Width; ++X)
			{
				const FVector D = TheatreSky::DirectionFromDomeUV(FVector2D((X + 0.5) / Image.Width, (Y + 0.5) / Image.Height), FMatrix44d::Identity);
				if (FVector::DotProduct(D, Centre) >= CosMax)
				{
					const FLinearColor& C = Image.Pixels[Y * Image.Width + X];
					Max = FMath::Max(Max, 0.2126f * C.R + 0.7152f * C.G + 0.0722f * C.B);
				}
			}
		}
		return Max;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSunPositionTest,
	"Theatre.Sky.SunPosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSunPositionTest::RunTest(const FString&)
{
	using namespace TheatreTimeOfDayTestsImpl;
	double Elevation = 0.0, Azimuth = 0.0;

	// June solstice, 31 N, solar noon (lon -90 in UTC-6: clock noon + ~2 min): elevation 90 - (31 - 23.44), due south.
	TheatreSky::SunPosition(Make(31.f, -90.f, -6.f, 2026, 6, 21, 12.03f), Elevation, Azimuth);
	TestNearlyEqual(TEXT("solstice noon elevation"), Elevation, 82.4, 0.5);
	TestNearlyEqual(TEXT("solstice noon azimuth (south)"), Azimuth, 180.0, 5.0);

	// March equinox at the equator, solar noon: overhead.
	TheatreSky::SunPosition(Make(0.f, 0.f, 0.f, 2026, 3, 20, 12.12f), Elevation, Azimuth);
	TestTrue(TEXT("equinox equator noon nearly overhead"), Elevation > 88.0);

	// "6 am cloudy desert texas", 26 Oct (CDT, UTC-5): West Texas sits far west in its zone, so the sun rises ~08:05;
	// at 6 am it is night (about -28 degrees), below the eastern horizon.
	TheatreSky::SunPosition(Make(31.f, -104.5f, -5.f, 2026, 10, 26, 6.f), Elevation, Azimuth);
	TestTrue(TEXT("6 am Texas October: below the horizon"), Elevation < 0.0);
	TestTrue(TEXT("6 am: east"), Azimuth > 60.0 && Azimuth < 120.0);
	// 9 am the same day: about 10 degrees up in the east-south-east.
	TheatreSky::SunPosition(Make(31.f, -104.5f, -5.f, 2026, 10, 26, 9.f), Elevation, Azimuth);
	TestTrue(TEXT("9 am: up"), Elevation > 5.0 && Elevation < 20.0);
	TestTrue(TEXT("9 am: south-east"), Azimuth > 100.0 && Azimuth < 160.0);

	// Southern hemisphere noon: the sun is north.
	TheatreSky::SunPosition(Make(-33.9f, 151.2f, 10.f, 2026, 6, 21, 11.95f), Elevation, Azimuth);
	TestTrue(TEXT("Sydney June noon: north"), Azimuth < 10.0 || Azimuth > 350.0);

	// North convention: +X is north by default, so a southern noon sun lies towards -X; with +X pointing east (North =
	// 90) south is +Y (clockwise from +X seen from above).
	TheatreSky::FTimeOfDay Noon = Make(45.f, 0.f, 0.f, 2026, 6, 21, 12.f);
	FVector D = TheatreSky::SunDirection(Noon);
	TestTrue(TEXT("noon sun south = -X"), D.X < -0.3 && FMath::Abs(D.Y) < 0.1 && D.Z > 0.5);
	Noon.North = 90.f;
	D = TheatreSky::SunDirection(Noon);
	TestTrue(TEXT("North 90: south = +Y"), D.Y > 0.3 && FMath::Abs(D.X) < 0.1);
	TestNearlyEqual(TEXT("unit direction"), D.Size(), 1.0, 1e-6);

	// Intensity: full at noon, cloud share, off at night.
	Noon.SunIntensity = 6.f;
	TestNearlyEqual(TEXT("clear noon intensity"), TheatreSky::SunIntensityFor(Noon), 6.f, 1e-4f);
	Noon.Clouds = 1.f;
	TestNearlyEqual(TEXT("overcast noon intensity"), TheatreSky::SunIntensityFor(Noon), 6.f * 0.4f, 1e-4f);
	TestEqual(TEXT("midnight intensity"), TheatreSky::SunIntensityFor(Make(45.f, 0.f, 0.f, 2026, 6, 21, 0.f)), 0.f);

	// The key follows what moves the sun, not the fog.
	TheatreSky::FTimeOfDay A = Make(45.f, 0.f, 0.f, 2026, 6, 21, 12.f), B = A;
	B.Fog = 0.8f;
	TestEqual(TEXT("fog does not change the sun key"), TheatreSky::MakeSunKey(A), TheatreSky::MakeSunKey(B));
	B.Hour = 13.f;
	TestNotEqual(TEXT("the hour does"), TheatreSky::MakeSunKey(A), TheatreSky::MakeSunKey(B));

	// Places: found by their coordinates, and their clock follows daylight saving.
	const TConstArrayView<TheatreSky::FPlace> Places = TheatreSky::GetPlaces();
	TestEqual(TEXT("nine places"), Places.Num(), 9);
	const int32 NewYork = TheatreSky::FindPlace(40.7128f, -74.006f);
	const int32 London = TheatreSky::FindPlace(51.5074f, -0.1278f);
	const int32 Kathmandu = TheatreSky::FindPlace(27.7172f, 85.324f);
	TestTrue(TEXT("places found"), NewYork != INDEX_NONE && London != INDEX_NONE && Kathmandu != INDEX_NONE);
	TestEqual(TEXT("not a place"), TheatreSky::FindPlace(31.f, -104.5f), int32(INDEX_NONE));
	if (NewYork != INDEX_NONE && London != INDEX_NONE && Kathmandu != INDEX_NONE)
	{
		// 2026: US summer time 8 Mar .. 1 Nov, European 29 Mar .. 25 Oct.
		TestEqual(TEXT("New York, January"), TheatreSky::PlaceUtcOffset(Places[NewYork], 2026, 1, 15), -5.f);
		TestEqual(TEXT("New York, 8 March"), TheatreSky::PlaceUtcOffset(Places[NewYork], 2026, 3, 8), -4.f);
		TestEqual(TEXT("New York, 7 March"), TheatreSky::PlaceUtcOffset(Places[NewYork], 2026, 3, 7), -5.f);
		TestEqual(TEXT("New York, 31 October"), TheatreSky::PlaceUtcOffset(Places[NewYork], 2026, 10, 31), -4.f);
		TestEqual(TEXT("New York, 1 November"), TheatreSky::PlaceUtcOffset(Places[NewYork], 2026, 11, 1), -5.f);
		TestEqual(TEXT("London, 28 March"), TheatreSky::PlaceUtcOffset(Places[London], 2026, 3, 28), 0.f);
		TestEqual(TEXT("London, 29 March"), TheatreSky::PlaceUtcOffset(Places[London], 2026, 3, 29), 1.f);
		TestEqual(TEXT("London, 24 October"), TheatreSky::PlaceUtcOffset(Places[London], 2026, 10, 24), 1.f);
		TestEqual(TEXT("London, 25 October"), TheatreSky::PlaceUtcOffset(Places[London], 2026, 10, 25), 0.f);
		TestEqual(TEXT("Kathmandu, July"), TheatreSky::PlaceUtcOffset(Places[Kathmandu], 2026, 7, 1), 5.75f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreHdriSunTest,
	"Theatre.Sky.HdriSun",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreHdriSunTest::RunTest(const FString&)
{
	using namespace TheatreTimeOfDayTestsImpl;

	// UV <-> direction round trip through a rotated dome.
	const FMatrix44d Rotated = FMatrix44d(FRotationMatrix(FRotator(10.0, 70.0, -5.0)));
	for (const FVector2D UV : {FVector2D(0.1, 0.3), FVector2D(0.65, 0.42), FVector2D(0.9, 0.7)})
	{
		const FVector Direction = TheatreSky::DirectionFromDomeUV(UV, Rotated);
		const FVector2D Back = TheatreSky::DomeUV(Direction, Rotated);
		TestTrue(*FString::Printf(TEXT("UV round trip %s"), *UV.ToString()), Back.Equals(UV, 1e-6));
	}

	// A clear sky: sun disc 1.5 degrees across... radius, 30 degrees up.
	const FVector2D SunUV(0.3, 0.5 - 30.0 / 180.0);
	const double Radius = 1.5;
	TheatreSky::FLatLongImage Image = MakeImage(1024, 0.5f, 4000.f, SunUV, Radius);
	const TheatreSky::FSunEstimate Sun = TheatreSky::FindSun(Image);
	TestTrue(TEXT("sun found"), Sun.bFound);
	const FVector Found = TheatreSky::DirectionFromDomeUV(Sun.UV, FMatrix44d::Identity);
	const FVector Expected = TheatreSky::DirectionFromDomeUV(SunUV, FMatrix44d::Identity);
	TestTrue(TEXT("sun direction within 0.3 degrees"), FVector::DotProduct(Found, Expected) > FMath::Cos(FMath::DegreesToRadians(0.3)));
	// The light it adds: (L_sun - L_sky) x the disc's solid angle, luminance of (1, 0.9, 0.8) x 4000.
	const double DiscLuminance = 0.2126 * 4000.0 + 0.7152 * 3600.0 + 0.0722 * 3200.0 - 0.5;
	const double Expect = DiscLuminance * 2.0 * UE_DOUBLE_PI * (1.0 - FMath::Cos(FMath::DegreesToRadians(Radius)));
	TestNearlyEqual(TEXT("sun illuminance within 15%"), Sun.Illuminance / Expect, 1.0, 0.15);
	TestTrue(TEXT("sun colour warm, brightest channel 1"), FMath::IsNearlyEqual(Sun.Color.R, 1.f, 0.01f) && Sun.Color.B < Sun.Color.G);
	TestNearlyEqual(TEXT("background is the sky"), Sun.Background.R, 0.5f, 0.01f);

	// Painted out: nothing near the sun is brighter than the sky any more; far away nothing changed.
	TheatreSky::FLatLongImage Painted = Image;
	TheatreSky::PaintOutSun(Painted, Sun);
	TestTrue(TEXT("painted out"), MaxLuminanceNear(Painted, SunUV, Radius * 2.0) <= 0.5f * 1.01f);
	TestTrue(TEXT("rest untouched"), Painted.Pixels[10] == Image.Pixels[10]);

	// Overcast: a bright patch, not a sun - no direction worth using, no intensity, nothing painted.
	TheatreSky::FLatLongImage Overcast = MakeImage(512, 1.f, 1.6f, SunUV, 20.0);
	const TheatreSky::FSunEstimate None = TheatreSky::FindSun(Overcast);
	TestFalse(TEXT("overcast: no sun"), None.bFound);
	TestEqual(TEXT("overcast: no light"), None.Illuminance, 0.0);
	TheatreSky::FLatLongImage OvercastPainted = Overcast;
	TheatreSky::PaintOutSun(OvercastPainted, None);
	TestTrue(TEXT("overcast: nothing painted"), OvercastPainted.Pixels == Overcast.Pixels);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreTimeOfDayUsdTest,
	"Theatre.Sky.TimeOfDayUsd",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreTimeOfDayUsdTest::RunTest(const FString&)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("TheatreTimeOfDayTests"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
	const FString MasterPath = FPaths::Combine(Dir, TEXT("t_master.usda"));
	// The rig as TheatreDefaultLightRig writes it: one xformOp:transform each; the sun 5.5 m up, scaled 2 on x.
	const FString MasterText = TEXT("#usda 1.0\n(\n    metersPerUnit = 1\n    upAxis = \"Y\"\n)\n\n")
		TEXT("def Scope \"world\"\n{\n    def Scope \"sq01\"\n    {\n        def \"lightrig\"\n        {\n")
		TEXT("            def DomeLight \"sky\"\n            {\n                matrix4d xformOp:transform = ( (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (0, 0, 0, 1) )\n")
		TEXT("                uniform token[] xformOpOrder = [\"xformOp:transform\"]\n            }\n")
		TEXT("            def DistantLight \"sun\"\n            {\n                float inputs:exposure = 1\n")
		TEXT("                matrix4d xformOp:transform = ( (2, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (0, 5.5, 0, 1) )\n")
		TEXT("                uniform token[] xformOpOrder = [\"xformOp:transform\"]\n            }\n        }\n    }\n}\n");
	if (!FFileHelper::SaveStringToFile(MasterText, *MasterPath))
	{
		AddError(TEXT("Failed to write the fixture"));
		return false;
	}
	UE::FUsdStage Stage = UnrealUSDWrapper::OpenStage(*MasterPath, EUsdInitialLoadSet::LoadAll, /*bUseStageCache*/ false, /*bForceReloadLayersFromDisk*/ true);
	if (!TestTrue(TEXT("stage"), (bool)Stage))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Dir, /*RequireExists*/ false, /*Tree*/ true);
	};
	const FString Dome = TheatreSky::FindRigDome(Stage);
	const FString SunPath = TheatreSky::FindRigSun(Stage);
	TestEqual(TEXT("dome"), Dome, FString(TEXT("/world/sq01/lightrig/sky")));
	TestEqual(TEXT("sun"), SunPath, FString(TEXT("/world/sq01/lightrig/sun")));

	// Inputs round trip; an unset dome has no time of day.
	TestFalse(TEXT("no time of day yet"), TheatreSky::HasTimeOfDay(Stage, Dome));
	TheatreSky::FTimeOfDay Written;
	Written.Latitude = 31.f;
	Written.Longitude = -104.5f;
	Written.UtcOffset = -5.f;
	Written.Year = 2026;
	Written.Month = 10;
	Written.Day = 26;
	Written.Hour = 9.25f;
	Written.North = 15.f;
	Written.Clouds = 0.6f;
	TestTrue(TEXT("write time of day"), TheatreSky::WriteTimeOfDay(Stage, Dome, Written));
	TheatreSky::FTimeOfDay Read;
	TestTrue(TEXT("read time of day"), TheatreSky::ReadTimeOfDay(Stage, Dome, 0.0, Read));
	TestTrue(TEXT("time of day round trip"), Read == Written);

	// Fog, haze, dust and the clear sun are fixed at Unreal's defaults: values left in USD are ignored.
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{Stage};
		const pxr::UsdPrim DomePrim = PxrStage->GetPrimAtPath(pxr::SdfPath("/world/sq01/lightrig/sky"));
		DomePrim.CreateAttribute(pxr::TfToken("inputs:theatre:tod:haze"), pxr::SdfValueTypeNames->Float).Set(0.9f);
		DomePrim.CreateAttribute(pxr::TfToken("inputs:theatre:tod:sunIntensity"), pxr::SdfValueTypeNames->Float).Set(3.f);
	}
	TheatreSky::ReadTimeOfDay(Stage, Dome, 0.0, Read);
	TestEqual(TEXT("haze fixed"), Read.Haze, 0.f);
	TestEqual(TEXT("fog fixed"), Read.Fog, 0.3f);
	TestEqual(TEXT("dust fixed"), Read.Dust, 0.f);
	TestEqual(TEXT("clear sun fixed"), Read.SunIntensity, 10.f);
	TestTrue(TEXT("has time of day"), TheatreSky::HasTimeOfDay(Stage, Dome));

	// Mode token, and the state carries the time of day.
	TestTrue(TEXT("write mode"), TheatreSky::WriteMode(Stage, Dome, TheatreSky::EMode::TimeOfDay));
	TheatreSky::FState State;
	TestTrue(TEXT("read state"), TheatreSky::ReadState(Stage, Dome, 0.0, State));
	TestTrue(TEXT("mode time of day"), State.Mode == TheatreSky::EMode::TimeOfDay);
	TestTrue(TEXT("state time of day"), State.TimeOfDay == Written);

	// WriteSun: +Z (local) points at the sun in USD world (Unreal (x, y, z) -> USD (x, z, y)), position and scale kept,
	// intensity through the exposure, key on the dome.
	const FVector ToSun = TheatreSky::SunDirection(Written);
	const float Intensity = TheatreSky::SunIntensityFor(Written);
	const FString Key = TheatreSky::MakeSunKey(Written);
	TestTrue(TEXT("write sun"), TheatreSky::WriteSun(Stage, SunPath, ToSun, Intensity, nullptr, Dome, Key));
	TestEqual(TEXT("sun key"), TheatreSky::ReadSunKey(Stage, Dome, 0.0), Key);

	// Read back the way the sun points: the direction just written (what DriveSun compares against).
	{
		FVector ReadBack;
		TestTrue(TEXT("read sun direction"), TheatreSky::ReadSunDirection(Stage, SunPath, 0.0, ReadBack));
		TestTrue(TEXT("read sun direction = written"), FVector::DotProduct(ReadBack, ToSun.GetSafeNormal()) > 0.99999);
	}
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{Stage};
		const pxr::UsdPrim Sun = PxrStage->GetPrimAtPath(pxr::SdfPath("/world/sq01/lightrig/sun"));
		pxr::GfMatrix4d Local;
		bool bReset = false;
		pxr::UsdGeomXformable(Sun).GetLocalTransformation(&Local, &bReset, pxr::UsdTimeCode::Default());
		const pxr::GfVec3d Z = Local.GetRow3(2);
		TestTrue(TEXT("local +Z at the sun"), FVector(Z[0], Z[2], Z[1]).Equals(ToSun, 1e-5));
		TestNearlyEqual(TEXT("x scale kept"), Local.GetRow3(0).GetLength(), 2.0, 1e-6);
		TestTrue(TEXT("position kept"), Local.GetRow3(3) == pxr::GfVec3d(0, 5.5, 0));
		float Stored = 0.f;
		pxr::UsdLuxLightAPI(Sun).GetIntensityAttr().Get(&Stored);
		TestNearlyEqual(TEXT("intensity x 2^exposure"), Stored * 2.f, Intensity, 1e-4f);
	}

	// Back through the light translator: the Unreal directional light shines away from the sun.
	{
		TStrongObjectPtr<UUsdAssetCache3> AssetCache(NewObject<UUsdAssetCache3>());
		AssetCache->AssetDirectory.Path = GetTransientPackage()->GetPathName();
		TStrongObjectPtr<UUsdInfoCache> InfoCache(NewObject<UUsdInfoCache>(GetTransientPackage(), NAME_None, RF_Transient));
		TStrongObjectPtr<UUsdPrimLinkCache> LinkCache(NewObject<UUsdPrimLinkCache>(GetTransientPackage(), NAME_None, RF_Transient));
		UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
		const EUsdPurpose Purposes = EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide;
		TSharedRef<FUsdSchemaTranslationContext> Ctx = MakeShared<FUsdSchemaTranslationContext>(Stage, *AssetCache);
		Ctx->Level = World->GetCurrentLevel();
		Ctx->ObjectFlags = RF_Transient;
		Ctx->Time = 0.0f;
		Ctx->PurposesToLoad = Purposes;
		Ctx->UsdInfoCache = &InfoCache->GetInner();
		Ctx->PrimLinkCache = &LinkCache->GetInner();
		Ctx->BBoxCache = MakeShared<UE::FUsdGeomBBoxCache>(0.0f, Purposes, /*bUseExtentsHint*/ true, /*bIgnoreVisibility*/ false);
		Ctx->UsdInfoCache->RebuildCacheForSubtrees({UE::FSdfPath::AbsoluteRootPath()}, *Ctx);
		const UE::FUsdTyped Typed(Stage.GetPrimAtPath(UE::FSdfPath(*SunPath)));
		TSharedPtr<FUsdSchemaTranslator> Translator = FUsdSchemaTranslatorRegistry::Get().CreateTranslatorForSchema(Ctx, Typed);
		UDirectionalLightComponent* Light = Translator ? Cast<UDirectionalLightComponent>(Translator->CreateComponents()) : nullptr;
		if (TestNotNull(TEXT("translated sun"), Light))
		{
			const FVector Shines = Light->GetComponentTransform().GetUnitAxis(EAxis::X);
			TestTrue(*FString::Printf(TEXT("Unreal sun shines away from the sun (%s vs %s)"), *Shines.ToString(), *(-ToSun).ToString()),
				Shines.Equals(-ToSun, 1e-3));
		}
		Translator.Reset();
		World->DestroyWorld(false);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreTimeOfDayActorTest,
	"Theatre.Level.TimeOfDayActor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreTimeOfDayActorTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	TestNull(TEXT("none before"), TheatreLevelEnvironment::FindTimeOfDayActor(World));

	TheatreSky::FTimeOfDay TimeOfDay;
	TimeOfDay.Clouds = 0.f;
	TimeOfDay.Fog = 0.5f;
	TimeOfDay.Dust = 1.f;
	AActor* Actor = TheatreLevelEnvironment::ApplyTimeOfDay(World, TimeOfDay);
	if (TestNotNull(TEXT("time-of-day actor"), Actor))
	{
		TestTrue(TEXT("transient (never saved)"), Actor->HasAnyFlags(RF_Transient));
#if WITH_EDITOR
		TestFalse(TEXT("not in the Outliner"), Actor->IsListedInSceneOutliner());
#endif
		USkyAtmosphereComponent* Atmosphere = Actor->FindComponentByClass<USkyAtmosphereComponent>();
		UVolumetricCloudComponent* Clouds = Actor->FindComponentByClass<UVolumetricCloudComponent>();
		UExponentialHeightFogComponent* Fog = Actor->FindComponentByClass<UExponentialHeightFogComponent>();
		TestNotNull(TEXT("atmosphere"), Atmosphere);
		TestNotNull(TEXT("clouds"), Clouds);
		TestNotNull(TEXT("fog"), Fog);
		if (Atmosphere)
		{
			TestTrue(TEXT("dust thickens the aerosol"), Atmosphere->MieAbsorptionScale > GetDefault<USkyAtmosphereComponent>()->MieAbsorptionScale);
		}
		if (Clouds)
		{
			TestFalse(TEXT("no clouds: hidden"), Clouds->GetVisibleFlag());
		}
		if (Fog)
		{
			TestTrue(TEXT("fog shown"), Fog->GetVisibleFlag());
		}
		TestTrue(TEXT("one actor: second apply reuses it"), TheatreLevelEnvironment::ApplyTimeOfDay(World, TimeOfDay) == Actor);

		// A trace of cloud is shown but thinner than full density, so the low end is a fade rather than a step.
		UMaterialInstanceDynamic* CloudMaterial = Clouds ? Cast<UMaterialInstanceDynamic>(Clouds->GetMaterial()) : nullptr;
		float FullDensity = 0.f;
		if (CloudMaterial && CloudMaterial->Parent
			&& CloudMaterial->Parent->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Cloud_GlobalDensity")), FullDensity))
		{
			auto DensityFor = [&](float Amount)
			{
				TimeOfDay.Clouds = Amount;
				TheatreLevelEnvironment::ApplyTimeOfDay(World, TimeOfDay);
				float Density = -1.f;
				CloudMaterial->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Cloud_GlobalDensity")), Density);
				return Density;
			};
			const float Trace = DensityFor(0.0005f);
			TestTrue(TEXT("trace of cloud: shown"), Clouds->GetVisibleFlag());
			TestTrue(TEXT("trace of cloud: thinner than full"), Trace >= 0.f && Trace < 0.01f * FullDensity);
			TestTrue(TEXT("more cloud: denser"), DensityFor(0.1f) > Trace);
			TestEqual(TEXT("from a quarter: full density"), DensityFor(0.5f), FullDensity, 1e-4f);
		}
		else
		{
			AddWarning(TEXT("cloud material or its Cloud_GlobalDensity default not found; density fade not checked"));
		}
	}

	TheatreLevelEnvironment::RemoveTimeOfDay(World);
	TestNull(TEXT("removed"), TheatreLevelEnvironment::FindTimeOfDayActor(World));
	TestTrue(TEXT("actor destroyed"), !IsValid(Actor));
	TheatreLevelEnvironment::RemoveTimeOfDay(nullptr);
	World->DestroyWorld(false);
	return true;
}

#endif
