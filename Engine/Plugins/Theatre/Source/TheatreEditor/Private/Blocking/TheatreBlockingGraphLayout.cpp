// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockingGraphLayout.h"

namespace TheatreBlockingGraph
{
	TSet<FString> ExpandedLanes(const TArray<FLaneInput>& Lanes, const TheatreBlockingTies::FTieGraph& Ties, const TArray<FString>& Focused,
		const FLayoutParams& Params)
	{
		TSet<FString> Out;
		if (Lanes.Num() <= Params.MaxExpandedLanes)
		{
			for (const FLaneInput& Lane : Lanes)
			{
				Out.Add(Lane.Prim);
			}
			return Out;
		}

		TSet<FString> LanePrims;
		for (const FLaneInput& Lane : Lanes)
		{
			LanePrims.Add(Lane.Prim);
		}

		for (const FString& Prim : Focused)
		{
			if (!LanePrims.Contains(Prim))
			{
				continue;
			}
			Out.Add(Prim);
			const int32 Group = Ties.GroupIndexOf(Prim);
			if (Ties.Groups.IsValidIndex(Group))
			{
				for (const FString& Member : Ties.Groups[Group].Members)
				{
					if (LanePrims.Contains(Member))
					{
						Out.Add(Member);
					}
				}
			}
		}

		if (Out.Num() == 0)
		{
			for (int32 i = 0; i < Lanes.Num() && i < Params.MaxExpandedLanes; ++i)
			{
				Out.Add(Lanes[i].Prim);
			}
		}
		return Out;
	}

