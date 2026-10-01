// Copyright Epic Games, Inc. All Rights Reserved.

#include "Child/TheatreRenderShotContext.h"

namespace TheatreRender::Child
{
	namespace
	{
		TOptional<FActiveShot> GActiveShot;
		FShotRunStats GShotStats;
	}

	const FActiveShot* GetActiveShot()
	{
		return GActiveShot.IsSet() ? &GActiveShot.GetValue() : nullptr;
	}

	void SetActiveShot(const FActiveShot& InShot)
	{
		GActiveShot = InShot;
		GShotStats = FShotRunStats();
	}

	void ClearActiveShot()
	{
		GActiveShot.Reset();
	}

	FShotRunStats& GetMutableShotStats()
	{
		return GShotStats;
	}
}
