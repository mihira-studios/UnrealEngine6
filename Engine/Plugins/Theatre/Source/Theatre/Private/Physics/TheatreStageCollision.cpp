// Copyright 2026 Mihira Visual Labs

#include "Physics/TheatreStageCollision.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "PhysicsEngine/BodySetup.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreStageCollision, Log, All);

namespace TheatreStageCollisionPrivate
{
	static int32 GComplexAsSimple = 1;
	static FAutoConsoleVariableRef CVarComplexAsSimple(
		TEXT("Theatre.Stage.ComplexAsSimple"),
		GComplexAsSimple,
		TEXT("1 (default): every static mesh the USD stage actor generates collides as complex-as-simple (doc 78 §3, option B). ")
		TEXT("0: leave the engine's USD collision (the 18-DOP hull from FallbackCollisionType=ConvexHull). Takes effect on the next ")
		TEXT("pass (stage load, prim resync, ragdoll start, or Theatre.Stage.ApplyComplexAsSimple); turning it off does NOT revert ")
		TEXT("meshes already switched - reload the stage for that."),
		ECVF_Default);

	struct FPending
	{
		TArray<TWeakObjectPtr<AUsdStageActor>> Actors;
		FString Reason;
		FTSTicker::FDelegateHandle Ticker;
	};
	static FPending GPending;

	static void CollectStaticMeshComponents(AUsdStageActor* StageActor, TSet<UStaticMeshComponent*>& Out)
	{
		// Generated components are owned by the stage actor and attached under its root; walk both so neither an
		// unattached owned component nor an attached component owned elsewhere is missed.
		// Point-instancer components (ISM/HISM) are EXCLUDED (lead 2026-10-11: point instancers are BG foliage - grass and the
		// like - and should have no collision; "ignore for now"). They keep whatever the engine gave them.
		TInlineComponentArray<UStaticMeshComponent*> Owned(StageActor);
		for (UStaticMeshComponent* C : Owned)
		{
			if (!C->IsA<UInstancedStaticMeshComponent>())
			{
				Out.Add(C);
			}
		}
		if (USceneComponent* Root = StageActor->GetRootComponent())
		{
			TArray<USceneComponent*> Children;
			Root->GetChildrenComponents(true, Children);
			for (USceneComponent* C : Children)
			{
				UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(C);
				if (SMC && !SMC->IsA<UInstancedStaticMeshComponent>())
				{
					Out.Add(SMC);
				}
			}
		}
	}

	static bool DrainPending(float)
	{
		TArray<TWeakObjectPtr<AUsdStageActor>> Actors = MoveTemp(GPending.Actors);
		const FString Reason = MoveTemp(GPending.Reason);
		GPending = FPending();
		for (const TWeakObjectPtr<AUsdStageActor>& Weak : Actors)
		{
			if (AUsdStageActor* A = Weak.Get())
			{
				TheatreStageCollision::ApplyComplexAsSimple(A, *Reason);
			}
		}
		return false;	// one shot
	}

	static void RunConsole(const TArray<FString>& Args)
	{
		int32 Found = 0;
		if (GEngine)
		{
			for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
			{
				UWorld* World = Ctx.World();
				if (!World)
				{
					continue;
				}
				for (TActorIterator<AUsdStageActor> It(World); It; ++It)
				{
					++Found;
					TheatreStageCollision::ApplyComplexAsSimple(*It, TEXT("console"), /*bLogAlways*/ true);
				}
			}
		}
		if (Found == 0)
		{
			UE_LOG(LogTheatreStageCollision, Warning, TEXT("STAGE COLLISION: no USD stage actor in any world."));
		}
	}

	static FAutoConsoleCommand CmdApply(
		TEXT("Theatre.Stage.ApplyComplexAsSimple"),
		TEXT("Run the stage-asset collision pass (complex-as-simple on every USD-generated static mesh) on every USD stage actor now, ")
		TEXT("and log the counts."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunConsole));
}

