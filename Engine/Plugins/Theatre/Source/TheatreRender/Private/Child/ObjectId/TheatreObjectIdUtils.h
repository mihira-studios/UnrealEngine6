// Copyright Epic Games, Inc. All Rights Reserved.
// FORK (Theatre, 2026-10-13, ADR 60 / doc 63): the parts of Epic's
// MoviePipelineMaskRenderPass/Private/MoviePipelineObjectIdUtils.h and MoviePipelineHashUtils.h that the Object ID pass
// needs. Both are Private to their module, so they cannot be included from here.
//
// ONE deliberate difference from Epic: the matte NAME. Epic names by actor label / component / material
// (GenerateProxyIdGroup); Theatre names by USD slot prim path (ADR 60, RATIFIED naming):
//   - a component under /world/{scope}/{chr|prp|fol|env}/{slot}/... -> "/world/{scope}/{kind}/{slot}" (one matte per slot);
//   - any other component with a source prim -> its own prim path;
//   - no source prim (not from the USD stage) -> "default" (the MRQ convention);
//   - cameras and lights -> "default" too: their gizmo meshes get hit proxies but are not shot content, and listing
//     them would only clutter the compositor's matte list.
// Everything else (hashing, hit-proxy cache, metadata keys) is Epic's, apart from two speed-ups: prim paths come from one
// walk of the stage's prim-twin tree per update (not a tree search per component), and editor-world hit proxies are
// skipped (the render draws the PIE world). The cache-hit test drops Epic's material check: names are per component.
// Re-diff on every engine upgrade.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/HashTable.h"
#include "Dom/JsonObject.h"
#include "Engine/Light.h"
#include "EngineUtils.h"
#include "HitProxies.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "USDPrimTwin.h"
#include "USDStageActor.h"

#include <atomic>

extern ENGINE_API const TSparseArray<HHitProxy*>& GetAllHitProxies();

namespace TheatreRender::ObjectId
{
	// ---- MoviePipelineHashUtils.h (verbatim) -------------------------------------------------------------------------

	static FORCEINLINE uint32 Murmur32_ROTL(uint32 InHash)
	{
		InHash *= 0xcc9e2d51;
		InHash = (InHash << 15) | (InHash >> 17);
		InHash *= 0x1b873593;
		return InHash;
	}

	static uint32 Murmur32_x86_32(const uint8* InData, const uint32 InLength)
	{
		const uint32* DataPtr = reinterpret_cast<const uint32*>(InData);
		uint32 Hash = 0;
		int32 NumQuadruplets = InLength >> 2;
		for (int32 Index = 0; Index < NumQuadruplets; Index++)
		{
			uint32 Element = DataPtr[Index];
			Hash ^= Murmur32_ROTL(Element);
			Hash = (Hash << 13) | (Hash >> (32 - 13));
			Hash = Hash * 5 + 0xe6546b64;
		}
		int32 RemainderCount = InLength & 0x3;
		int32 Remainder = 0;
		const uint8* OffsetDataPtr = reinterpret_cast<const uint8*>(&InData[NumQuadruplets * sizeof(uint32)]);
		for (int32 Index = 0; Index < RemainderCount; Index++)
		{
			Remainder <<= 8;
			Remainder |= OffsetDataPtr[(RemainderCount - 1) - Index];
		}
		Hash ^= Murmur32_ROTL(Remainder);
		Hash ^= InLength;
		return MurmurFinalize32(Hash);
	}

	/** Cryptomatte ID of a name: MurmurHash3_32 seed 0, nudged off NaN/Inf/denormal. Verified == the spec (spike s4-cryptomatte-nuke). */
	static uint32 HashNameToId(const ANSICHAR* InName)
	{
		int32 MurmurLength = TCString<ANSICHAR>::Strlen(InName);
		uint32 Hash = Murmur32_x86_32(reinterpret_cast<const uint8*>(InName), MurmurLength);
		uint32 Exponent = Hash >> 23 & 0xFF;
		if (Exponent == 0x0 || Exponent == 0xFF)
		{
			Hash ^= 1 << 23;
		}
		return Hash;
	}

	// ---- MoviePipelineObjectIdUtils.h (cache types verbatim) ---------------------------------------------------------

