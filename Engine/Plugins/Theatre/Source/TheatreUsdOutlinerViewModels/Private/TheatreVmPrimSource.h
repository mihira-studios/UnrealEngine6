// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// ITheatreVmPrimSource — the unit-testability seam between the reconciler and USD
// (migration step 3). Shape is normative: .crew/design/02-architecture.md, Appendix A.
//
// The reconciler and identity index operate exclusively on this interface +
// FPendingChanges. Tests inject a synthetic tree; the pxr-backed implementation
// (TheatreUsdPrimSource.cpp) is the only USD-coupled source. The interface itself is
// UE-types-only; the factory below needs the UE::FUsdStage ALIAS (it is not a class, so
// it cannot be hand-forward-declared) via UnrealUSDWrapper's own fwd-decl header — still
// no pxr object code on this surface. This is a Private/ header; the module's Public/
// headers remain Core-only (AC5).

#include "CoreMinimal.h"

#include "UsdWrappers/ForwardDeclarations.h"	// UE::FUsdStage alias

class ITheatreVmPrimSource
{
public:
	struct FPrimRead
	{
		FString Path;
		FName Name;
		FName TypeName;
		bool bHasAuthoredPayloads = false;
		bool bPayloadLoaded = false;
		bool bComputedVisible = true;
		bool bHasVisibilityAttr = false;
		bool bIsCamera = false;
		bool bIsXformable = false;
		FString TagColor;	// composed theatre:tagColor (ADR 65); empty = untagged
	};

	virtual ~ITheatreVmPrimSource() = default;

	/** Read one prim by path. Returns false when no prim exists at Path. */
	virtual bool ReadPrim(FStringView Path, FPrimRead& Out) const = 0;

	/**
	 * Read the FILTERED children of Path, in stage order: instance proxies are traversed,
	 * ancestral-payload-only prims are hidden (parity with the legacy VM's FillChildren,
	 * TheatreUsdPrimViewModel.cpp:159-182).
	 */
	virtual void ReadChildren(FStringView Path, TArray<FPrimRead>& Out) const = 0;
};

/**
 * Factory for the pxr-backed source (TheatreUsdPrimSource.cpp). Returns null when the
 * stage is invalid or the build has no USD SDK. The returned source caches the ancestral-
 * payload composition query and memoizes resolved visibility for its own lifetime — create
 * one per drain so the caches are coherent with that drain's reads (ADR-08 mitigations).
 */
TUniquePtr<ITheatreVmPrimSource> CreateTheatreUsdPrimSource(const UE::FUsdStage& Stage);