	FLayout Compute(const TArray<FLaneInput>& Lanes, const TArray<TheatreBlockingTies::FTieLink>& Links, const TSet<FString>& Expanded,
		const FLayoutParams& Params)
	{
		FLayout Out;
		Out.Lanes.Reserve(Lanes.Num());
		Out.Nodes.SetNum(Lanes.Num());

		TMap<FString, int32> LaneOf;
		float Y = 0.f;
		float MaxRight = Params.LeftMargin;

		for (int32 LaneIndex = 0; LaneIndex < Lanes.Num(); ++LaneIndex)
		{
			const FLaneInput& Lane = Lanes[LaneIndex];
			LaneOf.Add(Lane.Prim, LaneIndex);

			FLaneRect& Rect = Out.Lanes.AddDefaulted_GetRef();
			Rect.Prim = Lane.Prim;
			Rect.bCollapsed = !Expanded.Contains(Lane.Prim);
			Rect.Top = Y;
			Rect.Height = Rect.bCollapsed ? Params.CollapsedLaneHeight : Params.LaneHeight;
			Y += Rect.Height + Params.LaneGap;

			// x does not depend on collapsing: a collapsed lane's dots sit where its nodes would, so ties line up across lanes.
			float PrevLeft = -1.f;
			TArray<FNodeRect>& Nodes = Out.Nodes[LaneIndex];
			for (int32 MarkIndex = 0; MarkIndex < Lane.Marks.Num(); ++MarkIndex)
			{
				const FMarkInput& Mark = Lane.Marks[MarkIndex];
				const float Earliest = PrevLeft < 0.f ? Params.LeftMargin : PrevLeft + Params.NodeWidth + Params.MinNodeGap;
				const float Desired = Mark.ArriveSeconds.IsSet() ? TimeToX(Mark.ArriveSeconds.GetValue(), Params) : Earliest;
				const float X = FMath::Max(Desired, Earliest);

				FNodeRect& Node = Nodes.AddDefaulted_GetRef();
				Node.Lane = LaneIndex;
				Node.Mark = MarkIndex;
				Node.bAtPrediction = Mark.ArriveSeconds.IsSet() && FMath::IsNearlyEqual(X, Desired, 0.5f);
				if (Rect.bCollapsed)
				{
					Node.Size = FVector2f(Params.DotSize, Params.DotSize);
					Node.TopLeft = FVector2f(X, Rect.Top + (Rect.Height - Params.DotSize) * 0.5f);
				}
				else
				{
					Node.Size = FVector2f(Params.NodeWidth, Params.NodeHeight);
					Node.TopLeft = FVector2f(X, Rect.Top + (Rect.Height - Params.NodeHeight) * 0.5f);
				}
				PrevLeft = X;
				MaxRight = FMath::Max(MaxRight, X + Params.NodeWidth);

				if (MarkIndex > 0)
				{
					const FNodeRect& Prev = Nodes[MarkIndex - 1];
					FEdge& Edge = Out.Edges.AddDefaulted_GetRef();
					Edge.Lane = LaneIndex;
					Edge.ToMark = MarkIndex;
					Edge.From = FVector2f(Prev.Right(), Prev.Centre().Y);
					Edge.To = FVector2f(Node.TopLeft.X, Node.Centre().Y);
				}
			}
		}

		auto FindMark = [&Lanes](int32 LaneIndex, const FString& MarkName)
		{
			return Lanes[LaneIndex].Marks.IndexOfByPredicate([&MarkName](const FMarkInput& M) { return M.Name == MarkName; });
		};

		// One band per (kind, leader prim, leader mark): every follower naming the same leader mark joins it.
		TMap<FString, int32> BandOf;
		for (int32 LinkIndex = 0; LinkIndex < Links.Num(); ++LinkIndex)
		{
			const TheatreBlockingTies::FTieLink& Link = Links[LinkIndex];
			const int32* FollowerLane = LaneOf.Find(Link.FollowerPrim);
			const int32* LeaderLane = LaneOf.Find(Link.LeaderPrim);
			const int32 FollowerMark = FollowerLane ? FindMark(*FollowerLane, Link.FollowerMark) : INDEX_NONE;
			const int32 LeaderMark = LeaderLane ? FindMark(*LeaderLane, Link.LeaderMark) : INDEX_NONE;
			if (FollowerMark == INDEX_NONE || LeaderMark == INDEX_NONE)
			{
				Out.Unplaced.Add(LinkIndex);
				continue;
			}

			const FString Key = FString::Printf(TEXT("%d|%s|%s"), static_cast<int32>(Link.Kind), *Link.LeaderPrim, *Link.LeaderMark);
			int32* Existing = BandOf.Find(Key);
			FTieBand* Band = nullptr;
			if (Existing)
			{
				Band = &Out.Bands[*Existing];
			}
			else
			{
				BandOf.Add(Key, Out.Bands.Num());
				Band = &Out.Bands.AddDefaulted_GetRef();
				Band->Kind = Link.Kind;
				Band->LeaderPrim = Link.LeaderPrim;
				Band->LeaderMark = Link.LeaderMark;
				Band->Lanes.Add(*LeaderLane);
				const FNodeRect& LeaderNode = Out.Nodes[*LeaderLane][LeaderMark];
				Band->TopLeft = LeaderNode.TopLeft;
				Band->Size = FVector2f(Params.NodeWidth, 0.f);
			}
			Band->Links.Add(LinkIndex);
			Band->Lanes.AddUnique(*FollowerLane);

			const FNodeRect& FollowerNode = Out.Nodes[*FollowerLane][FollowerMark];
			const float Left = FMath::Min(Band->TopLeft.X, FollowerNode.TopLeft.X);
			const float Right = FMath::Max(Band->TopLeft.X + Band->Size.X, FollowerNode.TopLeft.X + Params.NodeWidth);
			Band->TopLeft.X = Left;
			Band->Size.X = Right - Left;
		}

		for (FTieBand& Band : Out.Bands)
		{
			Band.Lanes.Sort();
			const FLaneRect& First = Out.Lanes[Band.Lanes[0]];
			const FLaneRect& Last = Out.Lanes[Band.Lanes.Last()];
			Band.TopLeft = FVector2f(Band.TopLeft.X - Params.BandPad, First.Top + 2.f);
			Band.Size = FVector2f(Band.Size.X + 2.f * Params.BandPad, Last.Top + Last.Height - 2.f - Band.TopLeft.Y);
			MaxRight = FMath::Max(MaxRight, Band.TopLeft.X + Band.Size.X);
		}

		Out.Size = FVector2f(MaxRight + Params.RightMargin, Lanes.Num() > 0 ? Y - Params.LaneGap : 0.f);
		return Out;
	}

	TArray<FString> LaneOrder(const TArray<FString>& Cast, const TheatreBlockingTies::FTieGraph& Ties)
	{
		TSet<FString> InCast(Cast);
		TArray<FString> Out;
		for (const TheatreBlockingTies::FTieGroup& Group : Ties.Groups)
		{
			for (const FString& Member : Group.Members)
			{
				if (InCast.Contains(Member))
				{
					Out.AddUnique(Member);
				}
			}
		}
		for (const FString& Prim : Cast)
		{
			Out.AddUnique(Prim);
		}
		return Out;
	}

	double RulerStepSeconds(float PixelsPerSecond, float MinPixels)
	{
		static const double Steps[] = { 1.0, 2.0, 5.0, 10.0, 20.0, 30.0, 60.0 };
		for (const double Step : Steps)
		{
			if (Step * PixelsPerSecond >= MinPixels)
			{
				return Step;
			}
		}
		return Steps[UE_ARRAY_COUNT(Steps) - 1];
	}
}