	struct FHitProxyCacheValue
	{
		const AActor* Actor;
		const UPrimitiveComponent* PrimComponent;
		int32 SectionIndex;
		int32 MaterialIndex;
		float Hash;
		FString HashAsString;
		FString ProxyName;
	};

	struct FAccelerationData
	{
		/** Maps a HitProxy index to the data associated with the HitProxy. */
		TSharedPtr<TMap<int32, FHitProxyCacheValue>> Cache;
		/** The Cryptomatte JSON manifest data. */
		TSharedPtr<FJsonObject> JsonManifest;
		/** A cached and serialized version of the JsonManifest data. */
		FString JsonManifestCachedOutput;
	};

	// ---- Theatre naming (the one difference) -------------------------------------------------------------------------

	/**
	 * "/world/{scope}/{chr|prp|fol|env}/{slot}" at or above PrimPath, PrimPath itself when it is not inside a slot, or
	 * "default" for the camera and light folders (/world/{scope}/cameras|lightrig/...).
	 */
	static FString TruncateToSlot(const FString& PrimPath)
	{
		TArray<FString> Parts;
		PrimPath.ParseIntoArray(Parts, TEXT("/"), /*bCullEmpty*/ true);
		if (Parts.Num() >= 3 && Parts[0].Equals(TEXT("world"), ESearchCase::CaseSensitive)
			&& (Parts[2].Equals(TEXT("cameras"), ESearchCase::CaseSensitive) || Parts[2].Equals(TEXT("lightrig"), ESearchCase::CaseSensitive)))
		{
			return TEXT("default");
		}
		if (Parts.Num() >= 4 && Parts[0].Equals(TEXT("world"), ESearchCase::CaseSensitive))
		{
			const FString& Kind = Parts[2];
			const bool bSlotKind = Kind.Equals(TEXT("chr"), ESearchCase::CaseSensitive) || Kind.Equals(TEXT("prp"), ESearchCase::CaseSensitive)
				|| Kind.Equals(TEXT("fol"), ESearchCase::CaseSensitive) || Kind.Equals(TEXT("env"), ESearchCase::CaseSensitive);
			if (bSlotKind)
			{
				return FString::Printf(TEXT("/%s/%s/%s/%s"), *Parts[0], *Parts[1], *Parts[2], *Parts[3]);
			}
		}
		return PrimPath;
	}

	/** One stage actor and component -> prim path for everything it generated (built once per manifest update). */
	struct FStagePrimPaths
	{
		TWeakObjectPtr<AUsdStageActor> Stage;
		TMap<const USceneComponent*, FString> Paths;
	};
	using FStagesByWorld = TMap<const UWorld*, TArray<FStagePrimPaths>>;

	/**
	 * Fills Out with every generated component's prim path in ONE walk of the stage's prim-twin tree.
	 * AUsdStageActor::GetSourcePrimPath searches the whole tree per call, which made naming cost
	 * components x attach depth x prims. GetRootPrimTwin is not exported, so the root twin is read
	 * through reflection; if that ever fails the map stays empty and MakeMatteName falls back to
	 * GetSourcePrimPath.
	 */
	static void BuildComponentPrimPaths(const AUsdStageActor& Stage, TMap<const USceneComponent*, FString>& Out)
	{
		static const FObjectProperty* RootTwinProperty =
			CastField<FObjectProperty>(AUsdStageActor::StaticClass()->FindPropertyByName(TEXT("RootUsdTwin")));
		UUsdPrimTwin* Root = RootTwinProperty ? Cast<UUsdPrimTwin>(RootTwinProperty->GetObjectPropertyValue_InContainer(&Stage)) : nullptr;
		if (!Root)
		{
			return;
		}
		const auto Add = [&Out](UUsdPrimTwin& Twin)
		{
			if (const USceneComponent* Component = Twin.SceneComponent.Get())
			{
				Out.Add(Component, Twin.PrimPath);
			}
		};
		Add(*Root);
		Root->Iterate(Add, /*bRecursive*/ true);
	}

