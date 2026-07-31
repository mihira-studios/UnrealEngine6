// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomSourceEpochTracker.h"

#include "Misc/ScopeLock.h"

#if USE_USD_SDK

#include "USDMemory.h"
#include "USDTypesConversion.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/notice.h"
#include "pxr/base/tf/weakBase.h"
#include "pxr/base/tf/weakPtr.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/notice.h"
#include "USDIncludesEnd.h"

#endif	  // USE_USD_SDK

// The listener struct is always defined so TUniquePtr<FListenerImpl> has a complete type at the
// tracker's destructor regardless of USE_USD_SDK; its pxr guts are guarded.
struct FTheatreGeomSourceEpochTracker::FListenerImpl
#if USE_USD_SDK
	: public pxr::TfWeakBase
#endif
{
	FTheatreGeomSourceEpochTracker* Owner = nullptr;

#if USE_USD_SDK
	pxr::TfNotice::Key ChangeKey;

	// SYNCHRONOUS, any-thread. LayersDidChangeSentPerLayer carries the exact set of layers whose CONTENT
	// changed in this round of change processing (edits + reloads-with-diff, never initial file loads).
	void OnLayersChanged(const pxr::SdfNotice::LayersDidChangeSentPerLayer& Notice)
	{
		FScopedUsdAllocs UsdAllocs;
		for (const pxr::SdfLayerHandle& Layer : Notice.GetLayers())
		{
			if (Layer)
			{
				// Same converter the translator uses to resolve a spec's layer identifier, so the two
				// sides produce byte-identical keys.
				Owner->BumpLayer(UsdToUnreal::ConvertString(Layer->GetIdentifier()));
			}
		}
	}
#endif	  // USE_USD_SDK
};

FTheatreGeomSourceEpochTracker& FTheatreGeomSourceEpochTracker::Get()
{
	static FTheatreGeomSourceEpochTracker Instance;
	return Instance;
}

FTheatreGeomSourceEpochTracker::~FTheatreGeomSourceEpochTracker()
{
	// Belt: the module tears us down explicitly on the game thread, but if the process exits without
	// that, revoke here too. Shutdown is idempotent.
	Shutdown();
}

uint64 FTheatreGeomSourceEpochTracker::GetLayerEpoch(const FString& LayerIdentifier) const
{
	FScopeLock Lock(&CriticalSection);
	return LayerEpoch.FindRef(LayerIdentifier);	   // 0 if never observed to change
}

void FTheatreGeomSourceEpochTracker::BumpLayer(const FString& LayerIdentifier)
{
	if (LayerIdentifier.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&CriticalSection);
	++LayerEpoch.FindOrAdd(LayerIdentifier, 0);
}

void FTheatreGeomSourceEpochTracker::Reset()
{
	FScopeLock Lock(&CriticalSection);
	LayerEpoch.Reset();
}

#if USE_USD_SDK

void FTheatreGeomSourceEpochTracker::Startup()
{
	check(IsInGameThread());
	if (Listener.IsValid())
	{
		return;	   // idempotent
	}

	Listener = MakeUnique<FListenerImpl>();
	Listener->Owner = this;

	FScopedUsdAllocs UsdAllocs;
	Listener->ChangeKey = pxr::TfNotice::Register(
		pxr::TfCreateWeakPtr(Listener.Get()),
		&FTheatreGeomSourceEpochTracker::FListenerImpl::OnLayersChanged);
}

void FTheatreGeomSourceEpochTracker::Shutdown()
{
	if (!Listener.IsValid())
	{
		return;	   // idempotent
	}

	{
		FScopedUsdAllocs UsdAllocs;
		pxr::TfNotice::Revoke(Listener->ChangeKey);
	}
	Listener.Reset();
}

#else	  // USE_USD_SDK

void FTheatreGeomSourceEpochTracker::Startup()
{
}

void FTheatreGeomSourceEpochTracker::Shutdown()
{
}

#endif	  // USE_USD_SDK
