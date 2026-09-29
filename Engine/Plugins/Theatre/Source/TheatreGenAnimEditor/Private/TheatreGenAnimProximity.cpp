// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGenAnimProximity.h"

#include "TheatreGenAnimTrajectoryCache.h"

namespace
{
	/** Sorted union of two frame lists, deduplicated. Both trajectories are normally sampled at the
	 *  same frame_step (default 1), so this is usually just the wider of the two ranges. */
	TArray<int32> SortedUnionFrames(const TArray<int32>& A, const TArray<int32>& B)
	{
		// TSet has neither Append(TArray) nor Reserve() in this engine version - add element-by-element.
		TSet<int32> Union;
		for (const int32 Frame : A)
		{
			Union.Add(Frame);
		}
		for (const int32 Frame : B)
		{
			Union.Add(Frame);
		}
		TArray<int32> Result = Union.Array();
		Result.Sort();
		return Result;
	}
}

namespace TheatreGenAnim
{
	TArray<FTheatreGenAnimProximityWarning> ComputeProximityWarnings(
		const FString& SlotA, const FTheatreGenAnimTrajectorySample& TrajA,
		const FString& SlotB, const FTheatreGenAnimTrajectorySample& TrajB,
		float ThresholdCm, bool bDerivedThreshold, double Fps, double ShotStartFrame)
	{
		TArray<FTheatreGenAnimProximityWarning> Warnings;

		if (!TrajA.bValid || !TrajB.bValid || ThresholdCm <= 0.f || Fps <= 0.0)
		{
			return Warnings;
		}

		const TArray<int32> Frames = SortedUnionFrames(TrajA.Frames, TrajB.Frames);

		bool bInRun = false;
		float BestDistance = TNumericLimits<float>::Max();
		int32 BestFrame = 0;
		FVector BestLocationA = FVector::ZeroVector;
		FVector BestLocationB = FVector::ZeroVector;

		auto EmitRun = [&]()
		{
			FTheatreGenAnimProximityWarning Warning;
			Warning.SlotA = SlotA;
			Warning.SlotB = SlotB;
			Warning.ClosestDistanceCm = BestDistance;
			Warning.Frame = BestFrame;
			Warning.TimeSeconds = (static_cast<double>(BestFrame) - ShotStartFrame) / Fps;
			Warning.LocationA = BestLocationA;
			Warning.LocationB = BestLocationB;

			const FString OverlapPhrase = bDerivedThreshold
				? FString::Printf(TEXT("capsules overlap by %.1f cm (warn below %.0f cm)"), ThresholdCm - BestDistance, ThresholdCm)
				: FString::Printf(TEXT("below the %.0f cm warning distance"), ThresholdCm);

			Warning.Message = FString::Printf(TEXT("%s and %s: centres %.1f cm apart at %.2f s (frame %d) - %s"),
				*SlotA, *SlotB, BestDistance, Warning.TimeSeconds, BestFrame, *OverlapPhrase);

			Warnings.Add(Warning);
		};

		for (const int32 Frame : Frames)
		{
			FVector LocationA, LocationB;
			if (!TrajA.SampleAtFrame(Frame, LocationA) || !TrajB.SampleAtFrame(Frame, LocationB))
			{
				continue;
			}

			const float Distance = FVector::Dist2D(LocationA, LocationB);
			if (Distance < ThresholdCm)
			{
				if (!bInRun || Distance < BestDistance)
				{
					BestDistance = Distance;
					BestFrame = Frame;
					BestLocationA = LocationA;
					BestLocationB = LocationB;
				}
				bInRun = true;
			}
			else if (bInRun)
			{
				EmitRun();
				bInRun = false;
				BestDistance = TNumericLimits<float>::Max();
			}
		}

		if (bInRun)
		{
			EmitRun();
		}

		return Warnings;
	}
}