	/**
	 * Matte name of one rendered component (ADR 60). The USD stage spawns an actor per Xform prim, so the component's
	 * owner is rarely the stage actor; the prim mapping lives on the stage actor (its prim twins), found in the
	 * component's own world (the PIE world during a render). Walks attach parents to the nearest component the stage knows.
	 */
	static FString MakeMatteName(const UPrimitiveComponent* Component, FStagesByWorld& StagesByWorld)
	{
		const UWorld* World = Component ? Component->GetWorld() : nullptr;
		if (!World)
		{
			return TEXT("default");
		}
		// Cameras and lights wherever they live (the folder rule in TruncateToSlot covers Theatre's own layout).
		const AActor* Owner = Component->GetOwner();
		if (Cast<ACameraActor>(Owner) || Cast<ALight>(Owner))
		{
			return TEXT("default");
		}
		TArray<FStagePrimPaths>* Stages = StagesByWorld.Find(World);
		if (!Stages)
		{
			Stages = &StagesByWorld.Add(World);
			for (TActorIterator<AUsdStageActor> It(const_cast<UWorld*>(World)); It; ++It)
			{
				FStagePrimPaths& Entry = Stages->AddDefaulted_GetRef();
				Entry.Stage = *It;
				BuildComponentPrimPaths(**It, Entry.Paths);
			}
		}
		for (const FStagePrimPaths& Entry : *Stages)
		{
			const AUsdStageActor* Stage = Entry.Stage.Get();
			if (!Stage)
			{
				continue;
			}
			for (const USceneComponent* It = Component; It; It = It->GetAttachParent())
			{
				if (const FString* PrimPath = Entry.Paths.Find(It))
				{
					return TruncateToSlot(*PrimPath);
				}
				if (Entry.Paths.IsEmpty())
				{
					const FString Fallback = Stage->GetSourcePrimPath(It);
					if (!Fallback.IsEmpty())
					{
						return TruncateToSlot(Fallback);
					}
				}
			}
		}
		return TEXT("default");
	}