TheatreStageCollision::FResult TheatreStageCollision::ApplyComplexAsSimple(AUsdStageActor* StageActor, const TCHAR* Reason, bool bLogAlways)
{
	using namespace TheatreStageCollisionPrivate;
	check(IsInGameThread());

	FResult R;
	if (!IsValid(StageActor))
	{
		return R;
	}
	if (GComplexAsSimple == 0)
	{
		R.bDisabled = true;
		if (bLogAlways)
		{
			UE_LOG(LogTheatreStageCollision, Log, TEXT("STAGE COLLISION [%s] (%s): OFF (Theatre.Stage.ComplexAsSimple 0) - engine USD collision left as is."),
				*StageActor->GetName(), Reason);
		}
		return R;
	}

	TSet<UStaticMeshComponent*> Components;
	CollectStaticMeshComponents(StageActor, Components);

	// One decision per body setup (meshes are shared across identical prims), then rebuild the physics of every registered
	// component whose mesh was switched: a body instance reads CollisionTraceFlag when it is created, not afterwards.
	TMap<UBodySetup*, bool> Decided;	// setup -> flipped by this pass
	for (UStaticMeshComponent* C : Components)
	{
		if (!IsValid(C))
		{
			continue;
		}
		++R.Components;
		UStaticMesh* Mesh = C->GetStaticMesh();
		UBodySetup* BS = Mesh ? Mesh->GetBodySetup() : nullptr;
		if (!BS || Decided.Contains(BS))
		{
			continue;
		}
		++R.BodySetups;
		bool bFlipped = false;
		if (BS->bNeverNeedsCookedCollisionData || BS->DefaultInstance.GetCollisionEnabled() == ECollisionEnabled::NoCollision)
		{
			++R.NoCollision;
		}
		else if (BS->CollisionTraceFlag == CTF_UseComplexAsSimple)
		{
			++R.AlreadyComplex;
		}
		else
		{
			BS->CollisionTraceFlag = CTF_UseComplexAsSimple;
			// CTF_UseDefault already cooks the trimesh (complex traces use it - the nav ground probe hits it today), so this is
			// normally a flag change only. Cook when it is missing, or the switched body would have no shape at all.
			if (!BS->bCreatedPhysicsMeshes || BS->TriMeshGeometries.Num() == 0)
			{
				BS->InvalidatePhysicsData();
				BS->CreatePhysicsMeshes();
				++R.Recooked;
			}
			++R.Flipped;
			bFlipped = true;
		}
		Decided.Add(BS, bFlipped);
	}

	for (UStaticMeshComponent* C : Components)
	{
		if (!IsValid(C) || !C->IsRegistered() || !C->IsPhysicsStateCreated())
		{
			continue;
		}
		UStaticMesh* Mesh = C->GetStaticMesh();
		UBodySetup* BS = Mesh ? Mesh->GetBodySetup() : nullptr;
		if (const bool* bFlipped = BS ? Decided.Find(BS) : nullptr; bFlipped && *bFlipped)
		{
			C->RecreatePhysicsState();
			++R.PhysicsRecreated;
		}
	}

	if (bLogAlways || R.Flipped > 0)
	{
		UE_LOG(LogTheatreStageCollision, Log, TEXT("STAGE COLLISION [%s] (%s): complex-as-simple | components %d, body setups %d: switched %d (cooked %d), already %d, no collision %d (left alone) | physics rebuilt on %d component(s)"),
			*StageActor->GetName(), Reason, R.Components, R.BodySetups, R.Flipped, R.Recooked, R.AlreadyComplex, R.NoCollision, R.PhysicsRecreated);
	}
	return R;
}

void TheatreStageCollision::RequestPass(AUsdStageActor* StageActor, const TCHAR* Reason)
{
	using namespace TheatreStageCollisionPrivate;
	if (!IsValid(StageActor))
	{
		return;
	}
	GPending.Actors.AddUnique(StageActor);
	if (GPending.Reason.IsEmpty())
	{
		GPending.Reason = Reason;
	}
	if (!GPending.Ticker.IsValid())
	{
		GPending.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&DrainPending), 0.0f);
	}
}
