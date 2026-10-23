// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteClearance.h"

namespace TheatreRouteClearance
{
	TArray<FEpisode> ComputeEpisodes(const TArray<FTrack>& Tracks, const FSettings& Settings)
	{
		TArray<FEpisode> Out;
		if (Settings.ThresholdCm <= 0.0 || Settings.Fps <= 0.0 || Settings.ShotEndFrame < Settings.ShotStartFrame)
		{
			return Out;
		}

		for (int32 I = 0; I < Tracks.Num(); ++I)
		{
			for (int32 J = I + 1; J < Tracks.Num(); ++J)
			{
				const FTrack& A = Tracks[I];
				const FTrack& B = Tracks[J];
				// A take is never paired with itself or with another take of the same character (two alternates never play together).
				if (A.IsEmpty() || B.IsEmpty() || A.CharacterPath == B.CharacterPath)
				{
					continue;
				}
				// The shot range, inside both stored ranges: nothing is held or invented where a take stored no frame.
				const int32 First = FMath::Max3(Settings.ShotStartFrame, A.FirstFrame, B.FirstFrame);
				const int32 Last = FMath::Min3(Settings.ShotEndFrame, A.LastFrame(), B.LastFrame());

				bool bInRun = false;
				FEpisode Best;
				double BestDistance = TNumericLimits<double>::Max();
				int32 RunFirst = 0;
				int32 RunLast = 0;
				auto Emit = [&]()
				{
					Best.FirstFrame = RunFirst;
					Best.LastFrame = RunLast;
					Out.Add(Best);
					bInRun = false;
					BestDistance = TNumericLimits<double>::Max();
				};

				for (int32 Frame = First; Frame <= Last; ++Frame)
				{
					const FVector& LocationA = A.At(Frame);
					const FVector& LocationB = B.At(Frame);
					const double Distance = FVector::Dist2D(LocationA, LocationB);
					if (Distance < Settings.ThresholdCm)
					{
						if (!bInRun)
						{
							bInRun = true;
							RunFirst = Frame;
						}
						RunLast = Frame;
						// Strictly closer only: of equal closest frames the earliest stays (as TheatreGenAnimProximity does).
						if (Distance < BestDistance)
						{
							BestDistance = Distance;
							Best = FEpisode();
							Best.PrimA = A.CharacterPath;
							Best.PrimB = B.CharacterPath;
							Best.TakeA = A.TakePath;
							Best.TakeB = B.TakePath;
							Best.ClosestCm = Distance;
							Best.Frame = Frame;
							Best.TimeSeconds = (static_cast<double>(Frame) - static_cast<double>(Settings.ShotStartFrame)) / Settings.Fps;
							Best.LocationA = LocationA;
							Best.LocationB = LocationB;
						}
					}
					else if (bInRun)
					{
						Emit();
					}
				}
				if (bInRun)
				{
					Emit();
				}
			}
		}

		// Time order; the sort is stable, so equal frames keep pair order.
		Out.StableSort([](const FEpisode& L, const FEpisode& R) { return L.Frame < R.Frame; });
		return Out;
	}

	FMarkSpan ResolveMarkSpan(const TArray<FMarkTime>& Marks, double TimeSeconds)
	{
		constexpr double Eps = 1e-4;
		FMarkSpan Span;
		int32 Last = INDEX_NONE;
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const FMarkTime& M = Marks[I];
			if (M.ArriveSeconds.IsSet())
			{
				if (M.ArriveSeconds.GetValue() > TimeSeconds + Eps)
				{
					break; // arrivals ascend: this one is still ahead
				}
				Last = I;
			}
			else if (I == 0)
			{
				Last = 0; // START: there from the beginning, whether or not the preview gave it an arrival time
			}
			else
			{
				break; // a mark with no predicted time: nothing past it can be decided
			}
		}
		if (Last == INDEX_NONE)
		{
			return Span;
		}

		const FMarkTime& Here = Marks[Last];
		// A mark with no leave time is left as soon as it is reached (a pass-through mark).
		const double LeaveAt = Here.LeaveSeconds.IsSet() ? Here.LeaveSeconds.GetValue()
			: (Here.ArriveSeconds.IsSet() ? Here.ArriveSeconds.GetValue() : -TNumericLimits<double>::Max());
		if (TimeSeconds <= LeaveAt + Eps)
		{
			Span.From = Span.To = Last;
			return Span;
		}
		if (!Marks.IsValidIndex(Last + 1))
		{
			Span.From = Span.To = Last; // after the last mark: standing on it
			return Span;
		}
		if (Marks[Last + 1].ArriveSeconds.IsSet())
		{
			Span.From = Last;
			Span.To = Last + 1;
		}
		return Span;
	}

	namespace
	{
		int32 WithinCm(const FEpisode& Episode)
		{
			// Rounded UP (less float noise): "within N cm" is then always true of the closest approach.
			return FMath::CeilToInt(Episode.ClosestCm - 1e-3);
		}
	}

	FString DescribeForCharacter(const FEpisode& Episode, const FString& OtherName, const FMarkSpan& Span, const TArray<FMarkTime>& Marks)
	{
		FString Text = FString::Printf(TEXT("comes within %d cm of %s at %.1f s"), WithinCm(Episode), *OtherName, Episode.TimeSeconds);
		if (Span.IsKnown() && Marks.IsValidIndex(Span.From) && Marks.IsValidIndex(Span.To))
		{
			Text += Span.IsAtMark()
				? FString::Printf(TEXT(" (at %s)"), *Marks[Span.From].Name)
				: FString::Printf(TEXT(" (%s -> %s)"), *Marks[Span.From].Name, *Marks[Span.To].Name);
		}
		return Text;
	}

	FString DescribePair(const FEpisode& Episode, const FString& NameA, const FString& NameB)
	{
		return FString::Printf(TEXT("%s and %s come within %d cm at %.1f s"), *NameA, *NameB, WithinCm(Episode), Episode.TimeSeconds);
	}
}
