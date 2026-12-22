// Copyright Mihira Visual Labs Pvt Ltd.

// TheatreLevelEnvironment: the template level under a Theatre scene loses its fog, atmosphere and clouds, and keeps
// everything else (sky light, sun, floor...); the template sky sphere gets the gradient sky, other meshes keep theirs.

#include "TheatreLevelEnvironment.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"

namespace TheatreLevelEnvironmentTestsImpl
{
	template <typename T>
	int32 Count(UWorld* World)
	{
		int32 N = 0;
		for (TActorIterator<T> It(World); It; ++It)
		{
			++N;
		}
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreLevelEnvironmentTest,
	"Theatre.Level.RemoveFogAtmosphereAndClouds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreLevelEnvironmentTest::RunTest(const FString&)
{
	using namespace TheatreLevelEnvironmentTestsImpl;

	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}

	World->SpawnActor<ASkyAtmosphere>();
	World->SpawnActor<AExponentialHeightFog>();
	World->SpawnActor<AExponentialHeightFog>();
	World->SpawnActor<AVolumetricCloud>();
	World->SpawnActor<ASkyLight>();
	World->SpawnActor<ADirectionalLight>();

	TestEqual(TEXT("removed count"), TheatreLevelEnvironment::RemoveFogAtmosphereAndClouds(World), 4);
	TestEqual(TEXT("no atmosphere left"), Count<ASkyAtmosphere>(World), 0);
	TestEqual(TEXT("no fog left"), Count<AExponentialHeightFog>(World), 0);
	TestEqual(TEXT("no clouds left"), Count<AVolumetricCloud>(World), 0);
	TestEqual(TEXT("sky light kept"), Count<ASkyLight>(World), 1);
	TestEqual(TEXT("sun kept"), Count<ADirectionalLight>(World), 1);
	TestEqual(TEXT("second pass removes nothing"), TheatreLevelEnvironment::RemoveFogAtmosphereAndClouds(World), 0);
	TestEqual(TEXT("null world"), TheatreLevelEnvironment::RemoveFogAtmosphereAndClouds(nullptr), 0);

	// The template sky sphere (atmosphere material) -> gradient sky; a mesh with another material is left alone.
	UStaticMesh* SkySphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EngineSky/SM_SkySphere.SM_SkySphere"));
	UMaterialInterface* AtmosphereSky = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/M_SimpleSkyDome.M_SimpleSkyDome"));
	UMaterialInterface* Other = UMaterial::GetDefaultMaterial(MD_Surface);
	if (TestNotNull(TEXT("SM_SkySphere"), SkySphere) && TestNotNull(TEXT("M_SimpleSkyDome"), AtmosphereSky))
	{
		AStaticMeshActor* Sky = World->SpawnActor<AStaticMeshActor>();
		Sky->GetStaticMeshComponent()->SetStaticMesh(SkySphere);
		Sky->GetStaticMeshComponent()->SetMaterial(0, AtmosphereSky);
		AStaticMeshActor* Prop = World->SpawnActor<AStaticMeshActor>();
		Prop->GetStaticMeshComponent()->SetStaticMesh(SkySphere);
		Prop->GetStaticMeshComponent()->SetMaterial(0, Other);

		TestEqual(TEXT("one sky slot changed"), TheatreLevelEnvironment::ApplyGradientSky(World), 1);
		UMaterial* Gradient = TheatreLevelEnvironment::GetGradientSkyMaterial();
		TestTrue(TEXT("sky sphere uses the gradient sky (its own instance of it)"),
			Sky->GetStaticMeshComponent()->GetMaterial(0) && Sky->GetStaticMeshComponent()->GetMaterial(0)->GetBaseMaterial() == Gradient);
		TestTrue(TEXT("other mesh keeps its material"), Prop->GetStaticMeshComponent()->GetMaterial(0) == Other);
		TestTrue(TEXT("gradient is a sky material"), Gradient && Gradient->bIsSky);
		TestTrue(TEXT("gradient is unlit"), Gradient && Gradient->GetShadingModels().HasOnlyShadingModel(MSM_Unlit));
		TestEqual(TEXT("second pass changes nothing"), TheatreLevelEnvironment::ApplyGradientSky(World), 0);
	}
	TestEqual(TEXT("null world (sky)"), TheatreLevelEnvironment::ApplyGradientSky(nullptr), 0);

	World->DestroyWorld(false);
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