	/**
	 * Epic's UpdateManifestAccelerationData with MakeMatteName in place of GenerateProxyIdGroup. Game thread, after the
	 * render (see the pass's GetOrCreateAccumulator for why the timing matters).
	 */
	static void UpdateManifestAccelerationData(FAccelerationData& InAccelData)
	{
		const TSparseArray<HHitProxy*>& AllHitProxies = GetAllHitProxies();

		int32 NumCacheMisses = 0;
		// Names are per component; a component has one hit proxy per material section.
		TMap<const UPrimitiveComponent*, FString> NameByComponent;
		FStagesByWorld StagesByWorld;

		for (typename TSparseArray<HHitProxy*>::TConstIterator It(AllHitProxies); It; ++It)
		{
			const HActor* ActorHitProxy = HitProxyCast<HActor>(*It);
			const HInstancedStaticMeshInstance* FoliageHitProxy = HitProxyCast<HInstancedStaticMeshInstance>(*It);

			const AActor* ProxyActor = nullptr;
			const UPrimitiveComponent* ProxyComponent = nullptr;
			int32 ProxySectionIndex = -1;
			int32 ProxyMaterialIndex = -1;

			if (ActorHitProxy && IsValid(ActorHitProxy->Actor) && IsValid(ActorHitProxy->PrimComponent))
			{
				ProxyActor = ActorHitProxy->Actor;
				ProxyComponent = ActorHitProxy->PrimComponent;
				ProxySectionIndex = ActorHitProxy->SectionIndex;
				ProxyMaterialIndex = ActorHitProxy->MaterialIndex;
			}
			else if (FoliageHitProxy && IsValid(FoliageHitProxy->Component))
			{
				ProxyActor = FoliageHitProxy->Component->GetOwner();
				ProxyComponent = FoliageHitProxy->Component;
				ProxySectionIndex = FoliageHitProxy->InstanceIndex;
			}

			if (!ProxyActor || !ProxyComponent)
			{
				continue;
			}
			// THEATRE: the render draws the PIE world; the editor world's hit proxies never appear in its pixels, so naming
			// them (a stage walk each) is pure cost.
			if (const UWorld* ProxyWorld = ProxyComponent->GetWorld())
			{
				if (ProxyWorld->WorldType == EWorldType::Editor || ProxyWorld->WorldType == EWorldType::EditorPreview)
				{
					continue;
				}
			}

			const FColor Color = (*It)->Id.GetColor();
			const int32 IdToInt = (static_cast<int32>(Color.R) << 16) | (static_cast<int32>(Color.G) << 8) | (static_cast<int32>(Color.B) << 0);

			if (const FHitProxyCacheValue* CacheEntry = InAccelData.Cache->Find(IdToInt))
			{
				// The index can be reused; trust the entry only if it still describes the same proxy.
				if (CacheEntry->Actor == ProxyActor && CacheEntry->PrimComponent == ProxyComponent && CacheEntry->SectionIndex == ProxySectionIndex)
				{
					continue;
				}
			}
			++NumCacheMisses;

			FString* Name = NameByComponent.Find(ProxyComponent);
			if (!Name)
			{
				Name = &NameByComponent.Add(ProxyComponent, MakeMatteName(ProxyComponent, StagesByWorld));
			}

			const uint32 Hash = HashNameToId(TCHAR_TO_UTF8(**Name));
			FString HashAsString = FString::Printf(TEXT("%08x"), Hash);

			FHitProxyCacheValue& NewCacheEntry = InAccelData.Cache->Add(IdToInt);
			NewCacheEntry.ProxyName = *Name;
			NewCacheEntry.Hash = *reinterpret_cast<const float*>(&Hash);
			NewCacheEntry.Actor = ProxyActor;
			NewCacheEntry.PrimComponent = ProxyComponent;
			NewCacheEntry.SectionIndex = ProxySectionIndex;
			NewCacheEntry.MaterialIndex = ProxyMaterialIndex;

			// Every section of a slot shares one name, so this sets the same manifest key repeatedly: one matte per slot.
			InAccelData.JsonManifest->SetStringField(*Name, HashAsString);
			NewCacheEntry.HashAsString = MoveTemp(HashAsString);
		}

		if (NumCacheMisses > 0)
		{
			InAccelData.JsonManifestCachedOutput.Empty();
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&InAccelData.JsonManifestCachedOutput);
			FJsonSerializer::Serialize(InAccelData.JsonManifest.ToSharedRef(), Writer);
		}
	}

	/** Epic's RemapHitProxyIdToCryptomatteHash (verbatim apart from names). */
	static void RemapHitProxyIdToCryptomatteHash(const FIntPoint& InImageSize, const FColor* InHitProxyBuffer, const TSharedPtr<TMap<int32, FHitProxyCacheValue>> InHitProxyCache, TArray64<float>& OutCryptomatteBuffer)
	{
		static const uint32 DefaultHash = HashNameToId("default");
		static const float DefaultHashAsFloat = *(const float*)(&DefaultHash);

		ParallelFor(InImageSize.Y,
		[&](const int32 ScanlineIndex = 0)
		{
			for (int64 Index = 0; Index < InImageSize.X; Index++)
			{
				const int64 DstIndex = int64(ScanlineIndex) * int64(InImageSize.X) + int64(Index);
				const FColor* Color = &InHitProxyBuffer[DstIndex];
				const int32 HitProxyIndex = ((int32)Color->R << 16) | ((int32)Color->G << 8) | ((int32)Color->B << 0);

				float Hash = DefaultHashAsFloat;
				if (const FHitProxyCacheValue* CachedValue = InHitProxyCache->Find(HitProxyIndex))
				{
					Hash = CachedValue->Hash;
				}
				OutCryptomatteBuffer[DstIndex] = Hash;
			}
		});
	}

	/** Epic's UpdateCryptomatteMetadata (verbatim). */
	static void UpdateCryptomatteMetadata(const FString& InJsonManifestCachedOutput, const FString& InTypenameHash, const FString& InLayerName, TMap<FString, FString>& InOutMetadataMap)
	{
		InOutMetadataMap.Add(FString::Printf(TEXT("cryptomatte/%s/manifest"), *InTypenameHash), InJsonManifestCachedOutput);
		InOutMetadataMap.Add(FString::Printf(TEXT("cryptomatte/%s/name"), *InTypenameHash), InLayerName);
		InOutMetadataMap.Add(FString::Printf(TEXT("cryptomatte/%s/hash"), *InTypenameHash), TEXT("MurmurHash3_32"));
		InOutMetadataMap.Add(FString::Printf(TEXT("cryptomatte/%s/conversion"), *InTypenameHash), TEXT("uint32_to_float32"));
	}
}
