// Copyright Mihira Visual Labs Pvt Ltd.

// TheatreTransientAssetCache (2026-11-30): a Theatre stage actor's generated assets must live in the transient package -
// never a /Game package, never dirty - and the cache must still REUSE them when the stage is opened again (what a shot
// enter / re-enter does: the same actor, the same cache, the same prims re-translated).
//   Theatre.TransientAssetCache.Create      the helper's own contract (no world, no stage).
//   Theatre.TransientAssetCache.StageReuse  a real stage actor in the editor world opens the blockout kit torus, is closed
//                                           and opened again: every mesh is transient, no new dirty /Game package appears,
//                                           and the second open gets the SAME mesh objects (no re-translation).

#include "TheatreTransientAssetCache.h"

#if WITH_DEV_AUTOMATION_TESTS && USE_USD_SDK

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "USDAssetCache3.h"
#include "USDStageActor.h"

namespace TheatreTransientAssetCacheTests
{
	/** Every static mesh the stage actor generated (its own components and those of actors attached under it), with ids. */
	TMap<FString, uint32> GeneratedMeshes(AUsdStageActor& Actor, TArray<UStaticMesh*>& OutMeshes)
	{
		TArray<AActor*> Actors{&Actor};
		Actor.GetAttachedActors(Actors, /*bResetArray*/ false, /*bRecursivelyIncludeAttachedActors*/ true);
		TMap<FString, uint32> Out;
		for (AActor* Each : Actors)
		{
			TInlineComponentArray<UStaticMeshComponent*> Components(Each);
			for (UStaticMeshComponent* Component : Components)
			{
				if (UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr)
				{
					Out.Add(Component->GetPathName(), Mesh->GetUniqueID());
					OutMeshes.AddUnique(Mesh);
				}
			}
		}
		return Out;
	}

	TSet<FString> DirtyContentPackageNames()
	{
		TArray<UPackage*> Packages;
		FEditorFileUtils::GetDirtyContentPackages(Packages);
		TSet<FString> Out;
		for (const UPackage* Package : Packages)
		{
			Out.Add(Package->GetName());
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreTransientAssetCacheCreateTest,
	"Theatre.TransientAssetCache.Create",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreTransientAssetCacheCreateTest::RunTest(const FString&)
{
	UUsdAssetCache3* Cache = TheatreTransientAssetCache::Create();
	if (!TestNotNull(TEXT("Create returns a cache"), Cache))
	{
		return false;
	}
	TestTrue(TEXT("outered to the transient package"), Cache->GetOutermost() == GetTransientPackage());
	TestTrue(TEXT("IsTransient(cache)"), TheatreTransientAssetCache::IsTransient(Cache));
	TestFalse(TEXT("IsTransient(nullptr) is false"), TheatreTransientAssetCache::IsTransient(nullptr));
	TestTrue(TEXT("two caches are two objects"), TheatreTransientAssetCache::Create() != Cache);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreTransientAssetCacheStageReuseTest,
	"Theatre.TransientAssetCache.StageReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreTransientAssetCacheStageReuseTest::RunTest(const FString&)
{
	using namespace TheatreTransientAssetCacheTests;

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	if (!TestNotNull(TEXT("editor world"), World) || !TestTrue(TEXT("Theatre plugin found"), Plugin.IsValid()))
	{
		return false;
	}
	const FString Torus = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(Plugin->GetContentDir(), TEXT("BlockoutKit"), TEXT("props"), TEXT("torus"), TEXT("torus.usda")));
	if (!TestTrue(FString::Printf(TEXT("kit torus exists: %s"), *Torus), FPaths::FileExists(Torus)))
	{
		return false;
	}

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AUsdStageActor* Actor = World->SpawnActor<AUsdStageActor>(Params);
	if (!TestNotNull(TEXT("stage actor spawned"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Actor->SetRootLayer(FString());
		World->DestroyActor(Actor);
	};

	const TSet<FString> Dirty0 = DirtyContentPackageNames();
	TestTrue(TEXT("Apply on a fresh actor succeeds"), TheatreTransientAssetCache::Apply(*Actor));
	UUsdAssetCache3* Cache = Actor->AssetCache;
	TestTrue(TEXT("the actor's cache is transient"), TheatreTransientAssetCache::IsTransient(Cache));
	TestTrue(TEXT("Apply again keeps the same cache"), TheatreTransientAssetCache::Apply(*Actor) && Actor->AssetCache == Cache);

	Actor->SetRootLayer(Torus);
	TArray<UStaticMesh*> Meshes1;
	const TMap<FString, uint32> First = GeneratedMeshes(*Actor, Meshes1);
	if (!TestTrue(TEXT("the torus generated at least one static mesh"), First.Num() > 0))
	{
		return false;
	}
	for (const UStaticMesh* Mesh : Meshes1)
	{
		TestTrue(FString::Printf(TEXT("%s is in the transient package"), *Mesh->GetPathName()),
			Mesh->GetOutermost() == GetTransientPackage());
		TestTrue(FString::Printf(TEXT("%s is RF_Transient"), *Mesh->GetPathName()), Mesh->HasAnyFlags(RF_Transient));
	}
	TestTrue(TEXT("the stage actor still holds the same transient cache after the open"), Actor->AssetCache == Cache);

	// "Re-enter": close and reopen the same stage on the same actor - the cache must hand back the same mesh objects.
	Actor->SetRootLayer(FString());
	Actor->SetRootLayer(Torus);
	TArray<UStaticMesh*> Meshes2;
	const TMap<FString, uint32> Second = GeneratedMeshes(*Actor, Meshes2);
	// Components are re-created on reopen (new names), so compare the MESH objects, not the component paths.
	TArray<FString> FirstPaths;
	TArray<FString> SecondPaths;
	First.GetKeys(FirstPaths);
	Second.GetKeys(SecondPaths);
	AddInfo(FString::Printf(TEXT("components first open: %s | reopen: %s"), *FString::Join(FirstPaths, TEXT(", ")), *FString::Join(SecondPaths, TEXT(", "))));
	TestEqual(TEXT("as many generated meshes on reopen"), Meshes2.Num(), Meshes1.Num());
	for (const UStaticMesh* Mesh : Meshes1)
	{
		TestTrue(FString::Printf(TEXT("%s is reused on reopen (same object, no re-translation)"), *Mesh->GetPathName()), Meshes2.Contains(Mesh));
	}

	TArray<FString> NewDirty;
	for (const FString& Name : DirtyContentPackageNames())
	{
		if (!Dirty0.Contains(Name))
		{
			NewDirty.Add(Name);
		}
	}
	AddInfo(FString::Printf(TEXT("new dirty content packages: %s"), NewDirty.IsEmpty() ? TEXT("none") : *FString::Join(NewDirty, TEXT(", "))));
	TestTrue(TEXT("no new dirty /Game content package (nothing for Save All to write)"),
		!NewDirty.ContainsByPredicate([](const FString& Name) { return Name.StartsWith(TEXT("/Game/")); }));
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS && USE_USD_SDK
