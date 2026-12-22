// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteGroup.h"

#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Actors/TheatreGhostActor.h"
#include "Blocking/TheatreMarkStyle.h"
#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteSit.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreRouteTraversal.h"
#include "ITheatreViewportService.h"
#include "Input/TheatreInputSubsystem.h"
#include "Input/TheatreViewportClick.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "USDStageActor.h"

#include "Components/LineBatchComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Math/RotationMatrix.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRouteGroup, Log, All);

#define LOCTEXT_NAMESPACE "TheatreRouteGroup"

// =========================================================================================================
// Pure: plan a row (Theatre.Route.Row.BuildSteps.*)
// =========================================================================================================

namespace TheatreRouteGroup
{
	namespace
	{
		TArray<TSharedPtr<FJsonValue>> RgsVec(const FVector& V)
		{
			return { MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z) };
		}

		TSharedRef<FJsonObject> RgsFollower(const FString& TakePath, const FString& MarkName)
		{
			// No offset_seconds: a new row arrives together (0, the atomic's default); a re-applied row keeps a non-zero offset the
			// follower already has to that leader mark (apply_route_row_sync's own rule, doc 94 section 16 point 2).
			const TSharedRef<FJsonObject> Follower = MakeShared<FJsonObject>();
			Follower->SetStringField(TEXT("take_path"), TakePath);
			Follower->SetStringField(TEXT("mark_name"), MarkName);
			return Follower;
		}
	}

	FString PredictMarkName(int32 NextSerial)
	{
		return NextSerial >= 1 ? FString::Printf(TEXT("m%03d"), NextSerial) : FString();
	}

	FRowMember MemberFromView(const FTheatreRouteTakeView& View, const FString& DisplayName)
	{
		FRowMember Out;
		Out.DisplayName = DisplayName.IsEmpty() ? View.DisplayName : DisplayName;
		Out.TakePath = View.TakePath;
		Out.Body = View.Body;
		Out.NextSerial = View.NextSerial;
		for (const FTheatreRouteMarkView& Mark : View.Marks)
		{
			TheatreRouteRow::FRowMarkInput In;
			In.Name = Mark.Name;
			In.Location = Mark.Location;
			In.Kind = Mark.Kind;
			if (Mark.Sync.bSet)
			{
				// get_route_take resolves the leader's TAKE path; an unresolvable leader (a broken link) reads as no link here.
				In.SyncLeaderTakePath = Mark.Sync.LeaderTakePath;
				In.SyncLeaderMark = Mark.Sync.LeaderMark;
				In.SyncOffsetSeconds = Mark.Sync.OffsetSeconds;
			}
			Out.Marks.Add(MoveTemp(In));
			if (Mark.bHasLocation)
			{
				Out.Anchor = Mark.Location;
			}
		}
		return Out;
	}

	FRowPlan PlanRow(const FRowPlanInput& Input, TFunctionRef<TOptional<double>(const FVector& Slot)> GroundZAt)
	{
		FRowPlan Out;
		const int32 N = Input.Members.Num();
		if (N < 2)
		{
			Out.RefusedReason = TEXT("Row not placed: select two or more characters together (one character is not a row).");
			return Out;
		}
		if (!Input.Members.IsValidIndex(Input.LeaderIndex))
		{
			Out.RefusedReason = TEXT("Row not placed: the leader is not one of the selected characters.");
			return Out;
		}

		// ---- every member's own problems, all at once (one message naming who and why, 15.3 point 4) ----
		TArray<FString> Problems;
		bool bAllAnchored = true;
		TSet<FString> SeenTakes;
		for (const FRowMember& M : Input.Members)
		{
			const FString& Who = M.DisplayName;
			if (M.TakePath.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s has no Route take"), *Who));
				bAllAnchored = false;
				continue;
			}
			if (!M.ReadError.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s's take cannot be read (%s)"), *Who, *M.ReadError));
				bAllAnchored = false;
				continue;
			}
			if (M.Body != TEXT("character"))
			{
				// doc 94 15.5: characters only in v1 (set_route_mark_sync refuses anything else as SYNC_NOT_CHARACTER).
				Problems.Add(FString::Printf(TEXT("%s is a %s take, not a character (rows are characters only)"), *Who,
					M.Body.IsEmpty() ? TEXT("non-character") : *M.Body));
			}
			if (M.NextSerial < 1)
			{
				Problems.Add(FString::Printf(TEXT("%s's take reports no mark counter, so its new mark cannot be named"), *Who));
			}
			if (!M.Anchor.IsSet())
			{
				Problems.Add(FString::Printf(TEXT("%s's take has no mark with a location to walk on from"), *Who));
				bAllAnchored = false;
			}
			bool bAlreadySeen = false;
			SeenTakes.Add(M.TakePath, &bAlreadySeen);
			if (bAlreadySeen)
			{
				Problems.Add(FString::Printf(TEXT("%s shares its take with another selected character"), *Who));
			}
		}

		// ---- layout + ground: whenever every member stands somewhere (the preview draws it even when refused) ----
		if (bAllAnchored)
		{
			TheatreRouteRow::FRowLayoutInput LayoutIn;
			for (const FRowMember& M : Input.Members)
			{
				LayoutIn.AnchorLocations.Add(M.Anchor.GetValue());
			}
			LayoutIn.Click = Input.Click;
			LayoutIn.SpacingCm = Input.SpacingCm;
			LayoutIn.PreviousRight = Input.PreviousRight;
			LayoutIn.CameraRight = Input.CameraRight;
			Out.Layout = TheatreRouteRow::LayoutRow(LayoutIn);

			Out.Slots.SetNum(N);
			for (int32 I = 0; I < N; ++I)
			{
				FRowSlot& Slot = Out.Slots[I];
				Slot.Planned = Out.Layout.SlotOfMember[I];
				const TOptional<double> GroundZ = GroundZAt(Slot.Planned);
				if (!GroundZ.IsSet())
				{
					Problems.Add(FString::Printf(TEXT("%s has no stage ground under its spot"), *Input.Members[I].DisplayName));
					continue;
				}
				Slot.Grounded = FVector(Slot.Planned.X, Slot.Planned.Y, GroundZ.GetValue());
				Slot.bClimbs = GroundZ.GetValue() - Input.Members[I].Anchor.GetValue().Z >= GClimbHintRiseCm;
			}
		}

		if (Problems.Num() > 0)
		{
			Out.RefusedReason = FString::Printf(TEXT("Row not placed: %s."), *FString::Join(Problems, TEXT("; ")));
			return Out;
		}

		// ---- the batch: adds (leader first, then selection order), then the row sync (MUST be last: kinds are judged after the adds) ----
		Out.NewMarkNames.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			Out.NewMarkNames[I] = PredictMarkName(Input.Members[I].NextSerial);
		}
		TArray<int32> AddOrder = { Input.LeaderIndex };
		for (int32 I = 0; I < N; ++I)
		{
			if (I != Input.LeaderIndex)
			{
				AddOrder.Add(I);
			}
		}
		for (const int32 I : AddOrder)
		{
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("take_path"), Input.Members[I].TakePath);
			Kw->SetArrayField(TEXT("location"), RgsVec(Out.Slots[I].Grounded.GetValue()));
			FTheatreRouteEditStep Step;
			Step.Cmd = TEXT("animlib.add_route_mark");
			Step.Kwargs = Kw;
			Out.Steps.Add(MoveTemp(Step));
		}

		const FRowMember& Leader = Input.Members[Input.LeaderIndex];
		TArray<TSharedPtr<FJsonValue>> Rows;
		{
			TArray<TSharedPtr<FJsonValue>> Followers;
			for (int32 I = 0; I < N; ++I)
			{
				if (I != Input.LeaderIndex)
				{
					Followers.Add(MakeShared<FJsonValueObject>(RgsFollower(Input.Members[I].TakePath, Out.NewMarkNames[I])));
				}
			}
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("leader_mark"), Out.NewMarkNames[Input.LeaderIndex]);
			Row->SetArrayField(TEXT("followers"), Followers);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		if (Input.Policy == TheatreRouteRow::ESyncPolicy::StopsAndGoal)
		{
			// The row whose kinds this append changes (15.6): each follower's current LAST mark (its GOAL until now), when it arrives with one
			// of the leader's marks. Grouped by that leader mark, in first-seen order (deterministic).
			TArray<FString> LeaderMarks;
			TMap<FString, TArray<TSharedPtr<FJsonValue>>> FollowersByLeaderMark;
			for (int32 I = 0; I < N; ++I)
			{
				const FRowMember& M = Input.Members[I];
				if (I == Input.LeaderIndex || M.Marks.Num() < 2)
				{
					continue; // START alone: nothing to re-evaluate (START is never synced)
				}
				const TheatreRouteRow::FRowMarkInput& Last = M.Marks.Last();
				if (!Last.HasSync() || Last.SyncLeaderTakePath != Leader.TakePath || Last.SyncLeaderMark.IsEmpty())
				{
					continue;
				}
				if (!FollowersByLeaderMark.Contains(Last.SyncLeaderMark))
				{
					LeaderMarks.Add(Last.SyncLeaderMark);
				}
				FollowersByLeaderMark.FindOrAdd(Last.SyncLeaderMark).Add(MakeShared<FJsonValueObject>(RgsFollower(M.TakePath, Last.Name)));
			}
			for (const FString& LeaderMark : LeaderMarks)
			{
				const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
				Row->SetStringField(TEXT("leader_mark"), LeaderMark);
				Row->SetArrayField(TEXT("followers"), FollowersByLeaderMark[LeaderMark]);
				Rows.Add(MakeShared<FJsonValueObject>(Row));
			}
		}
		{
			// NO take_path: apply_route_row_sync has no such parameter (doc 94 section 16 point 5); SubmitSteps leaves this cmd alone.
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("leader_take_path"), Leader.TakePath);
			Kw->SetArrayField(TEXT("rows"), Rows);
			Kw->SetStringField(TEXT("policy"), TheatreRouteRow::LexToString(Input.Policy));
			FTheatreRouteEditStep Step;
			Step.Cmd = TEXT("animlib.apply_route_row_sync");
			Step.Kwargs = Kw;
			Out.Steps.Add(MoveTemp(Step));
		}
		Out.bOk = true;
		return Out;
	}
}

// =========================================================================================================
// Pure: the row edits (slices 6-8; Theatre.Route.Row.DragSteps / .EditSteps / .VaultAcceptPartial)
// =========================================================================================================

namespace TheatreRouteGroup
{
	namespace
	{
		/** theatre_py animlib/_route_take.GAITS (set_route_mark refuses anything else). */
		const TCHAR* const RgeGaits[] = { TEXT("auto"), TEXT("walk"), TEXT("run"), TEXT("sprint") };

		/** Doc 89: a vault suggestion is accepted as kind "vault" (the suggestion's own "kind", TheatreRouteTraversal MarkTraversalToJson). */
		const TCHAR* const RgeVaultKind = TEXT("vault");

		FString RgeKey(const FString& TakePath, const FString& MarkName)
		{
			return TakePath + TEXT("\n") + MarkName;
		}

		FString RgeLastSegment(const FString& Path)
		{
			int32 Slash = INDEX_NONE;
			return Path.FindLastChar(TEXT('/'), Slash) ? Path.Mid(Slash + 1) : Path;
		}

		FTheatreRouteEditStep RgeStep(const TCHAR* Cmd, const TSharedRef<FJsonObject>& Kwargs)
		{
			FTheatreRouteEditStep Step;
			Step.Cmd = Cmd;
			Step.Kwargs = Kwargs;
			return Step;
		}

		/** Every row-edit step names its take explicitly: SubmitSteps would otherwise fill in the TRAY's take. */
		TSharedRef<FJsonObject> RgeMarkKw(const FString& TakePath, const FString& MarkName)
		{
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("take_path"), TakePath);
			Kw->SetStringField(TEXT("mark_name"), MarkName);
			return Kw;
		}

		FString RgeWho(const FRowEditInput& In, int32 M)
		{
			const FRowEditMember& Member = In.Members[M];
			return !Member.DisplayName.IsEmpty() ? Member.DisplayName : RgeLastSegment(Member.View.TakePath);
		}

		int32 RgeMarkIn(const FRowEditInput& In, int32 RowIndex, int32 M)
		{
			const TheatreRouteRow::FRow& Row = In.Membership.Rows[RowIndex];
			return Row.MarkIndexByMember.IsValidIndex(M) ? Row.MarkIndexByMember[M] : INDEX_NONE;
		}

		/** The row's members (leader first, then member order), each holding its row mark in its read. False + OutWhy for a bad row index
		 *  or a member whose read no longer holds the mark the membership names (never a partial edit). */
		bool RgeRowMembers(const FRowEditInput& In, int32 RowIndex, const TCHAR* What, TArray<int32>& OutMembers, FString& OutWhy)
		{
			OutMembers.Reset();
			if (!In.Membership.Rows.IsValidIndex(RowIndex))
			{
				OutWhy = FString::Printf(TEXT("%s: there is no row %d (the characters selected together have %d row(s))."), What, RowIndex,
					In.Membership.Rows.Num());
				return false;
			}
			TArray<FString> Problems;
			auto Consider = [&](int32 M)
			{
				const int32 I = RgeMarkIn(In, RowIndex, M);
				if (I == INDEX_NONE)
				{
					return;
				}
				const FTheatreRouteTakeView& V = In.Members[M].View;
				if (!V.bValid || V.TakePath.IsEmpty() || !V.Marks.IsValidIndex(I))
				{
					Problems.Add(FString::Printf(TEXT("%s's take is not read yet"), *RgeWho(In, M)));
					return;
				}
				OutMembers.Add(M);
			};
			if (In.Members.IsValidIndex(In.LeaderIndex))
			{
				Consider(In.LeaderIndex);
			}
			for (int32 M = 0; M < In.Members.Num(); ++M)
			{
				if (M != In.LeaderIndex)
				{
					Consider(M);
				}
			}
			if (Problems.Num() > 0)
			{
				OutWhy = FString::Printf(TEXT("%s: %s."), What, *FString::Join(Problems, TEXT("; ")));
				return false;
			}
			if (OutMembers.Num() < 2)
			{
				OutWhy = FString::Printf(TEXT("%s: row %d holds fewer than two of the selected characters' marks."), What, RowIndex);
				return false;
			}
			return true;
		}

		struct FRgeSyncRow
		{
			FString LeaderMark;
			/** (take path, mark name). */
			TArray<TPair<FString, FString>> Followers;
		};

		/** Row RowIndex as apply_route_row_sync re-applies it: the leader's mark <- every other member's mark there that is unsynced or
		 *  already arrives with exactly that leader mark. False = the leader has no mark in it, it is skipped, or nobody to send. */
		bool RgeReapplyRow(const FRowEditInput& In, int32 RowIndex, const TSet<FString>& SkipKeys, FRgeSyncRow& Out)
		{
			if (!In.Members.IsValidIndex(In.LeaderIndex) || !In.Membership.Rows.IsValidIndex(RowIndex))
			{
				return false;
			}
			const FTheatreRouteTakeView& LeaderView = In.Members[In.LeaderIndex].View;
			const int32 LeaderMarkIndex = RgeMarkIn(In, RowIndex, In.LeaderIndex);
			if (LeaderMarkIndex == INDEX_NONE || !LeaderView.bValid || !LeaderView.Marks.IsValidIndex(LeaderMarkIndex))
			{
				return false;
			}
			Out.LeaderMark = LeaderView.Marks[LeaderMarkIndex].Name;
			if (SkipKeys.Contains(RgeKey(LeaderView.TakePath, Out.LeaderMark)))
			{
				return false;
			}
			for (int32 M = 0; M < In.Members.Num(); ++M)
			{
				const int32 I = M == In.LeaderIndex ? INDEX_NONE : RgeMarkIn(In, RowIndex, M);
				const FTheatreRouteTakeView& V = In.Members[M].View;
				if (I == INDEX_NONE || !V.bValid || !V.Marks.IsValidIndex(I) || SkipKeys.Contains(RgeKey(V.TakePath, V.Marks[I].Name)))
				{
					continue;
				}
				const FTheatreRouteSyncView& Sync = V.Marks[I].Sync;
				if (Sync.bSet && !(Sync.LeaderTakePath == LeaderView.TakePath && Sync.LeaderMark == Out.LeaderMark))
				{
					continue; // a link to someone else: never re-pointed by a row edit
				}
				Out.Followers.Emplace(V.TakePath, V.Marks[I].Name);
			}
			return Out.Followers.Num() > 0;
		}

		/** ONE apply_route_row_sync over Rows (rows with no follower dropped; nothing appended when none is left - the atomic refuses an
		 *  empty rows list). NO take_path (doc 94 section 16 point 5). */
		void RgeAppendRowSync(const FRowEditInput& In, const TArray<FRgeSyncRow>& Rows, TArray<FTheatreRouteEditStep>& OutSteps)
		{
			if (!In.Members.IsValidIndex(In.LeaderIndex))
			{
				return;
			}
			TArray<TSharedPtr<FJsonValue>> JsonRows;
			for (const FRgeSyncRow& Row : Rows)
			{
				if (Row.Followers.Num() == 0 || Row.LeaderMark.IsEmpty())
				{
					continue;
				}
				TArray<TSharedPtr<FJsonValue>> Followers;
				for (const TPair<FString, FString>& F : Row.Followers)
				{
					Followers.Add(MakeShared<FJsonValueObject>(RgsFollower(F.Key, F.Value)));
				}
				const TSharedRef<FJsonObject> JsonRow = MakeShared<FJsonObject>();
				JsonRow->SetStringField(TEXT("leader_mark"), Row.LeaderMark);
				JsonRow->SetArrayField(TEXT("followers"), Followers);
				JsonRows.Add(MakeShared<FJsonValueObject>(JsonRow));
			}
			if (JsonRows.Num() == 0)
			{
				return;
			}
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("leader_take_path"), In.Members[In.LeaderIndex].View.TakePath);
			Kw->SetArrayField(TEXT("rows"), JsonRows);
			Kw->SetStringField(TEXT("policy"), TheatreRouteRow::LexToString(In.Policy));
			OutSteps.Add(RgeStep(TEXT("animlib.apply_route_row_sync"), Kw));
		}

		/** Existing rows re-applied - under "stops" only (the header's ROW SYNC RULE). */
		void RgeReapplyRows(const FRowEditInput& In, const TArray<int32>& RowIndices, const TSet<FString>& SkipKeys, TArray<FTheatreRouteEditStep>& OutSteps)
		{
			if (In.Policy != TheatreRouteRow::ESyncPolicy::StopsAndGoal)
			{
				return;
			}
			TArray<FRgeSyncRow> Rows;
			TSet<int32> Seen;
			for (const int32 R : RowIndices)
			{
				bool bSeen = false;
				Seen.Add(R, &bSeen);
				FRgeSyncRow Row;
				if (!bSeen && RgeReapplyRow(In, R, SkipKeys, Row))
				{
					Rows.Add(MoveTemp(Row));
				}
			}
			RgeAppendRowSync(In, Rows, OutSteps);
		}

		/** The ordinal mismatch whose interval holds member M's mark MarkIndex (15.4 rule 2: intervals are bounded by the FULL synced rows,
		 *  counted along M's route), or null. */
		const TheatreRouteRow::FOrdinalMismatch* RgeMismatchOf(const FRowEditInput& In, int32 M, int32 MarkIndex)
		{
			const TheatreRouteRow::FRowMembership& Ms = In.Membership;
			if (Ms.Mismatches.Num() == 0 || Ms.bFullRowsCrossed || MarkIndex < 1)
			{
				return nullptr;
			}
			const int32 N = In.Members.Num();
			int32 Interval = 0;
			for (const TheatreRouteRow::FRow& Row : Ms.Rows)
			{
				if (Row.Source == TheatreRouteRow::ERowSource::Synced && Row.NumMembersPresent() == N && Row.MarkIndexByMember.IsValidIndex(M)
					&& Row.MarkIndexByMember[M] < MarkIndex)
				{
					++Interval;
				}
			}
			return Ms.Mismatches.FindByPredicate([Interval](const TheatreRouteRow::FOrdinalMismatch& X) { return X.IntervalIndex == Interval; });
		}

		/** The re-pins of member M's moved marks and the mark after each, against After (one call per member, names de-duplicated). */
		void RgeRepinMember(const FTheatreRouteTakeView& After, const TArray<int32>& MarkIndices, FRepinFn Repin, TArray<FTheatreRouteEditStep>& OutSteps)
		{
			TArray<FString> Affected;
			for (const int32 I : MarkIndices)
			{
				if (After.Marks.IsValidIndex(I))
				{
					Affected.AddUnique(After.Marks[I].Name);
				}
				if (After.Marks.IsValidIndex(I + 1))
				{
					Affected.AddUnique(After.Marks[I + 1].Name);
				}
			}
			if (Affected.Num() > 0)
			{
				Repin(After, Affected, OutSteps);
			}
		}

		/** One set_route_mark location step per (member, mark index, new location), then the per-member re-pins. */
		struct FRgeMove
		{
			int32 M = INDEX_NONE;
			int32 I = INDEX_NONE;
			FVector At = FVector::ZeroVector;
		};
		void RgeAppendMoves(const FRowEditInput& In, const TArray<FRgeMove>& Moves, FRepinFn Repin, TArray<FTheatreRouteEditStep>& OutSteps)
		{
			for (const FRgeMove& Move : Moves)
			{
				const FTheatreRouteTakeView& V = In.Members[Move.M].View;
				const TSharedRef<FJsonObject> Kw = RgeMarkKw(V.TakePath, V.Marks[Move.I].Name);
				Kw->SetArrayField(TEXT("location"), RgsVec(Move.At));
				OutSteps.Add(RgeStep(TEXT("animlib.set_route_mark"), Kw));
			}
			// A traversal pin depends on its mark and the mark before it only: re-pin each moved mark's own and the next mark's, against the
			// take as it will be (the edit service's CommitHandleDrag rule, per member).
			for (int32 M = 0; M < In.Members.Num(); ++M)
			{
				FTheatreRouteTakeView After = In.Members[M].View;
				TArray<int32> Indices;
				for (const FRgeMove& Move : Moves)
				{
					if (Move.M == M)
					{
						After.Marks[Move.I].Location = Move.At;
						After.Marks[Move.I].bHasLocation = true;
						Indices.Add(Move.I);
					}
				}
				if (Indices.Num() > 0)
				{
					RgeRepinMember(After, Indices, Repin, OutSteps);
				}
			}
		}
	}

	TArray<TheatreRouteRow::FRowMemberInput> MembershipInputs(const TArray<FRowEditMember>& Members)
	{
		TArray<TheatreRouteRow::FRowMemberInput> Out;
		for (const FRowEditMember& Member : Members)
		{
			TheatreRouteRow::FRowMemberInput In;
			In.TakePath = Member.View.TakePath;
			In.DisplayName = Member.DisplayName;
			if (Member.View.bValid)
			{
				In.Marks = MemberFromView(Member.View, Member.DisplayName).Marks;
			}
			Out.Add(MoveTemp(In));
		}
		return Out;
	}

	FLinearColor MemberColour(int32 MemberIndex)
	{
		// TWO-WAY DEFAULT (MY call): six easily told-apart hues at the edit service's handle alpha (0.35); member 0 keeps the edit service's
		// own handle blue so a character looks the same when it is first ticked. Cycled past six (a group that large is rare in previz).
		static const FLinearColor Palette[] = {
			FLinearColor(0.55f, 0.75f, 1.00f, 0.35f),
			FLinearColor(1.00f, 0.62f, 0.35f, 0.35f),
			FLinearColor(0.45f, 0.90f, 0.55f, 0.35f),
			FLinearColor(0.95f, 0.50f, 0.85f, 0.35f),
			FLinearColor(0.98f, 0.88f, 0.40f, 0.35f),
			FLinearColor(0.50f, 0.95f, 0.95f, 0.35f),
		};
		const int32 Count = UE_ARRAY_COUNT(Palette);
		return Palette[((MemberIndex % Count) + Count) % Count];
	}

	FRowEditPlan PlanRowMove(const FRowEditInput& In, const TArray<FMovedMark>& Moved, FGroundZFn GroundZAt, FRepinFn Repin)
	{
		FRowEditPlan Out;
		TArray<FRgeMove> Moves;
		TSet<FString> Covered; // "m:i"
		TArray<int32> MovedRows;
		TArray<FString> Problems;
		auto Cover = [&Covered](int32 M, int32 I)
		{
			bool bAlready = false;
			Covered.Add(FString::Printf(TEXT("%d:%d"), M, I), &bAlready);
			return !bAlready;
		};
		for (const FMovedMark& Drag : Moved)
		{
			if (!In.Members.IsValidIndex(Drag.MemberIndex))
			{
				continue;
			}
			const FTheatreRouteTakeView& V = In.Members[Drag.MemberIndex].View;
			const int32 I = V.Marks.IndexOfByPredicate([&Drag](const FTheatreRouteMarkView& X) { return X.Name == Drag.MarkName; });
			if (!V.bValid || I == INDEX_NONE || !V.Marks[I].bHasLocation)
			{
				Problems.Add(FString::Printf(TEXT("%s has no mark %s with a location to move"), *RgeWho(In, Drag.MemberIndex), *Drag.MarkName));
				continue;
			}
			const FVector Offset = Drag.NewLocation - V.Marks[I].Location;
			const int32 R = In.Membership.FindRow(Drag.MemberIndex, I);
			if (R == INDEX_NONE)
			{
				if (Cover(Drag.MemberIndex, I))
				{
					Moves.Add({ Drag.MemberIndex, I, Drag.NewLocation });
				}
				// 15.4 rule 2: pass-through marks whose counts differ between two full rows are in no row; the drag moves this one alone and
				// the tray says so once.
				const TheatreRouteRow::FOrdinalMismatch* Mismatch = V.Marks[I].Sync.bSet ? nullptr : RgeMismatchOf(In, Drag.MemberIndex, I);
				if (Mismatch)
				{
					TArray<FString> Counts;
					for (int32 M = 0; M < In.Members.Num() && M < Mismatch->UnsyncedCountByMember.Num(); ++M)
					{
						Counts.Add(FString::Printf(TEXT("%s %d"), *RgeWho(In, M), Mismatch->UnsyncedCountByMember[M]));
					}
					Out.RaggedNotes.Add(FString::Printf(TEXT("These pass-through marks are no longer a row (different counts: %s) - they move one at a time; Re-lay or delete the extra mark to make them a row again."),
						*FString::Join(Counts, TEXT(", "))));
				}
				continue;
			}
			if (MovedRows.Contains(R))
			{
				continue; // the row already moves by its first moved handle's offset
			}
			MovedRows.Add(R);
			for (int32 M = 0; M < In.Members.Num(); ++M)
			{
				const int32 J = RgeMarkIn(In, R, M);
				if (J == INDEX_NONE)
				{
					continue;
				}
				const FTheatreRouteTakeView& MV = In.Members[M].View;
				if (!MV.bValid || !MV.Marks.IsValidIndex(J) || !MV.Marks[J].bHasLocation)
				{
					Problems.Add(FString::Printf(TEXT("%s's mark in that row has no location (its take is not read yet)"), *RgeWho(In, M)));
					continue;
				}
				if (Cover(M, J))
				{
					Moves.Add({ M, J, MV.Marks[J].Location + Offset });
				}
			}
		}
		// Re-drop every moved mark to the stage ground under its new spot (doc 94 15.3 point 5), probing from above old + offset.
		for (FRgeMove& Move : Moves)
		{
			const TOptional<double> GroundZ = GroundZAt(Move.At);
			if (!GroundZ.IsSet())
			{
				Problems.Add(FString::Printf(TEXT("%s has no stage ground under %s's new spot"), *RgeWho(In, Move.M), *In.Members[Move.M].View.Marks[Move.I].Name));
				continue;
			}
			Move.At.Z = GroundZ.GetValue();
		}
		if (Problems.Num() > 0)
		{
			Out.RefusedReason = FString::Printf(TEXT("Not moved: %s."), *FString::Join(Problems, TEXT("; ")));
			Out.RaggedNotes.Reset();
			return Out;
		}
		if (Moves.Num() == 0)
		{
			Out.RefusedReason = TEXT("Not moved: none of the moved handles is a mark of the characters selected together.");
			Out.RaggedNotes.Reset();
			return Out;
		}
		RgeAppendMoves(In, Moves, Repin, Out.Steps);
		RgeReapplyRows(In, MovedRows, TSet<FString>(), Out.Steps);
		Out.Label = Moves.Num() == 1 ? FString::Printf(TEXT("Move mark %s"), *In.Members[Moves[0].M].View.Marks[Moves[0].I].Name)
			: MovedRows.Num() > 0 ? FString::Printf(TEXT("Move row (%d marks)"), Moves.Num())
			: FString::Printf(TEXT("Move %d marks"), Moves.Num());
		Out.bOk = true;
		return Out;
	}

	FRowEditPlan PlanDeleteRow(const FRowEditInput& In, int32 RowIndex, FRepinFn Repin)
	{
		FRowEditPlan Out;
		TArray<int32> Present;
		if (!RgeRowMembers(In, RowIndex, TEXT("Row not deleted"), Present, Out.RefusedReason))
		{
			return Out;
		}
		TSet<FString> Deleted;
		for (const int32 M : Present)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			const int32 I = RgeMarkIn(In, RowIndex, M);
			if (I == 0)
			{
				Out.RefusedReason = FString::Printf(TEXT("Row not deleted: %s's mark in it is its START, which cannot be removed."), *RgeWho(In, M));
				return Out;
			}
			Deleted.Add(RgeKey(V.TakePath, V.Marks[I].Name));
		}
		// Followers first, the leader last: no step ever leaves a follower naming a leader mark that is already gone (validity is judged after
		// the whole batch anyway; this keeps every intermediate state sane).
		TArray<int32> Order;
		for (const int32 M : Present)
		{
			if (M != In.LeaderIndex)
			{
				Order.Add(M);
			}
		}
		if (Present.Contains(In.LeaderIndex))
		{
			Order.Add(In.LeaderIndex);
		}
		for (const int32 M : Order)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			Out.Steps.Add(RgeStep(TEXT("animlib.remove_route_mark"), RgeMarkKw(V.TakePath, V.Marks[RgeMarkIn(In, RowIndex, M)].Name)));
		}
		// The mark after each deleted one has a new previous mark: its pin is re-derived in the same edit (SubmitRemoveMark's rule).
		TArray<int32> PreviousRows;
		for (const int32 M : Present)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			const int32 I = RgeMarkIn(In, RowIndex, M);
			if (V.Marks.IsValidIndex(I + 1))
			{
				FTheatreRouteTakeView After = V;
				const FString NextName = After.Marks[I + 1].Name;
				After.Marks.RemoveAt(I);
				for (int32 K = 0; K < After.Marks.Num(); ++K)
				{
					After.Marks[K].Index = K;
				}
				Repin(After, { NextName }, Out.Steps);
			}
			// 15.6: deleting the last row makes each previous mark the GOAL - its row is re-applied ("stops").
			const int32 PreviousRow = In.Membership.FindRow(M, I - 1);
			if (PreviousRow != INDEX_NONE && PreviousRow != RowIndex)
			{
				PreviousRows.AddUnique(PreviousRow);
			}
			// A link the delete breaks on a mark that is NOT deleted (a character outside the selection, or outside the row).
			for (const FTheatreRouteFollowerView& F : V.Marks[I].FollowedBy)
			{
				if (!Deleted.Contains(RgeKey(F.TakePath, F.FollowerMark)))
				{
					const FString FollowerName = !F.DisplayName.IsEmpty() ? F.DisplayName : (!F.Character.IsEmpty() ? RgeLastSegment(F.Character) : RgeLastSegment(F.TakePath));
					Out.Notes.Add(FString::Printf(TEXT("%s's %s arrived with %s's %s, which is deleted - its \"Arrive with\" now reads broken"), *FollowerName,
						*F.FollowerMark, *RgeWho(In, M), *V.Marks[I].Name));
				}
			}
		}
		RgeReapplyRows(In, PreviousRows, Deleted, Out.Steps);
		Out.Label = FString::Printf(TEXT("Delete row (%d marks)"), Present.Num());
		Out.bOk = true;
		return Out;
	}

	FRowEditPlan PlanReLayRow(const FRowEditInput& In, int32 RowIndex, FGroundZFn GroundZAt, FRepinFn Repin)
	{
		FRowEditPlan Out;
		TArray<int32> Present;
		if (!RgeRowMembers(In, RowIndex, TEXT("Row not re-laid"), Present, Out.RefusedReason))
		{
			return Out;
		}
		TArray<FString> Problems;
		TArray<FVector> Previous, Now;
		for (const int32 M : Present)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			const int32 I = RgeMarkIn(In, RowIndex, M);
			if (I < 1 || !V.Marks[I].bHasLocation || !V.Marks[I - 1].bHasLocation)
			{
				Problems.Add(FString::Printf(TEXT("%s's row mark or the mark before it has no location"), *RgeWho(In, M)));
				continue;
			}
			Previous.Add(V.Marks[I - 1].Location);
			Now.Add(V.Marks[I].Location);
		}
		if (Problems.Num() > 0)
		{
			Out.RefusedReason = FString::Printf(TEXT("Row not re-laid: %s."), *FString::Join(Problems, TEXT("; ")));
			return Out;
		}
		FVector Centroid = FVector::ZeroVector;
		for (const FVector& P : Now)
		{
			Centroid += P;
		}
		Centroid /= double(Now.Num());

		// The current travel direction (15.7 "Re-lay row"): where the members come from (their previous marks) -> where the row is now.
		TheatreRouteRow::FRowLayoutInput LayoutIn;
		LayoutIn.AnchorLocations = Previous;
		LayoutIn.Click = Centroid;
		LayoutIn.SpacingCm = In.SpacingCm;
		LayoutIn.PreviousRight = In.PreviousRight;
		LayoutIn.CameraRight = In.CameraRight;
		const TheatreRouteRow::FRowLayout Layout = TheatreRouteRow::LayoutRow(LayoutIn);
		// MY call: left to right by where the ROW marks stand now (not where the members came from): re-laying fixes the spacing and the
		// line, it never swaps two characters' sides.
		const TArray<int32> LeftToRight = TheatreRouteRow::OrderLeftToRight(Now, Layout.Right);

		TArray<FRgeMove> Moves;
		Moves.SetNum(Present.Num());
		for (int32 Slot = 0; Slot < LeftToRight.Num(); ++Slot)
		{
			const int32 K = LeftToRight[Slot];
			const FVector At = TheatreRouteRow::SlotLocation(Centroid, Layout.Right, Slot, Present.Num(), In.SpacingCm);
			FRgeMove& Move = Moves[K];
			Move.M = Present[K];
			Move.I = RgeMarkIn(In, RowIndex, Move.M);
			Move.At = FVector(At.X, At.Y, Now[K].Z); // probe from the mark's own height (a mark on a box top stays findable)
			const TOptional<double> GroundZ = GroundZAt(Move.At);
			if (!GroundZ.IsSet())
			{
				Problems.Add(FString::Printf(TEXT("%s has no stage ground under its new spot"), *RgeWho(In, Move.M)));
				continue;
			}
			Move.At.Z = GroundZ.GetValue();
		}
		if (Problems.Num() > 0)
		{
			Out.RefusedReason = FString::Printf(TEXT("Row not re-laid: %s."), *FString::Join(Problems, TEXT("; ")));
			return Out;
		}
		RgeAppendMoves(In, Moves, Repin, Out.Steps);
		RgeReapplyRows(In, { RowIndex }, TSet<FString>(), Out.Steps);
		Out.Label = FString::Printf(TEXT("Re-lay row (%d marks, %.0f cm apart)"), Present.Num(), In.SpacingCm);
		Out.bOk = true;
		return Out;
	}

	FRowEditPlan PlanRowGait(const FRowEditInput& In, int32 RowIndex, const FString& Gait)
	{
		FRowEditPlan Out;
		bool bKnown = false;
		for (const TCHAR* Known : RgeGaits)
		{
			bKnown |= Gait == Known;
		}
		if (!bKnown)
		{
			Out.RefusedReason = FString::Printf(TEXT("Row gait not set: '%s' is not a gait (auto, walk, run or sprint)."), *Gait);
			return Out;
		}
		TArray<int32> Present;
		if (!RgeRowMembers(In, RowIndex, TEXT("Row gait not set"), Present, Out.RefusedReason))
		{
			return Out;
		}
		for (const int32 M : Present)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			const TSharedRef<FJsonObject> Kw = RgeMarkKw(V.TakePath, V.Marks[RgeMarkIn(In, RowIndex, M)].Name);
			Kw->SetStringField(TEXT("gait"), Gait);
			Out.Steps.Add(RgeStep(TEXT("animlib.set_route_mark"), Kw));
		}
		Out.Label = FString::Printf(TEXT("Row gait: %s (%d marks)"), *Gait, Present.Num());
		Out.bOk = true;
		return Out;
	}

	FRowEditPlan PlanRowTravel(const FRowEditInput& In, int32 RowIndex, TOptional<double> Seconds)
	{
		FRowEditPlan Out;
		if (Seconds.IsSet() && !(FMath::IsFinite(Seconds.GetValue()) && Seconds.GetValue() > 0.0))
		{
			Out.RefusedReason = FString::Printf(TEXT("Row travel time not set: %g s is not a time (more than 0, or clear)."), Seconds.GetValue());
			return Out;
		}
		TArray<int32> Present;
		if (!RgeRowMembers(In, RowIndex, TEXT("Row travel time not set"), Present, Out.RefusedReason))
		{
			return Out;
		}
		if (!Present.Contains(In.LeaderIndex))
		{
			Out.RefusedReason = FString::Printf(TEXT("Row travel time not set: the leader%s has no mark in this row (the time goes on the leader's leg only)."),
				In.Members.IsValidIndex(In.LeaderIndex) ? *FString::Printf(TEXT(" (%s)"), *RgeWho(In, In.LeaderIndex)) : TEXT(""));
			return Out;
		}
		const FTheatreRouteTakeView& LeaderView = In.Members[In.LeaderIndex].View;
		const FString LeaderMark = LeaderView.Marks[RgeMarkIn(In, RowIndex, In.LeaderIndex)].Name;
		const TSharedRef<FJsonObject> Kw = RgeMarkKw(LeaderView.TakePath, LeaderMark);
		if (Seconds.IsSet())
		{
			Kw->SetNumberField(TEXT("travel_seconds"), Seconds.GetValue());
		}
		else
		{
			TArray<TSharedPtr<FJsonValue>> Clear;
			Clear.Add(MakeShared<FJsonValueString>(TEXT("travel_seconds")));
			Kw->SetArrayField(TEXT("clear"), Clear);
		}
		Out.Steps.Add(RgeStep(TEXT("animlib.set_route_mark"), Kw));
		for (const int32 M : Present)
		{
			const FTheatreRouteMarkView& Mark = In.Members[M].View.Marks[RgeMarkIn(In, RowIndex, M)];
			if (M != In.LeaderIndex && Mark.TravelSeconds.IsSet())
			{
				// Doc 94 5.2.2: a follower leg with its own authored time is never re-timed to its leader.
				Out.Notes.Add(FString::Printf(TEXT("%s has its own travel time (%.2f s) on the leg into %s, so it does not keep pace with %s there - clear it on its card to follow"),
					*RgeWho(In, M), Mark.TravelSeconds.GetValue(), *Mark.Name, *RgeWho(In, In.LeaderIndex)));
			}
		}
		Out.Label = Seconds.IsSet() ? FString::Printf(TEXT("Row travel time: %.2f s (%s)"), Seconds.GetValue(), *RgeWho(In, In.LeaderIndex))
			: FString::Printf(TEXT("Row travel time cleared (%s)"), *RgeWho(In, In.LeaderIndex));
		Out.bOk = true;
		return Out;
	}

	FRowEditPlan PlanRowBeat(const FRowEditInput& In, int32 RowIndex, const FString& Kind, double DurationSeconds, bool bElasticOnFollowers)
	{
		FRowEditPlan Out;
		if (Kind.IsEmpty())
		{
			Out.RefusedReason = TEXT("Row beat not added: no beat kind given.");
			return Out;
		}
		TArray<int32> Present;
		if (!RgeRowMembers(In, RowIndex, TEXT("Row beat not added"), Present, Out.RefusedReason))
		{
			return Out;
		}
		for (const int32 M : Present)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			const TSharedRef<FJsonObject> Kw = RgeMarkKw(V.TakePath, V.Marks[RgeMarkIn(In, RowIndex, M)].Name);
			Kw->SetStringField(TEXT("kind"), Kind);
			// MY call: 0 (or less) = unauthored, the clip's natural length - add_route_beat refuses a duration that is not > 0.
			if (FMath::IsFinite(DurationSeconds) && DurationSeconds > 0.0)
			{
				Kw->SetNumberField(TEXT("duration_seconds"), DurationSeconds);
			}
			if (bElasticOnFollowers && M != In.LeaderIndex)
			{
				Kw->SetBoolField(TEXT("elastic"), true);
			}
			Out.Steps.Add(RgeStep(TEXT("animlib.add_route_beat"), Kw));
		}
		// 15.6: a beat makes a PASS a STOP - under "stops" that row must now be synced.
		RgeReapplyRows(In, { RowIndex }, TSet<FString>(), Out.Steps);
		Out.Label = FString::Printf(TEXT("Row beat: %s (%d marks)"), *Kind, Present.Num());
		Out.bOk = true;
		return Out;
	}

	FRowEditPlan PlanChangeLeader(const FRowEditInput& In, int32 NewLeaderIndex)
	{
		FRowEditPlan Out;
		if (!In.Members.IsValidIndex(NewLeaderIndex))
		{
			Out.RefusedReason = TEXT("Leader not changed: the new leader is not one of the characters selected together.");
			return Out;
		}
		TArray<FString> Unread;
		for (int32 M = 0; M < In.Members.Num(); ++M)
		{
			if (!In.Members[M].View.bValid)
			{
				Unread.Add(RgeWho(In, M));
			}
		}
		if (Unread.Num() > 0)
		{
			// Never re-point from a partial picture: an unread member's links would be missed and left pointing at the old leader.
			Out.RefusedReason = FString::Printf(TEXT("Leader not changed: %s's take is not read yet."), *FString::Join(Unread, TEXT(", ")));
			return Out;
		}
		const TheatreRouteRow::FReLeaderResult ReLed = TheatreRouteRow::ReLeader(MembershipInputs(In.Members), NewLeaderIndex);
		if (!ReLed.bOk)
		{
			Out.RefusedReason = FString::Printf(TEXT("Leader not changed: %s"), *ReLed.RefusedReason);
			return Out;
		}
		for (const TheatreRouteRow::FSyncEdit& Edit : ReLed.Edits)
		{
			const TSharedRef<FJsonObject> Kw = RgeMarkKw(In.Members[Edit.MemberIndex].View.TakePath, Edit.MarkName);
			if (!Edit.IsClear())
			{
				// A clear sends no leader and NO offset (set_route_mark_sync refuses an offset with no leader).
				Kw->SetStringField(TEXT("leader_take_path"), Edit.LeaderTakePath);
				Kw->SetStringField(TEXT("leader_mark"), Edit.LeaderMark);
				Kw->SetNumberField(TEXT("offset_seconds"), Edit.OffsetSeconds);
			}
			Out.Steps.Add(RgeStep(TEXT("animlib.set_route_mark_sync"), Kw));
		}
		const int32 NumLinks = Out.Steps.Num();
		if (NumLinks == 0)
		{
			Out.Notes.Add(FString::Printf(TEXT("%s already leads every link among the characters selected together - nothing to re-point"), *RgeWho(In, NewLeaderIndex)));
		}

		// Doc 94 17d: the row travel time follows the leader. A re-pointed row = an edit on the OLD leader's mark L that now arrives with
		// the new leader's mark (its LeaderMark); only those marks are considered - nothing else's travel time is touched.
		const int32 OldLeaderIndex = ReLed.OldLeaderTakePath.IsEmpty() ? INDEX_NONE
			: In.Members.IndexOfByPredicate([&ReLed](const FRowEditMember& M) { return M.View.TakePath == ReLed.OldLeaderTakePath; });
		int32 NumTravelMoved = 0;
		if (OldLeaderIndex != INDEX_NONE && OldLeaderIndex != NewLeaderIndex)
		{
			const FTheatreRouteTakeView& OldView = In.Members[OldLeaderIndex].View;
			const FTheatreRouteTakeView& NewView = In.Members[NewLeaderIndex].View;
			for (const TheatreRouteRow::FSyncEdit& Edit : ReLed.Edits)
			{
				if (Edit.MemberIndex != OldLeaderIndex || Edit.IsClear())
				{
					continue;
				}
				const FTheatreRouteMarkView* From = OldView.FindMark(Edit.MarkName);
				const FTheatreRouteMarkView* To = NewView.FindMark(Edit.LeaderMark);
				if (!From || !To || !From->TravelSeconds.IsSet())
				{
					continue; // no row time on the old leader's leg into this row (ReLeader guarantees To exists)
				}
				const double Seconds = From->TravelSeconds.GetValue();
				{
					const TSharedRef<FJsonObject> Kw = RgeMarkKw(NewView.TakePath, To->Name);
					Kw->SetNumberField(TEXT("travel_seconds"), Seconds);
					Out.Steps.Add(RgeStep(TEXT("animlib.set_route_mark"), Kw));
				}
				{
					const TSharedRef<FJsonObject> Kw = RgeMarkKw(OldView.TakePath, From->Name);
					TArray<TSharedPtr<FJsonValue>> Clear;
					Clear.Add(MakeShared<FJsonValueString>(TEXT("travel_seconds")));
					Kw->SetArrayField(TEXT("clear"), Clear);
					Out.Steps.Add(RgeStep(TEXT("animlib.set_route_mark"), Kw));
				}
				++NumTravelMoved;
				if (To->TravelSeconds.IsSet() && To->TravelSeconds.GetValue() != Seconds)
				{
					// MY call: the row's time (the old leader's) wins - it is what "Row travel time" set; the new leader's own earlier time was a
					// follower's override that kept it from keeping pace.
					Out.Notes.Add(FString::Printf(TEXT("%s's own travel time into %s (%.2f s) is replaced by the row's %.2f s"), *RgeWho(In, NewLeaderIndex),
						*To->Name, To->TravelSeconds.GetValue(), Seconds));
				}
			}
		}
		Out.Label = NumTravelMoved > 0
			? FString::Printf(TEXT("Change leader to %s (%d link(s), %d row travel time(s) moved)"), *RgeWho(In, NewLeaderIndex), NumLinks, NumTravelMoved)
			: FString::Printf(TEXT("Change leader to %s (%d link(s))"), *RgeWho(In, NewLeaderIndex), NumLinks);
		Out.bOk = true;
		return Out;
	}

	FString ReadSuggestionObstacle(const TSharedPtr<FJsonObject>& PreviewRoot, const FString& MarkName)
	{
		const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
		if (!PreviewRoot.IsValid() || !PreviewRoot->TryGetArrayField(TEXT("marks"), Marks) || !Marks)
		{
			return FString();
		}
		for (const TSharedPtr<FJsonValue>& Value : *Marks)
		{
			const TSharedPtr<FJsonObject>* Mark = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Mark) || !Mark || !Mark->IsValid())
			{
				continue;
			}
			FString Name;
			if (!(*Mark)->TryGetStringField(TEXT("name"), Name) || Name != MarkName)
			{
				continue;
			}
			const TSharedPtr<FJsonObject>* Traversal = nullptr;
			const TSharedPtr<FJsonObject>* Suggestion = nullptr;
			FString Obstacle;
			if ((*Mark)->TryGetObjectField(TEXT("traversal"), Traversal) && Traversal && Traversal->IsValid()
				&& (*Traversal)->TryGetObjectField(TEXT("suggestion"), Suggestion) && Suggestion && Suggestion->IsValid())
			{
				(*Suggestion)->TryGetStringField(TEXT("obstacle_path"), Obstacle);
			}
			return Obstacle;
		}
		return FString();
	}

	FRowEditPlan PlanRowVault(const FRowEditInput& In, int32 RowIndex, const TArray<FString>& SuggestedObstacleByMember, FVaultAcceptFn Accept, FRepinFn Repin)
	{
		FRowEditPlan Out;
		TArray<int32> Present;
		if (!RgeRowMembers(In, RowIndex, TEXT("Vault not accepted"), Present, Out.RefusedReason))
		{
			return Out;
		}
		auto SuggestedFor = [&SuggestedObstacleByMember](int32 M)
		{
			return SuggestedObstacleByMember.IsValidIndex(M) ? SuggestedObstacleByMember[M] : FString();
		};
		// MY call: the obstacle suggested on the most members' legs; a tie goes to the first in Present order, which is the leader first.
		FString Obstacle;
		int32 BestCount = 0;
		for (const int32 M : Present)
		{
			const FString Candidate = SuggestedFor(M);
			if (Candidate.IsEmpty())
			{
				continue;
			}
			int32 Count = 0;
			for (const int32 Other : Present)
			{
				Count += SuggestedFor(Other) == Candidate ? 1 : 0;
			}
			if (Count > BestCount)
			{
				BestCount = Count;
				Obstacle = Candidate;
			}
		}
		if (Obstacle.IsEmpty())
		{
			Out.RefusedReason = FString::Printf(TEXT("Vault not accepted: the path prediction offers no vault on any selected character's leg into row %d."), RowIndex);
			return Out;
		}
		const FString ObstacleName = RgeLastSegment(Obstacle);

		TArray<FString> Misses;
		TMap<int32, FString> NewMarkOf;
		for (const int32 M : Present)
		{
			const FTheatreRouteTakeView& V = In.Members[M].View;
			const int32 I = RgeMarkIn(In, RowIndex, M);
			const FString Who = RgeWho(In, M);
			const FString Suggested = SuggestedFor(M);
			if (Suggested != Obstacle)
			{
				Misses.Add(Suggested.IsEmpty()
					? FString::Printf(TEXT("%s's line misses %s - walks around"), *Who, *ObstacleName)
					: FString::Printf(TEXT("%s's leg is offered a vault over %s instead, not %s - walks around"), *Who, *RgeLastSegment(Suggested), *ObstacleName));
				continue;
			}
			if (I < 1 || !V.Marks[I].bHasLocation || !V.Marks[I - 1].bHasLocation)
			{
				Misses.Add(FString::Printf(TEXT("%s's row mark or the mark before it has no location - walks around"), *Who));
				continue;
			}
			if (V.NextSerial < 1)
			{
				Misses.Add(FString::Printf(TEXT("%s's take reports no mark counter, so its pass mark cannot be named - walks around"), *Who));
				continue;
			}
			FVaultGeometry Geometry;
			FString Why;
			switch (Accept(V.Marks[I - 1].Location, V.Marks[I].Location, Obstacle, Geometry, Why))
			{
			case EVaultLine::Misses:
				Misses.Add(FString::Printf(TEXT("%s's line misses %s - walks around"), *Who, *ObstacleName));
				continue;
			case EVaultLine::Unreadable:
				Misses.Add(FString::Printf(TEXT("%s cannot be measured for %s (%s) - walks around"), *ObstacleName, *Who, *Why));
				continue;
			case EVaultLine::SamePlace:
				Misses.Add(FString::Printf(TEXT("%s's row mark and the mark before it are in the same place - walks around"), *Who));
				continue;
			default:
				break;
			}

			// The tray's Accept (UTheatreRouteEditService::SubmitSuggestedTraversal), per member: add, order it before the row mark, store the
			// pinned vault on it, re-pin the row mark's own traversal (its previous mark changed).
			const FString NewName = PredictMarkName(V.NextSerial);
			FTheatreRouteTakeView After = V;
			{
				FTheatreRouteMarkView Inserted;
				Inserted.Name = NewName;
				Inserted.Kind = TEXT("PASS");
				Inserted.bHasLocation = true;
				Inserted.Location = Geometry.MarkLocation;
				After.Marks.Insert(MoveTemp(Inserted), I);
				for (int32 K = 0; K < After.Marks.Num(); ++K)
				{
					After.Marks[K].Index = K;
				}
			}
			{
				const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
				Kw->SetStringField(TEXT("take_path"), V.TakePath);
				Kw->SetArrayField(TEXT("location"), RgsVec(Geometry.MarkLocation));
				Out.Steps.Add(RgeStep(TEXT("animlib.add_route_mark"), Kw));
			}
			{
				TArray<TSharedPtr<FJsonValue>> Order;
				for (const FTheatreRouteMarkView& Mark : After.Marks)
				{
					Order.Add(MakeShared<FJsonValueString>(Mark.Name));
				}
				const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
				Kw->SetStringField(TEXT("take_path"), V.TakePath);
				Kw->SetArrayField(TEXT("mark_order"), Order);
				Out.Steps.Add(RgeStep(TEXT("animlib.reorder_route_marks"), Kw));
			}
			{
				const TSharedRef<FJsonObject> Kw = RgeMarkKw(V.TakePath, NewName);
				Kw->SetStringField(TEXT("kind"), RgeVaultKind);
				Kw->SetStringField(TEXT("obstacle_path"), Obstacle);
				Kw->SetArrayField(TEXT("cross_point"), RgsVec(Geometry.CrossPoint));
				Kw->SetArrayField(TEXT("cross_direction"), RgsVec(FVector(Geometry.CrossDirection.X, Geometry.CrossDirection.Y, 0.0)));
				Out.Steps.Add(RgeStep(TEXT("animlib.add_route_event"), Kw));
			}
			Repin(After, { V.Marks[I].Name }, Out.Steps);
			NewMarkOf.Add(M, NewName);
		}
		if (NewMarkOf.Num() == 0)
		{
			Out.Steps.Reset();
			Out.RefusedReason = FString::Printf(TEXT("Vault not accepted: nobody can vault %s - %s."), *ObstacleName, *FString::Join(Misses, TEXT("; ")));
			return Out;
		}
		Out.Notes = Misses;
		// The new pass marks are a NEW row (sent under both policies; under "stops" a PASS is cleared, which leaves it loose).
		if (const FString* LeaderNew = NewMarkOf.Find(In.LeaderIndex))
		{
			FRgeSyncRow Row;
			Row.LeaderMark = *LeaderNew;
			for (const int32 M : Present)
			{
				if (M != In.LeaderIndex && NewMarkOf.Contains(M))
				{
					Row.Followers.Emplace(In.Members[M].View.TakePath, NewMarkOf[M]);
				}
			}
			RgeAppendRowSync(In, { Row }, Out.Steps);
		}
		else if (NewMarkOf.Num() > 0 && In.Members.IsValidIndex(In.LeaderIndex))
		{
			Out.Notes.Add(FString::Printf(TEXT("%s (the leader) walks around, so the vaulting characters' new pass marks run loose (no \"Arrive with\")"),
				*RgeWho(In, In.LeaderIndex)));
		}
		Out.Label = FString::Printf(TEXT("Row vault over %s (%d pass mark(s) added)"), *ObstacleName, NewMarkOf.Num());
		Out.bOk = true;
		return Out;
	}

	// ---- doc 94 17d: per-member preview bookkeeping ----

	FString PreviewInputKey(const FPreviewKeyTake& Own, const TArray<FPreviewKeyTake>& Leaders)
	{
		auto One = [](const FPreviewKeyTake& T)
		{
			return FString::Printf(TEXT("%s=%s/%s/%d"), *T.TakePath, *T.InputHash, *T.State, T.bActive ? 1 : 0);
		};
		TArray<FString> Parts;
		for (const FPreviewKeyTake& T : Leaders)
		{
			Parts.Add(One(T));
		}
		Parts.Sort();
		return One(Own) + TEXT("|") + FString::Join(Parts, TEXT(";"));
	}

	FString PreviewSignature(const FTheatreRouteTakeView& View)
	{
		if (!View.bValid || !View.bHasPreview)
		{
			return FString();
		}
		FString Sig = View.bPreviewOk ? TEXT("ok") : TEXT("failed");
		for (const FTheatreRouteMarkView& Mark : View.Marks)
		{
			Sig += FString::Printf(TEXT(";%s=%s"), *Mark.Name,
				Mark.ArriveSeconds.IsSet() ? *FString::Printf(TEXT("%.4f"), Mark.ArriveSeconds.GetValue()) : TEXT("-"));
			if (Mark.Sync.bSet && Mark.Sync.bHasPreview)
			{
				Sig += FString::Printf(TEXT("[%s:%s]"), *Mark.Sync.Status,
					Mark.Sync.TargetSeconds.IsSet() ? *FString::Printf(TEXT("%.4f"), Mark.Sync.TargetSeconds.GetValue()) : TEXT("-"));
			}
		}
		return Sig;
	}

	TArray<FString> MembersWaitingFor(const FString& Prim, const TMap<FString, TArray<FString>>& LeadersOf)
	{
		TSet<FString> Found;
		TArray<FString> Frontier = { Prim };
		while (Frontier.Num() > 0)
		{
			const FString Leader = Frontier.Pop();
			for (const TPair<FString, TArray<FString>>& Entry : LeadersOf)
			{
				if (Entry.Key != Prim && Entry.Value.Contains(Leader) && !Found.Contains(Entry.Key))
				{
					Found.Add(Entry.Key);
					Frontier.Add(Entry.Key);
				}
			}
		}
		TArray<FString> Out = Found.Array();
		Out.Sort();
		return Out;
	}
}

// =========================================================================================================
// Doc 129 "Loosen a group": the pure planner + the lane / header text (Theatre.Route.Row.LoosenSteps.*)
// =========================================================================================================

namespace TheatreRouteGroup
{
	namespace
	{
		/** "-3" / "+2.5": sign always shown, a trailing ".0" dropped (a pace is a percent; the director types whole numbers). */
		FString RloSignedPercent(double Value)
		{
			FString Text = FString::Printf(TEXT("%+.1f"), Value);
			if (Text.EndsWith(TEXT(".0")))
			{
				Text.LeftChopInline(2);
			}
			return Text;
		}

		/** Mark name -> stored non-zero delay: the take's `loose.depart_delays`, plus any marks[].depart_delay_seconds it does not list. */
		TMap<FString, double> RloDelays(const FTheatreRouteTakeView& View)
		{
			TMap<FString, double> Out;
			for (const TPair<FString, double>& Pair : View.Loose.DepartDelays)
			{
				if (!FMath::IsNearlyZero(Pair.Value))
				{
					Out.Add(Pair.Key, Pair.Value);
				}
			}
			for (const FTheatreRouteMarkView& Mark : View.Marks)
			{
				if (Mark.DepartDelaySeconds.IsSet() && !FMath::IsNearlyZero(Mark.DepartDelaySeconds.GetValue()) && !Out.Contains(Mark.Name))
				{
					Out.Add(Mark.Name, Mark.DepartDelaySeconds.GetValue());
				}
			}
			return Out;
		}

		bool RloHasValues(const FTheatreRouteTakeView& View)
		{
			return !LoosePaceChip(View.Loose).IsEmpty() || RloDelays(View).Num() > 0;
		}
	}

	const TCHAR* LexToString(ELoosenAction Action)
	{
		switch (Action)
		{
		case ELoosenAction::Loosen: return TEXT("loosen");
		case ELoosenAction::More: return TEXT("more");
		case ELoosenAction::Less: return TEXT("less");
		case ELoosenAction::Clear: return TEXT("clear");
		}
		return TEXT("loosen");
	}

	bool TryParseLoosenAction(const FString& Word, ELoosenAction& OutAction)
	{
		for (const ELoosenAction Action : { ELoosenAction::Loosen, ELoosenAction::More, ELoosenAction::Less, ELoosenAction::Clear })
		{
			if (Word.Equals(LexToString(Action), ESearchCase::IgnoreCase))
			{
				OutAction = Action;
				return true;
			}
		}
		return false;
	}

	FLoosenPlan PlanLoosen(const FLoosenInput& In, ELoosenAction Action)
	{
		FLoosenPlan Out;
		const FRowEditInput& Edit = In.Edit;
		if (!In.bGroupMode || Edit.Members.Num() < 2)
		{
			Out.RefusedReason = TEXT("Looseness not changed: select two or more characters together first.");
			return Out;
		}
		if (!Edit.Members.IsValidIndex(Edit.LeaderIndex))
		{
			Out.RefusedReason = TEXT("Looseness not changed: no leader is picked (the leader is the clock the others loosen against).");
			return Out;
		}

		// Refused as a WHOLE, one sentence naming everyone (the row builder's rule): python writes all members or none, so a member
		// that cannot be written must stop the press here, plainly, rather than mid-batch.
		TArray<FString> Problems;
		TSet<FString> SeenTakes;
		for (int32 M = 0; M < Edit.Members.Num(); ++M)
		{
			const FString Who = RgeWho(Edit, M);
			const FTheatreRouteTakeView& View = Edit.Members[M].View;
			const FString ReadError = In.ReadErrors.IsValidIndex(M) ? In.ReadErrors[M] : FString();
			if (!ReadError.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s's take could not be read (%s)"), *Who, *ReadError));
			}
			else if (!View.bValid || View.TakePath.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s has no readable Route take yet"), *Who));
			}
			else if (View.Body != TEXT("character"))
			{
				Problems.Add(FString::Printf(TEXT("%s is not a character (looseness is for characters only)"), *Who));
			}
			else if (SeenTakes.Contains(View.TakePath))
			{
				Problems.Add(FString::Printf(TEXT("%s is on a take another selected character is already on"), *Who));
			}
			else
			{
				SeenTakes.Add(View.TakePath);
			}
		}
		if (Problems.Num() > 0)
		{
			Out.RefusedReason = FString::Printf(TEXT("Looseness not changed: %s."), *FString::Join(Problems, TEXT("; ")));
			return Out;
		}

		// "more" with nothing stored on ANY member = a plain Loosen (python's own fallback: there is no step to build on, so it loosens
		// from natural). Planned as exactly that - two steps incl. the "stops" row sync - so C++ and python write the same thing.
		if (Action == ELoosenAction::More)
		{
			bool bAnyLoose = false;
			for (const FRowEditMember& Member : Edit.Members)
			{
				bAnyLoose = bAnyLoose || RloHasValues(Member.View);
			}
			if (!bAnyLoose)
			{
				Action = ELoosenAction::Loosen;
				Out.bMoreFellBackToLoosen = true;
				Out.Notes.Add(TEXT("Nothing is loosened yet, so \"more\" was done as a plain Loosen."));
			}
		}
		Out.EffectiveAction = Action;

		const FString LeaderTake = Edit.Members[Edit.LeaderIndex].View.TakePath;
		TArray<TSharedPtr<FJsonValue>> TakePaths;
		TakePaths.Add(MakeShared<FJsonValueString>(LeaderTake)); // the leader first (more / less / clear include its own values), then member order
		for (int32 M = 0; M < Edit.Members.Num(); ++M)
		{
			if (M != Edit.LeaderIndex)
			{
				TakePaths.Add(MakeShared<FJsonValueString>(Edit.Members[M].View.TakePath));
			}
		}
		{
			// NO take_path: apply_route_loosen has no such parameter (like apply_route_row_sync); SubmitSteps leaves this cmd alone.
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetArrayField(TEXT("take_paths"), TakePaths);
			Kw->SetStringField(TEXT("leader_take_path"), LeaderTake);
			Kw->SetStringField(TEXT("action"), LexToString(Action));
			Out.Steps.Add(RgeStep(TEXT("animlib.apply_route_loosen"), Kw));
		}

		if (Action == ELoosenAction::Loosen)
		{
			// A plain Loosen switches the sync to "stops" (ratified): re-apply EVERY row under it as the batch's last step, whatever the
			// shell's current choice (the caller switches the shell afterwards). Same followers-only-if-unsynced-or-already-this-leader rule
			// as every other row edit (RgeReapplyRow).
			FRowEditInput Stops = Edit;
			Stops.Policy = TheatreRouteRow::ESyncPolicy::StopsAndGoal;
			TArray<FRgeSyncRow> Rows;
			for (int32 R = 0; R < Stops.Membership.Rows.Num(); ++R)
			{
				FRgeSyncRow Row;
				if (RgeReapplyRow(Stops, R, TSet<FString>(), Row))
				{
					Rows.Add(MoveTemp(Row));
				}
			}
			const int32 Before = Out.Steps.Num();
			RgeAppendRowSync(Stops, Rows, Out.Steps);
			if (Out.Steps.Num() == Before)
			{
				Out.Notes.Add(TEXT("No row of marks to keep in step yet, so no sync was sent."));
			}
		}

		switch (Action)
		{
		case ELoosenAction::Loosen: Out.Label = TEXT("Loosen together"); break;
		case ELoosenAction::More: Out.Label = TEXT("Loosen more"); break;
		case ELoosenAction::Less: Out.Label = TEXT("Loosen less"); break;
		case ELoosenAction::Clear: Out.Label = TEXT("Clear looseness"); break;
		}
		Out.bOk = true;
		return Out;
	}

	FString LoosePaceChip(const FTheatreRouteLooseView& Loose)
	{
		if (!Loose.bSet || !Loose.PacePercent.IsSet() || FMath::IsNearlyZero(Loose.PacePercent.GetValue()))
		{
			return FString();
		}
		return FString::Printf(TEXT("pace %s %%"), *RloSignedPercent(Loose.PacePercent.GetValue()));
	}

	FString LooseStartDelayChip(const FTheatreRouteTakeView& View)
	{
		if (View.Marks.Num() < 2) // none, or a one-mark (standing) take: its lone START has no departure, a stored delay is ignored
		{
			return FString();
		}
		const TMap<FString, double> Delays = RloDelays(View);
		const double* Delay = Delays.Find(View.Marks[0].Name);
		return Delay ? FString::Printf(TEXT("leaves %+.2f s"), *Delay) : FString();
	}

	TArray<FString> LooseDelayParts(const FTheatreRouteTakeView& View)
	{
		TArray<FString> Parts;
		const TMap<FString, double> Delays = RloDelays(View);
		const FString StartName = View.Marks.Num() > 0 ? View.Marks[0].Name : FString();
		const double* Start = (StartName.IsEmpty() || View.Marks.Num() < 2) ? nullptr : Delays.Find(StartName);
		if (Start)
		{
			Parts.Add(FString::Printf(TEXT("leaves %+.2f s"), *Start));
		}
		TArray<FString> Names;
		for (const TPair<FString, double>& Pair : Delays)
		{
			if (Pair.Key != StartName)
			{
				Names.Add(Pair.Key);
			}
		}
		Names.Sort();
		for (const FString& Name : Names)
		{
			Parts.Add(FString::Printf(TEXT("leaves %+.2f s at %s"), Delays[Name], *Name));
		}
		return Parts;
	}

	FString LooseSummaryLine(const TArray<FRowEditMember>& Members, int32 LeaderIndex)
	{
		const FRowEditMember* Leader = Members.IsValidIndex(LeaderIndex) ? &Members[LeaderIndex] : nullptr;
		const FString LeaderName = Leader ? Leader->DisplayName : FString(TEXT("?"));
		if (Leader && RloHasValues(Leader->View))
		{
			TArray<FString> Parts = LooseDelayParts(Leader->View);
			const FString Pace = LoosePaceChip(Leader->View.Loose);
			if (!Pace.IsEmpty())
			{
				Parts.Add(Pace);
			}
			return FString::Printf(TEXT("%s leads and is loosened (%s): the group moves with it."), *LeaderName, *FString::Join(Parts, TEXT(", ")));
		}
		int32 NumLoose = 0;
		for (int32 M = 0; M < Members.Num(); ++M)
		{
			NumLoose += (M != LeaderIndex && RloHasValues(Members[M].View)) ? 1 : 0;
		}
		return FString::Printf(TEXT("Loose: %d of %d - leader %s is the clock"), NumLoose, Members.Num(), *LeaderName);
	}

	FString LooseDumpText(const FTheatreRouteTakeView& View)
	{
		TArray<FString> Parts;
		const FString Pace = LoosePaceChip(View.Loose);
		if (!Pace.IsEmpty())
		{
			Parts.Add(Pace);
		}
		Parts.Append(LooseDelayParts(View));
		FString Text = Parts.Num() > 0 ? FString::Join(Parts, TEXT(", ")) : FString(TEXT("none"));
		if (View.Loose.bSet && View.Loose.CapSeconds > 0.0)
		{
			Text += FString::Printf(TEXT(", cap %.2f s"), View.Loose.CapSeconds);
		}
		return FString::Printf(TEXT("loose: %s"), *Text);
	}
}

// =========================================================================================================
// Service helpers (Rgs-prefixed: the Blocking .cpp files share unity blobs)
// =========================================================================================================

namespace
{
	/** TWO-WAY DEFAULT (MY call, doc 94 15.5 "each slot is dropped with the same stage-ground trace as PlaceMarkAt"): a row slot's ground
	 *  probe starts this far above the CLICK, not PlaceMarkAt's 10 cm above the clicked surface - a slot 1 m beside the click is not on
	 *  the clicked surface, and a trace starting inside a box beside it would fall through to the floor under the box. 200 cm covers a
	 *  mantle-height top (<= 150 cm) with room; a slot under an overhang lower than this lands ON the overhang. The preview disc shows
	 *  where every slot lands (amber = on top of something) before the click, so a wrong landing is visible, never silent. */
	constexpr double GRowSlotProbeUpCm = 200.0;

	FString RgsLastSegment(const FString& Path)
	{
		int32 Slash = INDEX_NONE;
		return Path.FindLastChar(TEXT('/'), Slash) ? Path.Mid(Slash + 1) : Path;
	}

	FString RgsStr(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		FString Out;
		if (Obj.IsValid())
		{
			Obj->TryGetStringField(Field, Out);
		}
		return Out;
	}

	TSharedPtr<FJsonObject> RgsAsObject(const TSharedPtr<FJsonValue>& Value)
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		return (Value.IsValid() && Value->TryGetObject(Obj) && Obj) ? *Obj : nullptr;
	}

	/** The last non-empty line of a CallPython error, minus a leading exception-class name (the edit service's RteExtractRefusal rule). */
	FString RgsExtractRefusal(const FString& PyError)
	{
		TArray<FString> LinesOut;
		PyError.ParseIntoArrayLines(LinesOut, /*bCullEmpty*/ true);
		FString Line = LinesOut.Num() > 0 ? LinesOut.Last() : PyError;
		Line.TrimStartAndEndInline();
		for (const TCHAR* Marker : { TEXT("Error: "), TEXT("Exception: "), TEXT("Refused: ") })
		{
			const int32 At = Line.Find(Marker, ESearchCase::CaseSensitive);
			if (At != INDEX_NONE && At < 80)
			{
				Line = Line.Mid(At + FCString::Strlen(Marker));
				break;
			}
		}
		return Line.IsEmpty() ? PyError : Line;
	}

	void RgsPostNotification(const FText& Message, bool bFailure, float DurationSeconds = 8.f)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = DurationSeconds;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bFailure ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
		}
	}

	UTheatreShots* RgsCurrentShot()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return Timeline ? Timeline->GetCurrentShot() : nullptr;
	}

	/** The viewport camera's right vector (Theatre shell only); zero when there is no shell view. */
	FVector RgsCameraRight()
	{
		FVector Location;
		FRotator Rotation;
		if (ITheatreViewportService* Viewport = GetTheatreViewportService())
		{
			if (Viewport->GetViewTransform(Location, Rotation))
			{
				return FRotationMatrix(Rotation).GetScaledAxis(EAxis::Y);
			}
		}
		return FVector::ZeroVector;
	}

	/**
	 * "+ Row" click-to-place: the route edit service's FRteMarkPlacementInput with the group service in its place (left button only, over
	 * the 3D view only, the shared deprojection, Esc consumed) plus the cursor for the dotted preview. Registered with
	 * UTheatreInputSubsystem, so it runs BEFORE Slate routing: a click on the tray never builds a row.
	 */
	class FRgsRowPlacementInput : public IInputProcessor
	{
	public:
		explicit FRgsRowPlacementInput(UTheatreRouteGroupService* InService)
			: Service(InService)
		{
		}

		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual const TCHAR* GetDebugName() const override { return TEXT("FRgsRowPlacementInput"); }

		virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			if (UTheatreRouteGroupService* S = Service.Get(); S && S->IsRowPlacementArmed())
			{
				S->NoteCursor(MouseEvent.GetScreenSpacePosition()); // resolved on the next tick, once per frame
			}
			return false; // never consumed: the camera still orbits / pans
		}

		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			UTheatreRouteGroupService* S = Service.Get();
			if (!S || !S->IsRowPlacementArmed() || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return false;
			}
			if (!TheatreViewportClick::IsCursorOverViewport(MouseEvent.GetScreenSpacePosition()))
			{
				return false;
			}
			FVector WorldHit;
			if (!TheatreViewportClick::ResolveWorldLocation(MouseEvent.GetScreenSpacePosition(), WorldHit))
			{
				return false;
			}
			S->BuildRowAt(WorldHit);
			return true;
		}

		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			UTheatreRouteGroupService* S = Service.Get();
			if (!S || !S->IsRowPlacementArmed() || InKeyEvent.GetKey() != EKeys::Escape || IsTextEntryFocused(SlateApp))
			{
				return false;
			}
			// Consumed: this Esc stops + Row and must not also reach the Blocking mode's Esc (which would leave choreoGRAPH).
			S->SetRowPlacementArmed(false);
			return true;
		}

	private:
		static bool IsTextEntryFocused(FSlateApplication& SlateApp)
		{
			const TSharedPtr<SWidget> Focused = SlateApp.GetKeyboardFocusedWidget();
			if (!Focused.IsValid())
			{
				return false;
			}
			static const FName EditableText(TEXT("SEditableText"));
			static const FName MultiLineEditableText(TEXT("SMultiLineEditableText"));
			static const FName EditableTextBox(TEXT("SEditableTextBox"));
			static const FName MultiLineEditableTextBox(TEXT("SMultiLineEditableTextBox"));
			const FName Type = Focused->GetType();
			return Type == EditableText || Type == MultiLineEditableText || Type == EditableTextBox || Type == MultiLineEditableTextBox;
		}

		TWeakObjectPtr<UTheatreRouteGroupService> Service;
	};

	// ---- console: exercise + Row without the Cast view (slice 5) ----

	FAutoConsoleCommand GRouteRowArmCmd(
		TEXT("Theatre.Route.Row.Arm"),
		TEXT("Arm (1, default) / disarm (0) choreoGRAPH's + Row: with two or more characters selected together (Theatre.Blocking.Group.Set), ")
		TEXT("a dotted row follows the cursor and each viewport click adds one side-by-side row of marks (one undo step). Esc stops."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get())
			{
				Service->SetRowPlacementArmed(Args.Num() == 0 || Args[0] != TEXT("0"));
				UE_LOG(LogTheatreRouteGroup, Display, TEXT("+ Row %s"), Service->IsRowPlacementArmed() ? TEXT("ARMED") : TEXT("disarmed (needs two or more characters selected together)"));
			}
		}));

	FAutoConsoleCommand GRouteRowBuildAtCmd(
		TEXT("Theatre.Route.Row.BuildAt"),
		TEXT("Build one side-by-side row centred on a world point, exactly as a + Row click there would. Usage: Theatre.Route.Row.BuildAt <x> <y> <z> (UE cm)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get();
			if (!Service || Args.Num() < 3 || !Args[0].IsNumeric() || !Args[1].IsNumeric() || !Args[2].IsNumeric())
			{
				UE_LOG(LogTheatreRouteGroup, Warning, TEXT("usage: Theatre.Route.Row.BuildAt <x> <y> <z>  (UE world cm)"));
				return;
			}
			Service->BuildRowAt(FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2])));
		}));

	FAutoConsoleCommand GRouteRowDumpCmd(
		TEXT("Theatre.Route.Row.Dump"),
		TEXT("Log the characters selected together: leader, sync choice, spacing, each one's take, last mark and next mark name, then every ROW ")
		TEXT("(its index - what the other Theatre.Route.Row.* commands take - and each member's mark in it); then re-read them."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>&)
		{
			UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get();
			if (!Service)
			{
				return;
			}
			const FTheatreRouteGroupSelection& Sel = Service->GetSelection();
			UE_LOG(LogTheatreRouteGroup, Display, TEXT("together: %d selected, leader %s, sync %s, spacing %.0f cm, + Row %s, last refusal: %s, last note: %s"),
				Sel.Members.Num(), *Sel.Leader, TheatreRouteRow::LexToString(Sel.Policy), Sel.SpacingCm,
				Service->IsRowPlacementArmed() ? TEXT("armed") : TEXT("off"), Service->GetLastRefusal().IsEmpty() ? TEXT("none") : *Service->GetLastRefusal(),
				Service->GetLastNote().IsEmpty() ? TEXT("none") : *Service->GetLastNote());
			// Rows (doc 94 15.4): the index every row command takes, then per member its mark (name, kind, sync) or "-" (no mark in the row).
			const TArray<FTheatreRouteGroupMember>& RowMembers = Service->GetMembers();
			const TheatreRouteRow::FRowMembership& Membership = Service->GetMembership();
			UE_LOG(LogTheatreRouteGroup, Display, TEXT("  rows: %d%s%s%s"), Membership.Rows.Num(),
				Membership.bFullRowsCrossed ? TEXT(" (full rows CROSSED: no pass-through rows derived)") : TEXT(""),
				Membership.Mismatches.Num() > 0 ? *FString::Printf(TEXT(", %d ragged pass-through interval(s)"), Membership.Mismatches.Num()) : TEXT(""),
				Membership.AmbiguousMarks.Num() > 0 ? *FString::Printf(TEXT(", %d ambiguous linked mark(s)"), Membership.AmbiguousMarks.Num()) : TEXT(""));
			for (int32 R = 0; R < Membership.Rows.Num(); ++R)
			{
				const TheatreRouteRow::FRow& Row = Membership.Rows[R];
				FString Cells;
				for (int32 M = 0; M < RowMembers.Num(); ++M)
				{
					const int32 I = Row.MarkIndexByMember.IsValidIndex(M) ? Row.MarkIndexByMember[M] : INDEX_NONE;
					const FTheatreRouteMarkView* Mark = (I != INDEX_NONE && RowMembers[M].View.Marks.IsValidIndex(I)) ? &RowMembers[M].View.Marks[I] : nullptr;
					Cells += FString::Printf(TEXT("%s%s %s"), Cells.IsEmpty() ? TEXT("") : TEXT(" | "), *RowMembers[M].DisplayName,
						Mark ? *FString::Printf(TEXT("%s %s%s"), *Mark->Name, *Mark->Kind, Mark->Sync.bSet ? *FString::Printf(TEXT(" (with %s %s %+.2f s)"),
							*Mark->Sync.LeaderCharacter, *Mark->Sync.LeaderMark, Mark->Sync.OffsetSeconds) : TEXT("")) : TEXT("-"));
				}
				UE_LOG(LogTheatreRouteGroup, Display, TEXT("  row %d (%s): %s"), R, Row.Source == TheatreRouteRow::ERowSource::Synced ? TEXT("synced") : TEXT("pass-through"), *Cells);
			}
			for (const TheatreRouteRow::FOrdinalMismatch& Mismatch : Membership.Mismatches)
			{
				FString Counts;
				for (int32 M = 0; M < RowMembers.Num() && M < Mismatch.UnsyncedCountByMember.Num(); ++M)
				{
					Counts += FString::Printf(TEXT("%s%s %d"), Counts.IsEmpty() ? TEXT("") : TEXT(", "), *RowMembers[M].DisplayName, Mismatch.UnsyncedCountByMember[M]);
				}
				UE_LOG(LogTheatreRouteGroup, Display, TEXT("  ragged after full row #%d: unsynced counts %s (no rows there; those marks drag alone)"), Mismatch.IntervalIndex, *Counts);
			}
			for (const FTheatreRouteGroupMember& M : Service->GetMembers())
			{
				const FTheatreRouteMarkView* Last = M.View.Marks.Num() > 0 ? &M.View.Marks.Last() : nullptr;
				UE_LOG(LogTheatreRouteGroup, Display, TEXT("  %s: take %s, %s, %d mark(s), last %s%s, next %s"),
					*M.DisplayName, M.TakePath.IsEmpty() ? TEXT("(none)") : *M.TakePath,
					!M.ReadError.IsEmpty() ? *FString::Printf(TEXT("UNREADABLE (%s)"), *M.ReadError) : (M.View.bValid ? *M.View.Body : TEXT("not read")),
					M.View.Marks.Num(), Last ? *Last->Name : TEXT("-"),
					(Last && Last->Sync.bSet) ? *FString::Printf(TEXT(" (arrives with %s %s, %+.2f s)"), *Last->Sync.LeaderCharacter, *Last->Sync.LeaderMark, Last->Sync.OffsetSeconds) : TEXT(""),
					*TheatreRouteGroup::PredictMarkName(M.View.NextSerial));
				// Doc 129: each member's stored looseness (pace, depart delays, the cap).
				UE_LOG(LogTheatreRouteGroup, Display, TEXT("  %s: %s"), *M.DisplayName, *TheatreRouteGroup::LooseDumpText(M.View));
			}
			Service->RequestReadAll();
		}));

	// ---- console: the row edits (slices 6-8) without the Cast view; the same calls the Cast view makes. Row = Theatre.Route.Row.Dump's index. ----

	bool RgsParseRow(const TArray<FString>& Args, int32 MinArgs, const TCHAR* Usage, UTheatreRouteGroupService*& OutService, int32& OutRow)
	{
		OutService = UTheatreRouteGroupService::Get();
		if (!OutService || Args.Num() < MinArgs || !Args[0].IsNumeric())
		{
			UE_LOG(LogTheatreRouteGroup, Warning, TEXT("usage: %s  (row = the index Theatre.Route.Row.Dump prints)"), Usage);
			return false;
		}
		OutRow = FCString::Atoi(*Args[0]);
		return true;
	}

	FAutoConsoleCommand GRouteRowDeleteCmd(
		TEXT("Theatre.Route.Row.Delete"),
		TEXT("Delete one row of the characters selected together (each one's mark in it, one undo step). Usage: Theatre.Route.Row.Delete <row>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			if (RgsParseRow(Args, 1, TEXT("Theatre.Route.Row.Delete <row>"), Service, Row))
			{
				Service->DeleteRow(Row);
			}
		}));

	FAutoConsoleCommand GRouteRowReLayCmd(
		TEXT("Theatre.Route.Row.ReLay"),
		TEXT("Re-space one row across the current travel direction at the selection's spacing (one undo step). Usage: Theatre.Route.Row.ReLay <row>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			if (RgsParseRow(Args, 1, TEXT("Theatre.Route.Row.ReLay <row>"), Service, Row))
			{
				Service->ReLayRow(Row);
			}
		}));

	FAutoConsoleCommand GRouteRowGaitCmd(
		TEXT("Theatre.Route.Row.Gait"),
		TEXT("The gait into every member's mark of one row. Usage: Theatre.Route.Row.Gait <row> <auto|walk|run|sprint>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			if (RgsParseRow(Args, 2, TEXT("Theatre.Route.Row.Gait <row> <auto|walk|run|sprint>"), Service, Row))
			{
				Service->SetRowGait(Row, Args[1].ToLower());
			}
		}));

	FAutoConsoleCommand GRouteRowTravelCmd(
		TEXT("Theatre.Route.Row.Travel"),
		TEXT("The travel time of the LEADER's leg into one row (followers keep pace through Arrive with). Usage: Theatre.Route.Row.Travel <row> <seconds|clear>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			const TCHAR* Usage = TEXT("Theatre.Route.Row.Travel <row> <seconds|clear>");
			if (!RgsParseRow(Args, 2, Usage, Service, Row))
			{
				return;
			}
			if (Args[1].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
			{
				Service->SetRowTravelSeconds(Row, TOptional<double>());
			}
			else if (Args[1].IsNumeric())
			{
				Service->SetRowTravelSeconds(Row, FCString::Atod(*Args[1]));
			}
			else
			{
				UE_LOG(LogTheatreRouteGroup, Warning, TEXT("usage: %s"), Usage);
			}
		}));

	FAutoConsoleCommand GRouteRowBeatCmd(
		TEXT("Theatre.Route.Row.Beat"),
		TEXT("Add the same beat to every member's mark of one row (dur 0 = the clip's natural length; 'elastic' = elastic on the followers). ")
		TEXT("Usage: Theatre.Route.Row.Beat <row> <kind> <dur> [elastic]"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			const TCHAR* Usage = TEXT("Theatre.Route.Row.Beat <row> <kind> <dur> [elastic]");
			if (!RgsParseRow(Args, 3, Usage, Service, Row) || !Args[2].IsNumeric())
			{
				if (Service && Args.Num() >= 3)
				{
					UE_LOG(LogTheatreRouteGroup, Warning, TEXT("usage: %s"), Usage);
				}
				return;
			}
			const bool bElastic = Args.Num() >= 4 && (Args[3].Equals(TEXT("elastic"), ESearchCase::IgnoreCase) || Args[3] == TEXT("1"));
			Service->AddRowBeat(Row, Args[1], FCString::Atod(*Args[2]), bElastic);
		}));

	FAutoConsoleCommand GRouteRowVaultCmd(
		TEXT("Theatre.Route.Row.Vault"),
		TEXT("Accept the vault suggested on the legs into one row, for every member whose line crosses the obstacle (one undo step; the rest are listed). ")
		TEXT("Runs each member's path prediction first (a few seconds). Usage: Theatre.Route.Row.Vault <row>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			if (RgsParseRow(Args, 1, TEXT("Theatre.Route.Row.Vault <row>"), Service, Row))
			{
				Service->AcceptRowVault(Row);
			}
		}));

	FAutoConsoleCommand GRouteRowMoveCmd(
		TEXT("Theatre.Route.Row.Move"),
		TEXT("Move one row by (dx, dy) cm, each mark re-dropped to the ground - the same commit as dragging its leader's handle. Usage: Theatre.Route.Row.Move <row> <dx> <dy>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = nullptr;
			int32 Row = INDEX_NONE;
			const TCHAR* Usage = TEXT("Theatre.Route.Row.Move <row> <dx> <dy>");
			if (!RgsParseRow(Args, 3, Usage, Service, Row) || !Args[1].IsNumeric() || !Args[2].IsNumeric())
			{
				if (Service && Args.Num() >= 3)
				{
					UE_LOG(LogTheatreRouteGroup, Warning, TEXT("usage: %s"), Usage);
				}
				return;
			}
			Service->MoveRow(Row, FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
		}));

	FAutoConsoleCommand GRouteRowPreviewCmd(
		TEXT("Theatre.Route.Row.Preview"),
		TEXT("Re-run the path prediction of every character selected together (leaders first, after the debounce), whatever changed; the Cast view's ")
		TEXT("cells show the predicted arrive and late / early. One log line per round with the timings."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>&)
		{
			if (UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get())
			{
				Service->RequestPreviewAll();
			}
		}));

	// ---- doc 98 G1: the graph's whole-cast reads ----
	FAutoConsoleCommand GRouteObserveSetCmd(
		TEXT("Theatre.Route.Observe.Set"),
		TEXT("Read + preview these prims like characters selected together, without selecting them (the graph view's whole-cast reads). ")
		TEXT("Usage: Theatre.Route.Observe.Set <prim> [<prim> ...]"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get())
			{
				Service->SetObserved(Args);
			}
		}));

	FAutoConsoleCommand GRouteObserveClearCmd(
		TEXT("Theatre.Route.Observe.Clear"),
		TEXT("Stop observing (the selection's reads are kept)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>&)
		{
			if (UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get())
			{
				Service->SetObserved({});
			}
		}));

	FAutoConsoleCommand GRouteObserveDumpCmd(
		TEXT("Theatre.Route.Observe.Dump"),
		TEXT("Log every read (observed and selected): its take, read error, preview state, and each mark's kind and predicted arrive."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>&)
		{
			UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get();
			if (!Service)
			{
				return;
			}
			TArray<FString> Prims = Service->GetObservedPrims();
			for (const FTheatreRouteGroupMember& M : Service->GetMembers())
			{
				Prims.AddUnique(M.PrimPath);
			}
			UE_LOG(LogTheatreRouteGroup, Display, TEXT("graph: %d observed, %d selected, active %s"), Service->GetObservedPrims().Num(),
				Service->GetMembers().Num(), Service->IsActive() ? TEXT("yes") : TEXT("no"));
			for (const FString& Prim : Prims)
			{
				const FTheatreRouteGroupMember* M = Service->FindRead(Prim);
				if (!M)
				{
					UE_LOG(LogTheatreRouteGroup, Display, TEXT("  %s: NO READ ENTRY"), *RgsLastSegment(Prim));
					continue;
				}
				const bool bSelected = Service->GetMembers().ContainsByPredicate([&Prim](const FTheatreRouteGroupMember& X) { return X.PrimPath == Prim; });
				FString Marks;
				for (const FTheatreRouteMarkView& Mark : M->View.Marks)
				{
					Marks += FString::Printf(TEXT(" %s(%s %s)"), *Mark.Name, *Mark.Kind,
						Mark.ArriveSeconds.IsSet() ? *FString::Printf(TEXT("%.2fs"), Mark.ArriveSeconds.GetValue()) : TEXT("-"));
				}
				UE_LOG(LogTheatreRouteGroup, Display, TEXT("  %s [%s] take %s body %s read %s preview %s%s:%s"), *M->DisplayName,
					bSelected ? TEXT("selected") : TEXT("observed"), M->TakePath.IsEmpty() ? TEXT("(none)") : *M->TakePath, *M->View.Body,
					M->View.bValid ? TEXT("ok") : (M->ReadError.IsEmpty() ? TEXT("pending") : *M->ReadError),
					M->bPreviewPending ? TEXT("pending") : (M->View.bHasPreview ? (M->View.bPreviewOk ? TEXT("ok") : TEXT("failed")) : TEXT("none")),
					M->View.PreviewMessage.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *M->View.PreviewMessage), *Marks);
			}
		}));

	FAutoConsoleCommand GRouteRowLeaderChangeCmd(
		TEXT("Theatre.Route.Row.Leader.Change"),
		TEXT("Re-point every link among the characters selected together to a new leader (exact offsets; refused for a chain / mixed leaders). Writes only: ")
		TEXT("follow it with Theatre.Blocking.Group.Leader <name> so the tray leads with it too. Usage: Theatre.Route.Row.Leader.Change <prim-or-name>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteGroupService* Service = UTheatreRouteGroupService::Get();
			if (!Service || Args.Num() < 1)
			{
				UE_LOG(LogTheatreRouteGroup, Warning, TEXT("usage: Theatre.Route.Row.Leader.Change <prim-or-name>"));
				return;
			}
			const FTheatreRouteGroupMember* Member = Service->GetMembers().FindByPredicate([&Args](const FTheatreRouteGroupMember& M)
			{
				return M.PrimPath == Args[0] || M.DisplayName.Equals(Args[0], ESearchCase::IgnoreCase);
			});
			if (!Member)
			{
				UE_LOG(LogTheatreRouteGroup, Warning, TEXT("together: %s is not one of the characters selected together"), *Args[0]);
				return;
			}
			FString WhyNot;
			if (!Service->CanChangeLeader(Member->PrimPath, WhyNot))
			{
				UE_LOG(LogTheatreRouteGroup, Warning, TEXT("together: leader not changed: %s"), *WhyNot);
				return;
			}
			Service->ChangeLeader(Member->PrimPath);
			UE_LOG(LogTheatreRouteGroup, Display, TEXT("together: re-pointing the links to %s (submitted; a refusal shows in Theatre.Route.Row.Dump) - then run Theatre.Blocking.Group.Leader %s"), *Member->DisplayName, *Member->DisplayName);
		}));
}

// =========================================================================================================
// Service
// =========================================================================================================

UTheatreRouteGroupService* UTheatreRouteGroupService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreRouteGroupService>() : nullptr;
}

void UTheatreRouteGroupService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// SetGroup suppresses / restores the edit service's handles (seam S-C): make sure it exists first.
	Collection.InitializeDependency<UTheatreRouteEditService>();
}

void UTheatreRouteGroupService::Deinitialize()
{
	SetRowPlacementArmed(false);
	PlacementInput.Reset();
	DestroyHandles();
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	BindShot(nullptr);
	if (AActor* Holder = LineHolder.Get())
	{
		Holder->Destroy();
	}
	OnChanged.Clear();
	Super::Deinitialize();
}

bool UTheatreRouteGroupService::ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const
{
	OutShot = RgsCurrentShot();
	FString Error;
	return OutShot && TheatreGenAnim::GetDispatchContext(OutShot, OutStagePath, OutShotId, Error);
}

void UTheatreRouteGroupService::SetRefusal(const FString& Message)
{
	LastRefusal = Message;
	bDirty = true;
}

// ---- selection ----------------------------------------------------------------------------------------------

void UTheatreRouteGroupService::SetGroup(const FTheatreRouteGroupSelection& NewSelection)
{
	if (NewSelection == Selection)
	{
		return;
	}
	if (NewSelection.Members != Selection.Members || NewSelection.Leader != Selection.Leader)
	{
		LastRowRight.Reset(); // a different set of characters: the last row's axis is not theirs
	}
	if (NewSelection.Members != Selection.Members)
	{
		RaggedNotesShown.Reset(); // "the tray says once" - once per selection
	}
	LastNote.Reset();
	Selection = NewSelection;

	// Members follow the selection's order; an entry already read (selected or observed) is kept by prim, so a leader / spacing / selection
	// change re-reads nothing.
	RebalanceReads();
	LastRefusal.Reset();
	bCursorMoved = true; // the preview re-plans with the new spacing / leader / members
	bDirty = true;
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: %d selected (%s), leader %s, sync %s, spacing %.0f cm"), Selection.Members.Num(),
		*FString::JoinBy(Selection.Members, TEXT(", "), [](const FString& P) { return RgsLastSegment(P); }), *RgsLastSegment(Selection.Leader),
		TheatreRouteRow::LexToString(Selection.Policy), Selection.SpacingCm);
	ApplyGroupMode();
}

void UTheatreRouteGroupService::ClearGroup()
{
	SetGroup(FTheatreRouteGroupSelection());
	LastRefusal.Reset();
}

void UTheatreRouteGroupService::SetObserved(const TArray<FString>& Prims)
{
	if (Prims == ObservedPrims)
	{
		return;
	}
	ObservedPrims = Prims;
	RebalanceReads();
	bDirty = true;
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("graph: observing %d (%s)"), ObservedPrims.Num(),
		*FString::JoinBy(ObservedPrims, TEXT(", "), [](const FString& P) { return RgsLastSegment(P); }));
	ApplyGroupMode();
}

const FTheatreRouteGroupMember* UTheatreRouteGroupService::FindRead(const FString& Prim) const
{
	auto Match = [&Prim](const FTheatreRouteGroupMember& M) { return M.PrimPath == Prim; };
	if (const FTheatreRouteGroupMember* M = Members.FindByPredicate(Match))
	{
		return M;
	}
	return Observed.FindByPredicate(Match);
}

FTheatreRouteGroupMember* UTheatreRouteGroupService::FindReadMutable(const FString& Prim)
{
	return const_cast<FTheatreRouteGroupMember*>(FindRead(Prim));
}

void UTheatreRouteGroupService::ForEachRead(TFunctionRef<void(FTheatreRouteGroupMember&)> Fn)
{
	for (FTheatreRouteGroupMember& M : Members)
	{
		Fn(M);
	}
	for (FTheatreRouteGroupMember& M : Observed)
	{
		Fn(M);
	}
}

TArray<FString> UTheatreRouteGroupService::ReadPrims() const
{
	TArray<FString> Out;
	for (const FString& Prim : ObservedPrims)
	{
		if (FindRead(Prim))
		{
			Out.AddUnique(Prim);
		}
	}
	for (const FTheatreRouteGroupMember& M : Members)
	{
		Out.AddUnique(M.PrimPath);
	}
	return Out;
}

void UTheatreRouteGroupService::RebalanceReads()
{
	TMap<FString, FTheatreRouteGroupMember> Pool;
	for (FTheatreRouteGroupMember& M : Members)
	{
		Pool.Add(M.PrimPath, MoveTemp(M));
	}
	for (FTheatreRouteGroupMember& M : Observed)
	{
		if (!Pool.Contains(M.PrimPath))
		{
			Pool.Add(M.PrimPath, MoveTemp(M));
		}
	}
	auto Take = [&Pool](const FString& Prim)
	{
		FTheatreRouteGroupMember Out;
		if (FTheatreRouteGroupMember* Old = Pool.Find(Prim))
		{
			Out = MoveTemp(*Old);
			Pool.Remove(Prim);
		}
		else
		{
			Out.PrimPath = Prim;
			Out.DisplayName = RgsLastSegment(Prim);
		}
		return Out;
	};

	Members.Reset();
	Observed.Reset();
	if (IsGroupMode())
	{
		for (const FString& Prim : Selection.Members)
		{
			if (!Members.ContainsByPredicate([&Prim](const FTheatreRouteGroupMember& M) { return M.PrimPath == Prim; }))
			{
				Members.Add(Take(Prim));
			}
		}
	}
	for (const FString& Prim : ObservedPrims)
	{
		if (!FindRead(Prim))
		{
			Observed.Add(Take(Prim));
		}
	}
	for (auto It = ReadQueue.CreateIterator(); It; ++It)
	{
		if (!FindRead(*It))
		{
			It.RemoveCurrent();
		}
	}
	PreviewQueue.RemoveAll([this](const FString& Prim) { return !FindRead(Prim); });
}

void UTheatreRouteGroupService::ApplyGroupMode()
{
	const bool bGroup = IsGroupMode();
	// Seam S-C (doc 94 15.9 R2): one handle owner at a time. Slice 6: in group mode THIS service owns the handles of every selected member
	// (SyncHandles, after each read) and the edit service draws none - literally none, also for a focused character outside the group (one
	// owner, no double commit); deselecting down to one character gives the edit service its handles back.
	if (UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get())
	{
		Edit->SetHandlesSuppressed(bGroup, Selection.Members); // only the members' handles move here; any other take keeps its own (2026-11-24)
	}
	if (!bGroup)
	{
		SetRowPlacementArmed(false);
		ClearPreview();
		DestroyHandles();
		Membership = TheatreRouteRow::FRowMembership();
		bSnapHandlesOnRead = false;
		Members.Reset();
		bAwaitingWrite = false;
		if (!IsActive())
		{
			Observed.Reset();
			ReadQueue.Reset();
			FinishPreviewRound(/*bSuperseded*/ true);
			bPreviewDue = false;
			PreviewQueue.Reset();
			PreviewForced.Reset();
			BindShot(nullptr);
			if (TickHandle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
				TickHandle.Reset();
			}
			bDirty = false;
			OnChanged.Broadcast();
			return;
		}
		// Doc 98 G1: still observing - the group tools are gone, the reads and previews go on.
		bDirty = true;
	}
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreRouteGroupService::TickWork), 0.f);
	}
	if (!BoundShot.IsValid())
	{
		BindShot(RgsCurrentShot());
	}
	RefreshMemberTakes();
	RecomputeMembership();
	SyncHandles(false); // members kept from the previous selection keep their handles; dropped ones lose theirs
	SchedulePreviews(); // a member added (or a new leader) is predicted; members already previewed keep theirs while their key holds
}

void UTheatreRouteGroupService::BindShot(UTheatreShots* Shot)
{
	if (UTheatreShots* Old = BoundShot.Get())
	{
		Old->OnRouteTakesChanged.Remove(RouteTakesChangedHandle);
	}
	RouteTakesChangedHandle.Reset();
	BoundShot = Shot;
	if (Shot)
	{
		TWeakObjectPtr<UTheatreRouteGroupService> WeakThis(this);
		RouteTakesChangedHandle = Shot->OnRouteTakesChanged.AddLambda([WeakThis]()
		{
			if (UTheatreRouteGroupService* Self = WeakThis.Get())
			{
				Self->HandleProjectionChanged();
			}
		});
	}
}

void UTheatreRouteGroupService::HandleProjectionChanged()
{
	// Any refresh of the shot's Route projection: ours (SubmitSteps), an undo / redo (the restore refreshes it), the agent, the console.
	RefreshMemberTakes();
	// A leader's edit / recording / activation moves a follower's prediction without moving the follower's own hash (no re-read).
	SchedulePreviews();
}

void UTheatreRouteGroupService::RefreshMemberTakes()
{
	UTheatreShots* Shot = BoundShot.Get();
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Shot || !Edit || !IsActive())
	{
		return;
	}
	bool bTakeChanged = false;
	ON_SCOPE_EXIT
	{
		if (bTakeChanged)
		{
			RecomputeMembership(); // a forgotten read has no marks in any row
			SyncHandles(false);
		}
	};
	ForEachRead([this, Shot, Edit, &bTakeChanged](FTheatreRouteGroupMember& M)
	{
		const FString Take = Edit->GetChosenTakeForPrim(Shot, M.PrimPath);
		if (Take != M.TakePath)
		{
			M.TakePath = Take;
			M.View = FTheatreRouteTakeView();
			M.ReadError.Reset();
			M.ReadInputHash.Reset();
			M.PreviewKey.Reset();
			M.PreviewSignature.Reset();
			M.bPreviewPending = false;
			bDirty = true;
			bTakeChanged = true;
			if (!Take.IsEmpty())
			{
				ReadQueue.Add(M.PrimPath);
			}
			return;
		}
		if (Take.IsEmpty())
		{
			return;
		}
		const UTheatreRouteTake* Projected = TheatreRoute::FindTakeByPath(Shot, Take);
		const FString Hash = Projected ? Projected->GetInputHash() : FString();
		// Never read yet, or its input hash moved since (an edit / undo / redo of it). A failed read is NOT retried on an unchanged hash.
		if ((!M.View.bValid && M.ReadError.IsEmpty()) || Hash != M.ReadInputHash)
		{
			ReadQueue.Add(M.PrimPath);
		}
	});
}

void UTheatreRouteGroupService::RequestReadAll()
{
	ForEachRead([this](FTheatreRouteGroupMember& M)
	{
		if (!M.TakePath.IsEmpty())
		{
			ReadQueue.Add(M.PrimPath);
		}
	});
}

void UTheatreRouteGroupService::ReadQueuedNow()
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (!ResolveContext(Shot, StagePath, ShotId) || Shot != BoundShot.Get())
	{
		return; // the tick rebinds on a shot change and re-queues
	}
	TSet<FString> Queue = MoveTemp(ReadQueue);
	ReadQueue.Reset();
	ForEachRead([&Queue, Shot, &StagePath, &ShotId](FTheatreRouteGroupMember& M)
	{
		if (!Queue.Contains(M.PrimPath) || M.TakePath.IsEmpty())
		{
			return;
		}
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), M.TakePath);
		TheatreRouteSit::AddProbedKwarg(*Kwargs, StagePath, ShotId); // sitOn S1: the projection's seat heights (nothing without sits)

		check(GUndo == nullptr && !GIsTransacting);
		const double T0 = FPlatformTime::Seconds();
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError);
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;

		// The hash the read answers to: taken AFTER the read (nothing writes in between on the game thread).
		const UTheatreRouteTake* Projected = TheatreRoute::FindTakeByPath(Shot, M.TakePath);
		M.ReadInputHash = Projected ? Projected->GetInputHash() : FString();

		FTheatreRouteTakeView View;
		if (!bOk || !UTheatreRouteEditService::ParseTakeView(RgsAsObject(Result), View))
		{
			M.View = FTheatreRouteTakeView();
			M.PreviewKey.Reset();
			M.PreviewSignature.Reset();
			M.ReadError = bOk ? FString(TEXT("the take did not read back")) : RgsExtractRefusal(PyError);
			UE_LOG(LogTheatreRouteGroup, Warning, TEXT("together: cannot read %s's take %s: %s"), *M.DisplayName, *M.TakePath, *M.ReadError);
		}
		else
		{
			// The last prediction stays on the fresh read, by mark name, marked stale - SchedulePreviews below either confirms it (same
			// key) or marks the member "predicting..." until its re-solve lands.
			UTheatreRouteEditService::CarrySolvePreview(M.View, View);
			M.View = MoveTemp(View);
			M.ReadError.Reset();
			UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: read %s's take %s: %d mark(s), next %s (%.0f ms)"), *M.DisplayName, *M.TakePath,
				M.View.Marks.Num(), *TheatreRouteGroup::PredictMarkName(M.View.NextSerial), Ms);
		}
	});
	RecomputeMembership();
	// After a row edit landed (or was refused) every handle goes to where USD has its mark: moved, or snapped back.
	SyncHandles(bSnapHandlesOnRead);
	bSnapHandlesOnRead = false;
	bCursorMoved = true; // the preview re-plans from the fresh marks
	bDirty = true;
	SchedulePreviews();
}

// ---- tick ---------------------------------------------------------------------------------------------------

bool UTheatreRouteGroupService::TickWork(float /*DeltaTime*/)
{
	if (!IsActive())
	{
		TickHandle.Reset();
		return false;
	}
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();

	// The shot changed under the group: rebind, forget everything read for the old one.
	if (UTheatreShots* Current = RgsCurrentShot(); Current != BoundShot.Get())
	{
		SetRowPlacementArmed(false);
		LastRowRight.Reset();
		ForEachRead([](FTheatreRouteGroupMember& M)
		{
			M.TakePath.Reset();
			M.View = FTheatreRouteTakeView();
			M.ReadError.Reset();
			M.ReadInputHash.Reset();
			M.PreviewKey.Reset();
			M.PreviewSignature.Reset();
			M.bPreviewPending = false;
		});
		ReadQueue.Reset();
		FinishPreviewRound(/*bSuperseded*/ true);
		bPreviewDue = false;
		PreviewQueue.Reset();
		PreviewForced.Reset();
		DestroyHandles();
		Membership = TheatreRouteRow::FRowMembership();
		bSnapHandlesOnRead = false;
		BindShot(Current);
		RefreshMemberTakes();
		bDirty = true;
	}

	// Our row batch landed (or was refused): relay a refusal, and re-read every member (fresh serials for the next row).
	if (bAwaitingWrite && Edit && !Edit->IsBusy())
	{
		bAwaitingWrite = false;
		if (!Edit->GetLastRefusal().IsEmpty())
		{
			SetRefusal(Edit->GetLastRefusal());
		}
		RequestReadAll();
	}

	// One click tool at a time: the tray's Add Marks armed meanwhile takes over.
	if (bRowPlacementArmed && Edit && Edit->IsMarkPlacementArmed())
	{
		SetRowPlacementArmed(false);
	}

	if (ReadQueue.Num() > 0 && !bReadInFlight && !bAwaitingWrite && !(Edit && Edit->IsBusy()) && !TheatreGenAnim::Edit::IsLocked(nullptr))
	{
		bReadInFlight = true;
		TWeakObjectPtr<UTheatreRouteGroupService> WeakThis(this);
		TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis](bool /*bWasDeferred*/)
		{
			if (UTheatreRouteGroupService* Self = WeakThis.Get())
			{
				Self->ReadQueuedNow();
				Self->bReadInFlight = false;
			}
		});
	}

	if (bRowPlacementArmed && bCursorMoved)
	{
		bCursorMoved = false;
		UpdatePreview();
	}

	PollHandles();

	TickPreviews();

	if (bDirty)
	{
		bDirty = false;
		OnChanged.Broadcast();
	}
	return true;
}

// ---- + Row --------------------------------------------------------------------------------------------------

void UTheatreRouteGroupService::SetRowPlacementArmed(bool bArmed)
{
	if (bArmed && !IsGroupMode())
	{
		bArmed = false;
		bDirty = true;
	}
	if (bArmed == bRowPlacementArmed)
	{
		return;
	}
	bRowPlacementArmed = bArmed;
	bDirty = true;
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: + Row %s"), bArmed ? TEXT("ARMED (click in the viewport to add a row, Esc stops)") : TEXT("disarmed"));
	if (bArmed)
	{
		if (UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get())
		{
			Edit->SetMarkPlacementArmed(false); // one click tool at a time
		}
		bCursorMoved = CursorScreen.IsSet();
	}
	else
	{
		CursorScreen.Reset();
		ClearPreview();
	}

	UTheatreInputSubsystem* InputSubsystem = GEditor ? GEditor->GetEditorSubsystem<UTheatreInputSubsystem>() : nullptr;
	if (!InputSubsystem)
	{
		return;
	}
	if (bRowPlacementArmed)
	{
		if (!PlacementInput.IsValid())
		{
			PlacementInput = MakeShared<FRgsRowPlacementInput>(this);
		}
		InputSubsystem->RegisterInputProcessor(PlacementInput);
	}
	else if (PlacementInput.IsValid())
	{
		InputSubsystem->UnregisterInputProcessor(PlacementInput);
	}
}

void UTheatreRouteGroupService::NoteCursor(const FVector2D& ScreenPosition)
{
	CursorScreen = ScreenPosition;
	bCursorMoved = true;
}

bool UTheatreRouteGroupService::MakePlanInput(const FVector& Click, TheatreRouteGroup::FRowPlanInput& OutInput, FString& OutWhy) const
{
	if (!IsGroupMode())
	{
		OutWhy = TEXT("Row not placed: select two or more characters together first.");
		return false;
	}
	OutInput = TheatreRouteGroup::FRowPlanInput();
	for (const FTheatreRouteGroupMember& M : Members)
	{
		TheatreRouteGroup::FRowMember Member = M.View.bValid ? TheatreRouteGroup::MemberFromView(M.View, M.DisplayName) : TheatreRouteGroup::FRowMember();
		Member.DisplayName = M.DisplayName;
		Member.TakePath = M.TakePath;
		Member.ReadError = M.ReadError;
		if (!M.TakePath.IsEmpty() && !M.View.bValid && M.ReadError.IsEmpty())
		{
			Member.ReadError = TEXT("not read yet");
		}
		OutInput.Members.Add(MoveTemp(Member));
	}
	OutInput.LeaderIndex = Members.IndexOfByPredicate([this](const FTheatreRouteGroupMember& M) { return M.PrimPath == Selection.Leader; });
	OutInput.Policy = Selection.Policy;
	OutInput.Click = Click;
	OutInput.SpacingCm = Selection.SpacingCm;
	OutInput.PreviousRight = LastRowRight;
	OutInput.CameraRight = RgsCameraRight();
	return true;
}

TheatreRouteGroup::FRowPlan UTheatreRouteGroupService::Plan(const FVector& Click) const
{
	TheatreRouteGroup::FRowPlanInput Input;
	FString Why;
	if (!MakePlanInput(Click, Input, Why))
	{
		TheatreRouteGroup::FRowPlan Refused;
		Refused.RefusedReason = Why;
		return Refused;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	// Seam S-A: the placement click's own stage-ground drop, probing from above the click (GRowSlotProbeUpCm) because a slot is beside it.
	return TheatreRouteGroup::PlanRow(Input, [World, &Click](const FVector& Slot) -> TOptional<double>
	{
		if (!World)
		{
			return TOptional<double>();
		}
		const TOptional<FVector> Ground = UTheatreRouteEditService::DropToStageGround(World, FVector(Slot.X, Slot.Y, Click.Z), GRowSlotProbeUpCm);
		return Ground.IsSet() ? TOptional<double>(Ground->Z) : TOptional<double>();
	});
}

void UTheatreRouteGroupService::BuildRowAt(const FVector& WorldHitUE)
{
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Edit)
	{
		return;
	}
	LastRefusal.Reset();
	if (bReadInFlight || ReadQueue.Num() > 0 || bAwaitingWrite || Edit->IsBusy())
	{
		// Names are predicted from each take's serial: from a stale read the row-sync step would name a mark that is not there and the
		// whole batch would be refused (loud, nothing written) - refused here instead, with a plainer reason.
		SetRefusal(TEXT("Row not placed: the characters' takes are still being read or written - click again in a moment."));
		RgsPostNotification(FText::FromString(LastRefusal), true, 4.f);
		return;
	}
	const TheatreRouteGroup::FRowPlan RowPlan = Plan(WorldHitUE);
	if (!RowPlan.bOk)
	{
		UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: row at (%.1f, %.1f, %.1f) refused: %s"), WorldHitUE.X, WorldHitUE.Y, WorldHitUE.Z, *RowPlan.RefusedReason);
		SetRefusal(RowPlan.RefusedReason);
		RgsPostNotification(FText::FromString(RowPlan.RefusedReason), true);
		return;
	}

	FString Who;
	for (int32 I = 0; I < Members.Num(); ++I)
	{
		const FVector& At = RowPlan.Slots[I].Grounded.GetValue();
		Who += FString::Printf(TEXT("%s%s %s at (%.1f, %.1f, %.1f)"), Who.IsEmpty() ? TEXT("") : TEXT("; "), *Members[I].DisplayName,
			*RowPlan.NewMarkNames[I], At.X, At.Y, At.Z);
	}
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: building a row at (%.1f, %.1f, %.1f), sync %s, %d step(s): %s"), WorldHitUE.X, WorldHitUE.Y,
		WorldHitUE.Z, TheatreRouteRow::LexToString(Selection.Policy), RowPlan.Steps.Num(), *Who);

	LastRowRight = RowPlan.Layout.Right;
	bAwaitingWrite = true;
	bDirty = true;
	// ONE manual edit over every member's route file: one capture, all-or-nothing, ONE Ctrl+Z (the edit service records it). A lock
	// (bake / Play / Record) refuses it there; the tick relays that refusal.
	Edit->SubmitSteps(RowPlan.Steps, FText::Format(LOCTEXT("RowLabel", "Row of {0} marks"), FText::AsNumber(Members.Num())));
}

// ---- preview ------------------------------------------------------------------------------------------------

void UTheatreRouteGroupService::UpdatePreview()
{
	FVector WorldHit;
	if (!CursorScreen.IsSet() || !TheatreViewportClick::IsCursorOverViewport(CursorScreen.GetValue())
		|| !TheatreViewportClick::ResolveWorldLocation(CursorScreen.GetValue(), WorldHit))
	{
		ClearPreview();
		return;
	}
	PreviewPlan = Plan(WorldHit);
	DrawPreview();
}

void UTheatreRouteGroupService::ClearPreview()
{
	PreviewPlan.Reset();
	if (ULineBatchComponent* Batch = Lines.Get())
	{
		Batch->Flush();
	}
}

void UTheatreRouteGroupService::DrawPreview()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	ULineBatchComponent* Batch = Lines.Get();
	if (!Batch)
	{
		if (!World || !PreviewPlan.IsSet())
		{
			return;
		}
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		AActor* Holder = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!Holder)
		{
			return;
		}
		// NOT FlushPersistentDebugLines: world-wide (BA3b's rule). Same holder pattern as the route edit service's path.
		Batch = NewObject<ULineBatchComponent>(Holder);
		Batch->bCalculateAccurateBounds = false;
		Holder->SetRootComponent(Batch);
		Batch->RegisterComponent();
#if WITH_EDITOR
		Holder->SetActorLabel(TEXT("Route row preview"));
#endif
		LineHolder = Holder;
		Lines = Batch;
	}
	Batch->Flush();
	if (!PreviewPlan.IsSet() || PreviewPlan->Slots.Num() != Members.Num())
	{
		return; // nothing to lay out (a member unreadable / without marks): the click's refusal says why
	}
	const FVector Lift(0.0, 0.0, 6.0);
	auto Emit = [Batch, Lift](const FVector& A, const FVector& B, const FLinearColor& Colour, float Thickness)
	{
		Batch->DrawLine(A + Lift, B + Lift, Colour, SDPG_Foreground, Thickness, 0.f);
	};
	const TheatreRouteGroup::FRowPlan& P = PreviewPlan.GetValue();
	auto SlotAt = [&P](int32 I) { return P.Slots[I].Grounded.IsSet() ? P.Slots[I].Grounded.GetValue() : P.Slots[I].Planned; };

	// The row itself, left to right (dashed), then each member's walk to its spot (dashed, dimmed): who goes where is visible before the click.
	TArray<FVector> Across;
	for (const int32 I : P.Layout.LeftToRight)
	{
		Across.Add(SlotAt(I));
	}
	TheatreMarkStyle::EmitDashedPolyline(Across, TheatreMarkStyle::TemplatedColour, Emit);
	for (int32 I = 0; I < Members.Num(); ++I)
	{
		if (Members[I].View.bValid)
		{
			const TheatreRouteGroup::FRowMember Member = TheatreRouteGroup::MemberFromView(Members[I].View, Members[I].DisplayName);
			if (Member.Anchor.IsSet())
			{
				TheatreMarkStyle::EmitDashedPolyline({ Member.Anchor.GetValue(), SlotAt(I) },
					TheatreMarkStyle::GhostDashColour(TheatreMarkStyle::TemplatedColour), Emit);
			}
		}
		// Grey = fine; amber = on top of something (it will climb, automatically); red = no stage ground there (the click is refused).
		const FLinearColor Colour = !P.Slots[I].Grounded.IsSet() ? TheatreMarkStyle::AlertColour
			: P.Slots[I].bClimbs ? TheatreMarkStyle::WarningColour : TheatreMarkStyle::TemplatedColour;
		const bool bLeader = Members[I].PrimPath == Selection.Leader; // the leader's spot carries the outline ring
		TheatreMarkStyle::EmitMarkDisc(SlotAt(I), Colour, bLeader, TheatreMarkStyle::MarkDiscRadiusCm, Emit);
	}
}

// =========================================================================================================
// Slices 6-8: row handles, drag commit, row edits (the pure plans above do the step building)
// =========================================================================================================

namespace
{
	bool RgsIsMouseDown()
	{
		return FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Num() > 0;
	}

	const AUsdStageActor* RgsStageActor(const UTheatreShots* Shot)
	{
		return Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	}

	/** The row edits' ground (seam S-A): the placement trace under (P.X, P.Y), probing from GRowSlotProbeUpCm above P (PlanRow's rule - a
	 *  moved / re-laid mark is beside where it was, so the probe starts above a box top it may now stand on). */
	TOptional<double> RgsGroundZ(UWorld* World, const FVector& P)
	{
		const TOptional<FVector> Ground = World ? UTheatreRouteEditService::DropToStageGround(World, P, GRowSlotProbeUpCm) : TOptional<FVector>();
		return Ground.IsSet() ? TOptional<double>(Ground->Z) : TOptional<double>();
	}

	void RgsRepin(const AUsdStageActor* Stage, const FTheatreRouteTakeView& After, const TArray<FString>& MarkNames, TArray<FTheatreRouteEditStep>& InOutSteps)
	{
		// Seam S-B with the member's OWN take path written into every re-pin step (a multi-take batch never falls back to the tray's take).
		UTheatreRouteEditService::AppendRepinStepsForView(Stage, After, MarkNames, After.TakePath, InOutSteps);
	}

	/** The pure edits' input from the service's public state (members' reads, leader, policy, spacing, membership, the camera). */
	TheatreRouteGroup::FRowEditInput RgsEditInput(const UTheatreRouteGroupService& Service)
	{
		TheatreRouteGroup::FRowEditInput In;
		const FTheatreRouteGroupSelection& Sel = Service.GetSelection();
		for (const FTheatreRouteGroupMember& M : Service.GetMembers())
		{
			TheatreRouteGroup::FRowEditMember Member;
			Member.DisplayName = M.DisplayName;
			if (M.View.bValid)
			{
				Member.View = M.View;
			}
			In.Members.Add(MoveTemp(Member));
		}
		In.LeaderIndex = Service.GetMembers().IndexOfByPredicate([&Sel](const FTheatreRouteGroupMember& M) { return M.PrimPath == Sel.Leader; });
		In.Policy = Sel.Policy;
		In.SpacingCm = Sel.SpacingCm;
		In.Membership = Service.GetMembership();
		In.CameraRight = RgsCameraRight();
		return In;
	}

	FString RgsStepLog(const TArray<FTheatreRouteEditStep>& Steps)
	{
		FString Log;
		for (const FTheatreRouteEditStep& Step : Steps)
		{
			FString Take, Mark;
			if (Step.Kwargs.IsValid())
			{
				Step.Kwargs->TryGetStringField(TEXT("take_path"), Take);
				Step.Kwargs->TryGetStringField(TEXT("mark_name"), Mark);
			}
			Log += FString::Printf(TEXT("%s%s%s%s"), Log.IsEmpty() ? TEXT("") : TEXT(" + "), *Step.Cmd,
				Take.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" [%s]"), *RgsLastSegment(Take)), Mark.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" %s"), *Mark));
		}
		return Log;
	}
}

void UTheatreRouteGroupService::RecomputeMembership()
{
	TArray<TheatreRouteRow::FRowMemberInput> Inputs;
	for (const FTheatreRouteGroupMember& M : Members)
	{
		TheatreRouteRow::FRowMemberInput In;
		In.TakePath = M.View.bValid ? M.View.TakePath : M.TakePath;
		In.DisplayName = M.DisplayName;
		if (M.View.bValid)
		{
			In.Marks = TheatreRouteGroup::MemberFromView(M.View, M.DisplayName).Marks;
		}
		Inputs.Add(MoveTemp(In));
	}
	Membership = TheatreRouteRow::ComputeMembership(Inputs);
	bDirty = true;
}

// ---- handles ------------------------------------------------------------------------------------------------

bool UTheatreRouteGroupService::ReadAndPreviewTake(const FString& TakePath, FTheatreRouteTakeView& OutView, FString& OutError)
{
	OutView = FTheatreRouteTakeView();
	OutError.Reset();
	UTheatreShots* Shot = RgsCurrentShot();
	FString StagePath, ShotId, ContextError;
	if (!Shot || !TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, ContextError))
	{
		OutError = ContextError.IsEmpty() ? FString(TEXT("no shot is open")) : ContextError;
		return false;
	}
	if (TakePath.IsEmpty())
	{
		OutError = TEXT("no take");
		return false;
	}
	if (GUndo != nullptr || GIsTransacting)
	{
		OutError = TEXT("a transaction is open; try again");
		return false;
	}
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("shot"), ShotId);
	Kwargs->SetStringField(TEXT("take_path"), TakePath);
	TheatreRouteSit::AddProbedKwarg(*Kwargs, StagePath, ShotId); // sitOn S1: the projection's seat heights (nothing without sits)
	TSharedPtr<FJsonValue> Result;
	FString PyError;
	if (!TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError) || !UTheatreRouteEditService::ParseTakeView(RgsAsObject(Result), OutView))
	{
		OutView = FTheatreRouteTakeView();
		OutError = PyError.IsEmpty() ? FString(TEXT("the take did not read back")) : RgsExtractRefusal(PyError);
		return false;
	}
	TSharedPtr<FJsonValue> Preview;
	PyError.Reset();
	const TSharedPtr<FJsonObject> Root = TheatreGenAnim::CallPython(TEXT("querylib.preview_route_take_solve"), Kwargs, Preview, PyError) ? RgsAsObject(Preview) : nullptr;
	if (Root.IsValid())
	{
		UTheatreRouteEditService::MergeSolvePreview(Root, OutView);
	}
	else
	{
		UTheatreRouteEditService::ClearSolvePreview(OutView);
		OutView.PreviewMessage = FString::Printf(TEXT("Path prediction unavailable: %s"), *RgsExtractRefusal(PyError));
	}
	return true;
}

bool UTheatreRouteGroupService::FindHandleOwner(const AActor* Actor, FString& OutPrim, FString& OutMark) const
{
	OutPrim.Reset();
	OutMark.Reset();
	if (!Actor)
	{
		return false;
	}
	for (const FGroupHandle& H : Handles)
	{
		if (H.Actor.Get() == Actor)
		{
			OutPrim = H.PrimPath;
			OutMark = H.MarkName;
			return true;
		}
	}
	return false;
}

void UTheatreRouteGroupService::DestroyHandles()
{
	for (FGroupHandle& H : Handles)
	{
		if (AActor* A = H.Actor.Get())
		{
			A->Destroy();
		}
	}
	Handles.Reset();
	HandleSelectionSig.Reset();
}

void UTheatreRouteGroupService::SyncHandles(bool bSnapAll)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	UTheatreShots* Shot = BoundShot.Get();
	AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	// The edit service's own switch (Theatre.Blocking.RouteHandles 0 = marks and path only, no drag) holds for these handles too.
	const IConsoleVariable* HandlesVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Blocking.RouteHandles"));
	if (!IsGroupMode() || !World || !StageActor || (HandlesVar && HandlesVar->GetInt() == 0))
	{
		DestroyHandles();
		return;
	}

	// Drop handles whose member, read or mark is gone.
	for (int32 Index = Handles.Num() - 1; Index >= 0; --Index)
	{
		const FGroupHandle& H = Handles[Index];
		const FTheatreRouteGroupMember* M = Members.FindByPredicate([&H](const FTheatreRouteGroupMember& X) { return X.PrimPath == H.PrimPath; });
		const FTheatreRouteMarkView* Mark = (M && M->View.bValid && M->View.Body == TEXT("character")) ? M->View.FindMark(H.MarkName) : nullptr;
		if (!Mark || !Mark->bHasLocation || !H.Actor.IsValid())
		{
			if (AActor* A = H.Actor.Get())
			{
				A->Destroy();
			}
			Handles.RemoveAt(Index);
		}
	}

	for (int32 MemberIndex = 0; MemberIndex < Members.Num(); ++MemberIndex)
	{
		const FTheatreRouteGroupMember& M = Members[MemberIndex];
		// MY call: characters only, like rows (doc 94 15.5) - a prop / camera mark is not re-dropped to the ground the way a row drag does.
		if (!M.View.bValid || M.View.Body != TEXT("character"))
		{
			continue;
		}
		USceneComponent* Slot = nullptr;
		for (const FTheatreRouteMarkView& Mark : M.View.Marks)
		{
			if (!Mark.bHasLocation)
			{
				continue;
			}
			if (FGroupHandle* Existing = Handles.FindByPredicate([&M, &Mark](const FGroupHandle& H) { return H.PrimPath == M.PrimPath && H.MarkName == Mark.Name; }))
			{
				AActor* A = Existing->Actor.Get();
				// Where USD has the mark, unless the user holds a drag the poll has not committed yet (bSnapAll: after an edit landed / was refused).
				const bool bUntouched = A && A->GetActorLocation().Equals(Existing->Expected, 0.5);
				if (A && (bUntouched || bSnapAll))
				{
					A->SetActorLocation(Mark.Location);
					Existing->Expected = Mark.Location;
				}
				continue;
			}
			if (!Slot)
			{
				// The prim's generated component, or the nearest ancestor that has one (the edit service's SyncHandles rule).
				FString Prim = M.PrimPath;
				for (int32 Up = 0; !Slot && !Prim.IsEmpty() && Up < 4; ++Up)
				{
					Slot = StageActor->GetGeneratedComponent(Prim);
					Prim = Prim.Left(FMath::Max(0, Prim.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd)));
				}
				if (!Slot)
				{
					UE_LOG(LogTheatreRouteGroup, Verbose, TEXT("together: no handles for %s: the stage has no generated component for the prim"), *M.DisplayName);
					break;
				}
			}
			FActorSpawnParameters SpawnParams;
			// Assignment, not |=: transient AND non-transactional, exactly the edit service's handles (doc 55 PF5: a transactional handle would
			// give Ctrl+Z a "Move Actor" step under the row edit's, and a Ctrl+Y of it would read as a new drag).
			SpawnParams.ObjectFlags = RF_Transient;
			SpawnParams.bHideFromSceneOutliner = true;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ATheatreGhostActor* Ghost = World->SpawnActor<ATheatreGhostActor>(ATheatreGhostActor::StaticClass(),
				FTransform(Slot->GetComponentQuat(), Mark.Location), SpawnParams);
			if (!Ghost)
			{
				continue;
			}
			FTheatreGhostStyle Style;
			Style.Colour = TheatreRouteGroup::MemberColour(MemberIndex);
			Style.bSelectable = true;
			if (!Ghost->BuildFromComponentTree(Slot, Style))
			{
				UE_LOG(LogTheatreRouteGroup, Verbose, TEXT("together: no handle for %s %s: nothing renderable under the prim's component"), *M.DisplayName, *Mark.Name);
				Ghost->Destroy();
				continue;
			}
#if WITH_EDITOR
			Ghost->SetActorLabel(FString::Printf(TEXT("Row handle %s (%s)"), *Mark.Name, *M.DisplayName));
#endif
			FGroupHandle H;
			H.Actor = Ghost;
			H.PrimPath = M.PrimPath;
			H.MarkName = Mark.Name;
			H.Expected = Mark.Location;
			Handles.Add(MoveTemp(H));
		}
	}
}

void UTheatreRouteGroupService::PollHandles()
{
	if (Handles.Num() == 0 || !GEditor)
	{
		return;
	}
	// A click on one of our handles: the gizmo becomes Move so it is ready to drag (the edit service's PollSelection, minus the card).
	if (USelection* Selected = GEditor->GetSelectedActors())
	{
		FString Sig;
		for (FSelectionIterator It(*Selected); It; ++It)
		{
			for (const FGroupHandle& H : Handles)
			{
				if (H.Actor.Get() == *It)
				{
					Sig += H.PrimPath + TEXT("|") + H.MarkName + TEXT(";");
				}
			}
		}
		if (Sig != HandleSelectionSig)
		{
			HandleSelectionSig = Sig;
			ITheatreViewportService* ViewportService = GetTheatreViewportService();
			if (!Sig.IsEmpty() && ViewportService && ViewportService->GetGizmoMode() != static_cast<int32>(ETheatreGizmoMode::Translate))
			{
				ViewportService->SetGizmoMode(static_cast<int32>(ETheatreGizmoMode::Translate));
			}
		}
	}

	// Drag END (BA3b's polling, as the edit service): a handle off its mark, no mouse button down, no open transaction (the gizmo drag holds
	// one), and nothing of ours or the edit service's in flight. EVERY moved handle of this pass goes into ONE commit (doc 94 15.9 R4).
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (bAwaitingWrite || bReadInFlight || ReadQueue.Num() > 0 || !Edit || Edit->IsBusy() || RgsIsMouseDown() || GUndo != nullptr || GIsTransacting)
	{
		return;
	}
	TArray<TTuple<int32, FString, FVector>> Moved;
	for (const FGroupHandle& H : Handles)
	{
		const AActor* A = H.Actor.Get();
		if (A && !A->GetActorLocation().Equals(H.Expected, 0.5))
		{
			const int32 MemberIndex = Members.IndexOfByPredicate([&H](const FTheatreRouteGroupMember& M) { return M.PrimPath == H.PrimPath; });
			if (MemberIndex != INDEX_NONE)
			{
				Moved.Emplace(MemberIndex, H.MarkName, A->GetActorLocation());
			}
		}
	}
	if (Moved.Num() > 0)
	{
		CommitMoves(Moved);
	}
}

void UTheatreRouteGroupService::CommitMoves(const TArray<TTuple<int32, FString, FVector>>& Moved)
{
	if (!CanEditNow(TEXT("Not moved")))
	{
		SyncHandles(true);
		return;
	}
	TArray<TheatreRouteGroup::FMovedMark> Marks;
	for (const TTuple<int32, FString, FVector>& Entry : Moved)
	{
		TheatreRouteGroup::FMovedMark Mark;
		Mark.MemberIndex = Entry.Get<0>();
		Mark.MarkName = Entry.Get<1>();
		Mark.NewLocation = Entry.Get<2>();
		UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: handle drag END %s %s -> (%.1f, %.1f, %.1f)"),
			Members.IsValidIndex(Mark.MemberIndex) ? *Members[Mark.MemberIndex].DisplayName : TEXT("?"), *Mark.MarkName, Mark.NewLocation.X, Mark.NewLocation.Y, Mark.NewLocation.Z);
		Marks.Add(MoveTemp(Mark));
	}
	TheatreRouteGroup::FRowEditInput In = RgsEditInput(*this);
	In.PreviousRight = LastRowRight;
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const AUsdStageActor* Stage = RgsStageActor(BoundShot.Get());
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanRowMove(In, Marks,
		[World](const FVector& Point) { return RgsGroundZ(World, Point); },
		[Stage](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>& Steps) { RgsRepin(Stage, After, Names, Steps); });
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		SyncHandles(true); // the snap-back
		return;
	}
	// A derived mark (UTheatreRouteEditService::SetMarkLock - a takedown's contact mark) never moves with a drag, alone or as part of a
	// row: the whole drag is refused with its reason (whole-edit refusal, like a spot with no ground).
	if (const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get())
	{
		for (const FTheatreRouteEditStep& Step : P.Steps)
		{
			FString TakePath, MarkName;
			if (Step.Cmd == TEXT("animlib.set_route_mark") && Step.Kwargs.IsValid() && Step.Kwargs->TryGetStringField(TEXT("take_path"), TakePath)
				&& Step.Kwargs->TryGetStringField(TEXT("mark_name"), MarkName))
			{
				const FString Lock = Edit->GetMarkLockReason(TakePath, MarkName);
				if (!Lock.IsEmpty())
				{
					RefuseEdit(Lock);
					SyncHandles(true);
					return;
				}
			}
		}
	}
	TArray<FString> Notes = P.Notes;
	for (const FString& Ragged : P.RaggedNotes)
	{
		bool bShown = false;
		RaggedNotesShown.Add(Ragged, &bShown);
		if (!bShown)
		{
			Notes.Add(Ragged);
		}
	}
	SubmitPlanned(P.Steps, P.Label, Notes);
}

void UTheatreRouteGroupService::MoveRow(int32 RowIndex, double DeltaXCm, double DeltaYCm)
{
	if (!Membership.Rows.IsValidIndex(RowIndex))
	{
		RefuseEdit(FString::Printf(TEXT("Not moved: there is no row %d (the characters selected together have %d row(s))."), RowIndex, Membership.Rows.Num()));
		return;
	}
	// The handle a drag of this row would most likely be: the leader's mark, else the first member's in the row.
	const TheatreRouteRow::FRow& Row = Membership.Rows[RowIndex];
	const int32 LeaderIndex = Members.IndexOfByPredicate([this](const FTheatreRouteGroupMember& M) { return M.PrimPath == Selection.Leader; });
	int32 Who = (Row.MarkIndexByMember.IsValidIndex(LeaderIndex) && Row.MarkIndexByMember[LeaderIndex] != INDEX_NONE) ? LeaderIndex : INDEX_NONE;
	for (int32 M = 0; Who == INDEX_NONE && M < Row.MarkIndexByMember.Num(); ++M)
	{
		Who = Row.MarkIndexByMember[M] != INDEX_NONE ? M : INDEX_NONE;
	}
	const int32 MarkIndex = Who != INDEX_NONE ? Row.MarkIndexByMember[Who] : INDEX_NONE;
	if (!Members.IsValidIndex(Who) || !Members[Who].View.Marks.IsValidIndex(MarkIndex))
	{
		RefuseEdit(FString::Printf(TEXT("Not moved: row %d's marks are not read yet."), RowIndex));
		return;
	}
	const FTheatreRouteMarkView& Mark = Members[Who].View.Marks[MarkIndex];
	TArray<TTuple<int32, FString, FVector>> Moved;
	Moved.Emplace(Who, Mark.Name, Mark.Location + FVector(DeltaXCm, DeltaYCm, 0.0));
	CommitMoves(Moved);
}

// ---- row edits ----------------------------------------------------------------------------------------------

bool UTheatreRouteGroupService::CanEditNow(const TCHAR* What)
{
	if (!IsGroupMode())
	{
		RefuseEdit(FString::Printf(TEXT("%s: select two or more characters together first."), What));
		return false;
	}
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Edit)
	{
		return false;
	}
	if (bReadInFlight || ReadQueue.Num() > 0 || bAwaitingWrite || Edit->IsBusy())
	{
		// Every plan reads the members' marks (names, serials, kinds): from a stale read a step would name the wrong mark - refused here,
		// plainly, rather than by Python mid-batch.
		RefuseEdit(FString::Printf(TEXT("%s: the characters' takes are still being read or written - try again in a moment."), What));
		return false;
	}
	return true;
}

void UTheatreRouteGroupService::RefuseEdit(const FString& Message)
{
	LastNote.Reset();
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: %s"), *Message);
	SetRefusal(Message);
	RgsPostNotification(FText::FromString(Message), true);
}

void UTheatreRouteGroupService::SubmitPlanned(const TArray<FTheatreRouteEditStep>& Steps, const FString& Label, const TArray<FString>& Notes)
{
	LastRefusal.Reset();
	LastNote = FString::Join(Notes, TEXT("; "));
	bDirty = true;
	if (!LastNote.IsEmpty())
	{
		UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: note: %s"), *LastNote);
		RgsPostNotification(FText::FromString(LastNote), false);
	}
	UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (Steps.Num() == 0 || !Edit)
	{
		return; // nothing to change (the note says so)
	}
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: %s - %d step(s): %s"), *Label, Steps.Num(), *RgsStepLog(Steps));
	bAwaitingWrite = true;
	bSnapHandlesOnRead = true;
	// ONE manual edit over every touched route file: one capture, all-or-nothing, ONE Ctrl+Z. A lock (bake / Play / Record) or a Python
	// refusal is relayed by the tick (GetLastRefusal) and the re-read after it snaps the handles back.
	Edit->SubmitSteps(Steps, FText::FromString(Label));
}

void UTheatreRouteGroupService::DeleteRow(int32 RowIndex)
{
	if (!CanEditNow(TEXT("Row not deleted")))
	{
		return;
	}
	const AUsdStageActor* Stage = RgsStageActor(BoundShot.Get());
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanDeleteRow(RgsEditInput(*this), RowIndex,
		[Stage](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>& Steps) { RgsRepin(Stage, After, Names, Steps); });
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		return;
	}
	SubmitPlanned(P.Steps, P.Label, P.Notes);
}

void UTheatreRouteGroupService::ReLayRow(int32 RowIndex)
{
	if (!CanEditNow(TEXT("Row not re-laid")))
	{
		return;
	}
	TheatreRouteGroup::FRowEditInput In = RgsEditInput(*this);
	In.PreviousRight = LastRowRight;
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const AUsdStageActor* Stage = RgsStageActor(BoundShot.Get());
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanReLayRow(In, RowIndex,
		[World](const FVector& Point) { return RgsGroundZ(World, Point); },
		[Stage](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>& Steps) { RgsRepin(Stage, After, Names, Steps); });
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		return;
	}
	SubmitPlanned(P.Steps, P.Label, P.Notes);
}

void UTheatreRouteGroupService::SetRowGait(int32 RowIndex, const FString& Gait)
{
	if (!CanEditNow(TEXT("Row gait not set")))
	{
		return;
	}
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanRowGait(RgsEditInput(*this), RowIndex, Gait);
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		return;
	}
	SubmitPlanned(P.Steps, P.Label, P.Notes);
}

void UTheatreRouteGroupService::SetRowTravelSeconds(int32 RowIndex, TOptional<double> Seconds)
{
	if (!CanEditNow(TEXT("Row travel time not set")))
	{
		return;
	}
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanRowTravel(RgsEditInput(*this), RowIndex, Seconds);
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		return;
	}
	SubmitPlanned(P.Steps, P.Label, P.Notes);
}

void UTheatreRouteGroupService::AddRowBeat(int32 RowIndex, const FString& Kind, double DurationSeconds, bool bElasticOnFollowers)
{
	if (!CanEditNow(TEXT("Row beat not added")))
	{
		return;
	}
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanRowBeat(RgsEditInput(*this), RowIndex, Kind, DurationSeconds, bElasticOnFollowers);
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		return;
	}
	SubmitPlanned(P.Steps, P.Label, P.Notes);
}

void UTheatreRouteGroupService::AcceptRowVault(int32 RowIndex)
{
	if (!CanEditNow(TEXT("Vault not accepted")))
	{
		return;
	}
	if (!Membership.Rows.IsValidIndex(RowIndex))
	{
		RefuseEdit(FString::Printf(TEXT("Vault not accepted: there is no row %d (the characters selected together have %d row(s))."), RowIndex, Membership.Rows.Num()));
		return;
	}
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (!ResolveContext(Shot, StagePath, ShotId))
	{
		RefuseEdit(TEXT("Vault not accepted: no shot is open."));
		return;
	}
	// The suggestion is the solve PREVIEW's (doc 89 "detect and suggest"); the group reads get_route_take, which has none - so each row
	// member's prediction is run here, once, before planning (MY call: correct over cheap; a few seconds for a button press). Reads, drags
	// and other edits wait meanwhile (bReadInFlight).
	bReadInFlight = true;
	TWeakObjectPtr<UTheatreRouteGroupService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, RowIndex, StagePath, ShotId](bool /*bWasDeferred*/)
	{
		UTheatreRouteGroupService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		Self->bReadInFlight = false;
		if (!Self->IsGroupMode() || !Self->Membership.Rows.IsValidIndex(RowIndex))
		{
			Self->RefuseEdit(TEXT("Vault not accepted: the characters selected together changed while it waited."));
			return;
		}
		const TheatreRouteGroup::FRowEditInput In = RgsEditInput(*Self);
		const TheatreRouteRow::FRow& Row = In.Membership.Rows[RowIndex];
		TArray<FString> Suggested;
		Suggested.SetNum(In.Members.Num());
		TArray<FString> NoPrediction;
		for (int32 M = 0; M < In.Members.Num(); ++M)
		{
			const int32 I = Row.MarkIndexByMember.IsValidIndex(M) ? Row.MarkIndexByMember[M] : INDEX_NONE;
			const FTheatreRouteTakeView& V = In.Members[M].View;
			if (I == INDEX_NONE || !V.bValid || !V.Marks.IsValidIndex(I))
			{
				continue;
			}
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), StagePath);
			Kwargs->SetStringField(TEXT("shot"), ShotId);
			Kwargs->SetStringField(TEXT("take_path"), V.TakePath);
			check(GUndo == nullptr && !GIsTransacting);
			const double T0 = FPlatformTime::Seconds();
			TSharedPtr<FJsonValue> Result;
			FString PyError;
			const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.preview_route_take_solve"), Kwargs, Result, PyError);
			const TSharedPtr<FJsonObject> Root = bOk ? RgsAsObject(Result) : nullptr;
			if (!Root.IsValid())
			{
				NoPrediction.Add(FString::Printf(TEXT("no path prediction for %s (%s)"), *In.Members[M].DisplayName, *RgsExtractRefusal(PyError)));
				continue;
			}
			Suggested[M] = TheatreRouteGroup::ReadSuggestionObstacle(Root, V.Marks[I].Name);
			UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: %s's leg into %s: %s (%.0f ms)"), *In.Members[M].DisplayName, *V.Marks[I].Name,
				Suggested[M].IsEmpty() ? TEXT("no vault suggested") : *FString::Printf(TEXT("vault suggested over %s"), *Suggested[M]), (FPlatformTime::Seconds() - T0) * 1000.0);
		}
		const AUsdStageActor* Stage = RgsStageActor(Self->BoundShot.Get());
		TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanRowVault(In, RowIndex, Suggested,
			[Stage](const FVector& From, const FVector& To, const FString& ObstaclePath, TheatreRouteGroup::FVaultGeometry& Out, FString& OutWhy)
			{
				// THE one shared function (doc 89): the tray's Accept and the agent's suggestion.accept compute the same mark and pin.
				TheatreRouteTraversal::FSuggestedPassAccept Accept;
				switch (TheatreRouteTraversal::ComputeSuggestedPassAccept(Stage, From, To, TheatreRouteGroup::RgeVaultKind, ObstaclePath, Accept, OutWhy))
				{
				case TheatreRouteTraversal::ESuggestedPassRefusal::ObstacleUnreadable:
					return TheatreRouteGroup::EVaultLine::Unreadable;
				case TheatreRouteTraversal::ESuggestedPassRefusal::NoCrossing:
					return TheatreRouteGroup::EVaultLine::Misses;
				case TheatreRouteTraversal::ESuggestedPassRefusal::SamePlace:
					return TheatreRouteGroup::EVaultLine::SamePlace;
				default:
					break;
				}
				Out.MarkLocation = Accept.MarkLocation;
				Out.CrossPoint = Accept.CrossPoint;
				Out.CrossDirection = Accept.CrossDirection;
				return TheatreRouteGroup::EVaultLine::Crosses;
			},
			[Stage](const FTheatreRouteTakeView& After, const TArray<FString>& Names, TArray<FTheatreRouteEditStep>& Steps) { RgsRepin(Stage, After, Names, Steps); });
		if (!P.bOk)
		{
			Self->RefuseEdit(NoPrediction.Num() > 0 ? FString::Printf(TEXT("%s (%s)"), *P.RefusedReason, *FString::Join(NoPrediction, TEXT("; "))) : P.RefusedReason);
			return;
		}
		P.Notes.Append(NoPrediction);
		Self->SubmitPlanned(P.Steps, P.Label, P.Notes);
	});
}

bool UTheatreRouteGroupService::CanChangeLeader(const FString& NewLeaderPrim, FString& OutWhyNot) const
{
	OutWhyNot.Reset();
	if (!IsGroupMode())
	{
		OutWhyNot = TEXT("select two or more characters together first");
		return false;
	}
	const int32 NewIndex = Members.IndexOfByPredicate([&NewLeaderPrim](const FTheatreRouteGroupMember& M) { return M.PrimPath == NewLeaderPrim; });
	if (NewIndex == INDEX_NONE)
	{
		OutWhyNot = FString::Printf(TEXT("%s is not one of the characters selected together"), *RgsLastSegment(NewLeaderPrim));
		return false;
	}
	// Called per paint by the Cast view: ReLeader over the membership inputs directly (no take-view copies).
	TArray<TheatreRouteRow::FRowMemberInput> Inputs;
	TArray<FString> Unread;
	for (const FTheatreRouteGroupMember& M : Members)
	{
		if (!M.View.bValid)
		{
			Unread.Add(M.DisplayName);
			continue;
		}
		TheatreRouteRow::FRowMemberInput In;
		In.TakePath = M.View.TakePath;
		In.DisplayName = M.DisplayName;
		In.Marks = TheatreRouteGroup::MemberFromView(M.View, M.DisplayName).Marks;
		Inputs.Add(MoveTemp(In));
	}
	if (Unread.Num() > 0)
	{
		OutWhyNot = FString::Printf(TEXT("%s's take is not read yet"), *FString::Join(Unread, TEXT(", ")));
		return false;
	}
	const TheatreRouteRow::FReLeaderResult ReLed = TheatreRouteRow::ReLeader(Inputs, NewIndex);
	if (!ReLed.bOk)
	{
		OutWhyNot = ReLed.RefusedReason;
		return false;
	}
	return true;
}

void UTheatreRouteGroupService::ChangeLeader(const FString& NewLeaderPrim)
{
	if (!CanEditNow(TEXT("Leader not changed")))
	{
		return;
	}
	const int32 NewIndex = Members.IndexOfByPredicate([&NewLeaderPrim](const FTheatreRouteGroupMember& M) { return M.PrimPath == NewLeaderPrim; });
	const TheatreRouteGroup::FRowEditPlan P = TheatreRouteGroup::PlanChangeLeader(RgsEditInput(*this), NewIndex);
	if (!P.bOk)
	{
		RefuseEdit(P.RefusedReason);
		return;
	}
	SubmitPlanned(P.Steps, P.Label, P.Notes);
}

// ---- doc 129 "Loosen a group" -------------------------------------------------------------------------------

bool UTheatreRouteGroupService::CanLoosen(FString& OutWhyNot) const
{
	OutWhyNot.Reset();
	if (!IsGroupMode())
	{
		OutWhyNot = TEXT("select two or more characters together first");
		return false;
	}
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Edit)
	{
		OutWhyNot = TEXT("the route edit service is not available");
		return false;
	}
	if (bReadInFlight || ReadQueue.Num() > 0 || bAwaitingWrite || Edit->IsBusy())
	{
		OutWhyNot = TEXT("the characters' takes are still being read or written - try again in a moment");
		return false;
	}
	return true;
}

bool UTheatreRouteGroupService::LoosenGroup(TheatreRouteGroup::ELoosenAction Action, TheatreRouteGroup::ELoosenAction* OutEffectiveAction)
{
	const TCHAR* ActionWord = TheatreRouteGroup::LexToString(Action);
	const FString Names = FString::JoinBy(Members, TEXT(", "), [](const FTheatreRouteGroupMember& M) { return M.DisplayName; });
	if (!CanEditNow(TEXT("Looseness not changed")))
	{
		UE_LOG(LogTheatreRouteGroup, Log, TEXT("LOOSEN %s [%s] REFUSED: %s"), ActionWord, *Names, *LastRefusal);
		return false;
	}
	TheatreRouteGroup::FLoosenInput In;
	In.Edit = RgsEditInput(*this);
	In.bGroupMode = IsGroupMode();
	for (const FTheatreRouteGroupMember& M : Members)
	{
		In.ReadErrors.Add(M.ReadError);
	}
	const TheatreRouteGroup::FLoosenPlan P = TheatreRouteGroup::PlanLoosen(In, Action);
	if (!P.bOk)
	{
		UE_LOG(LogTheatreRouteGroup, Log, TEXT("LOOSEN %s [%s] REFUSED: %s"), ActionWord, *Names, *P.RefusedReason);
		RefuseEdit(P.RefusedReason);
		return false;
	}
	if (OutEffectiveAction)
	{
		*OutEffectiveAction = P.EffectiveAction;
	}
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("LOOSEN %s [%s] leader %s: submitted %d step(s)%s%s"), ActionWord, *Names, *RgsLastSegment(Selection.Leader),
		P.Steps.Num(), P.bMoreFellBackToLoosen ? TEXT(" (nothing stored on any member: planned as a plain loosen, sync stops)") : TEXT(""),
		P.Notes.Num() > 0 ? *FString::Printf(TEXT(" (%s)"), *FString::Join(P.Notes, TEXT("; "))) : TEXT(""));
	SubmitPlanned(P.Steps, P.Label, P.Notes);
	return true;
}

// =========================================================================================================
// Doc 94 17d: per-member solve previews (the Cast view's predicted arrive and late / early badges)
// =========================================================================================================

namespace
{
	/** The tray's own switches (TheatreRouteEdit.cpp): Theatre.Blocking.RoutePreview 0 turns these off too, and they wait the same debounce. */
	bool RgsPreviewEnabled()
	{
		const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Blocking.RoutePreview"));
		return !Var || Var->GetInt() != 0;
	}

	double RgsPreviewDebounceSeconds()
	{
		const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Blocking.RoutePreviewDebounceSeconds"));
		return Var ? FMath::Max(0.0, static_cast<double>(Var->GetFloat())) : 0.6;
	}

	TheatreRouteGroup::FPreviewKeyTake RgsKeyTake(const UTheatreRouteTake& Take)
	{
		TheatreRouteGroup::FPreviewKeyTake K;
		K.TakePath = Take.GetTakePath();
		K.InputHash = Take.GetInputHash();
		K.State = Take.GetStateString();
		K.bActive = Take.IsActiveDerived();
		return K;
	}

	/** Only character takes with two or more marks are solved (MY call: the Cast view's lanes are characters; a prop / camera take keeps
	 *  its own tab's kinematic preview) - plus, tray round 2, the one-mark take whose START ends in its paired beat (doc 95: a standing
	 *  victim; the solve preview's own IsStandingPairTake rule, answered with standing_take true), as UTheatreRouteEditService::SchedulePreview. */
	bool RgsPreviewable(const FTheatreRouteGroupMember& M)
	{
		// The one standing-take rule (TheatreRouteTiming::IsStandingTakeBeats, 2026-11-11: no beats, only in-place beats, or the doc 95 victim).
		TArray<TheatreRouteTiming::FStandingBeat> StandingBeats;
		for (const FTheatreRouteBeatView& B : M.View.Marks.Num() == 1 ? M.View.Marks[0].Beats : TArray<FTheatreRouteBeatView>())
		{
			StandingBeats.Add({ B.Kind, !B.Target.IsEmpty() });
		}
		const bool bStandingTake = M.View.Marks.Num() == 1 && TheatreRouteTiming::IsStandingTakeBeats(StandingBeats);
		return !M.TakePath.IsEmpty() && M.View.bValid && M.View.Body == TEXT("character") && (M.View.Marks.Num() >= 2 || bStandingTake);
	}
}

void UTheatreRouteGroupService::RequestPreviewAll()
{
	for (const FString& Prim : ReadPrims())
	{
		PreviewForced.Add(Prim);
	}
	SchedulePreviews();
}

FString UTheatreRouteGroupService::PreviewKeyOf(const FTheatreRouteGroupMember& M) const
{
	const UTheatreShots* Shot = BoundShot.Get();
	const UTheatreRouteTake* Own = Shot ? TheatreRoute::FindTakeByPath(Shot, M.TakePath) : nullptr;
	if (!Own)
	{
		return FString();
	}
	// Every take of every prim this one waits for, transitively (a superset of the takes its syncs name: an unrelated take of a leader
	// costs at most one extra preview; a missed one would leave a stale number on screen).
	TArray<TheatreRouteGroup::FPreviewKeyTake> Leaders;
	TSet<FString> Seen = { M.PrimPath };
	TArray<FString> Frontier = Own->GetDependsOnPrims();
	while (Frontier.Num() > 0)
	{
		const FString Prim = Frontier.Pop();
		bool bAlready = false;
		Seen.Add(Prim, &bAlready);
		if (bAlready)
		{
			continue;
		}
		for (const UTheatreRouteTake* Take : Shot->GetRouteTakesForPrim(Prim))
		{
			if (Take)
			{
				Leaders.Add(RgsKeyTake(*Take));
				Frontier.Append(Take->GetDependsOnPrims());
			}
		}
	}
	return TheatreRouteGroup::PreviewInputKey(RgsKeyTake(*Own), Leaders);
}

TMap<FString, TArray<FString>> UTheatreRouteGroupService::MemberLeadersOf() const
{
	TMap<FString, TArray<FString>> Out;
	const UTheatreShots* Shot = BoundShot.Get();
	// Doc 98 G1: every read prim (selected or observed) orders the round, so an observed leader is solved before its selected follower.
	for (const FString& Follower : ReadPrims())
	{
		const FTheatreRouteGroupMember* M = FindRead(Follower);
		const UTheatreRouteTake* Take = (Shot && M) ? TheatreRoute::FindTakeByPath(Shot, M->TakePath) : nullptr;
		if (!Take)
		{
			continue;
		}
		TArray<FString> Leaders;
		for (const FString& Prim : Take->GetDependsOnPrims())
		{
			if (Prim != Follower && FindRead(Prim))
			{
				Leaders.AddUnique(Prim);
			}
		}
		if (Leaders.Num() > 0)
		{
			Out.Add(Follower, MoveTemp(Leaders));
		}
	}
	return Out;
}

void UTheatreRouteGroupService::SchedulePreviews()
{
	if (!IsActive() || !BoundShot.IsValid())
	{
		return;
	}
	const bool bEnabled = RgsPreviewEnabled();
	bool bAnyPending = false;
	ForEachRead([this, bEnabled, &bAnyPending](FTheatreRouteGroupMember& M)
	{
		const bool bWasPending = M.bPreviewPending;
		if (!bEnabled || !RgsPreviewable(M))
		{
			M.bPreviewPending = false;
		}
		else
		{
			const bool bCurrent = M.View.bHasPreview && !M.PreviewKey.IsEmpty() && M.PreviewKey == PreviewKeyOf(M) && !PreviewForced.Contains(M.PrimPath);
			M.bPreviewPending = !bCurrent;
			if (bCurrent)
			{
				M.View.bPreviewStale = false; // re-read with nothing changed: the carried numbers are this read's numbers
			}
		}
		bAnyPending |= M.bPreviewPending;
		bDirty |= bWasPending != M.bPreviewPending;
	});
	if (!bAnyPending)
	{
		return;
	}
	// Debounced (the tray's rule): every new read / edit pushes the round back; a round already running is re-planned from the start (its
	// up-to-date members are skipped by key, so nothing is solved twice).
	if (Round.bActive)
	{
		FinishPreviewRound(/*bSuperseded*/ PreviewQueue.Num() > 0);
		PreviewQueue.Reset();
	}
	bPreviewDue = true;
	PreviewDueTime = FPlatformTime::Seconds() + RgsPreviewDebounceSeconds();
}

void UTheatreRouteGroupService::TickPreviews()
{
	if (!bPreviewDue && PreviewQueue.Num() == 0 && !Round.bActive)
	{
		return;
	}
	// Never ahead of a read / write of ours or the tray's, never during a drag, a transaction or a bake / Play / Record. A preview is
	// NOT one of CanEditNow's conditions: editing is never held up by a round (at most by the one Python call running this tick).
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (bPreviewInFlight || bReadInFlight || ReadQueue.Num() > 0 || bAwaitingWrite || !Edit || Edit->IsBusy() || RgsIsMouseDown()
		|| GUndo != nullptr || GIsTransacting || TheatreGenAnim::Edit::IsLocked(nullptr))
	{
		return;
	}
	if (bPreviewDue)
	{
		if (FPlatformTime::Seconds() < PreviewDueTime)
		{
			return;
		}
		bPreviewDue = false;
		// Leaders first (doc 94 5.1): their previews land before their followers are solved, and a leader whose numbers moved forces its
		// followers. The UI leader breaks ties (OrderCast's "selected" slot).
		PreviewQueue = TheatreRouteButtons::OrderCast(ReadPrims(), Selection.Leader, MemberLeadersOf());
		Round = FPreviewRoundStats();
		Round.bActive = true;
		Round.StartSeconds = FPlatformTime::Seconds();
	}
	while (PreviewQueue.Num() > 0)
	{
		const FString Prim = PreviewQueue[0];
		PreviewQueue.RemoveAt(0);
		FTheatreRouteGroupMember* M = FindReadMutable(Prim);
		if (!M)
		{
			continue;
		}
		if (!RgsPreviewEnabled() || !RgsPreviewable(*M))
		{
			M->bPreviewPending = false;
			PreviewForced.Remove(Prim);
			bDirty = true;
			continue;
		}
		const FString Key = PreviewKeyOf(*M);
		const bool bForced = PreviewForced.Remove(Prim) > 0;
		if (!bForced && M->View.bHasPreview && !M->View.bPreviewStale && Key == M->PreviewKey)
		{
			if (M->bPreviewPending)
			{
				M->bPreviewPending = false;
				bDirty = true;
			}
			++Round.UpToDate;
			continue;
		}
		RunMemberPreview(Prim, Key); // ONE per tick
		return;
	}
	FinishPreviewRound(/*bSuperseded*/ false);
}

void UTheatreRouteGroupService::RunMemberPreview(const FString& PrimPath, const FString& Key)
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	const FTheatreRouteGroupMember* M = FindRead(PrimPath);
	if (!M || !ResolveContext(Shot, StagePath, ShotId) || Shot != BoundShot.Get())
	{
		return;
	}
	const FString TakePath = M->TakePath;
	bPreviewInFlight = true;
	TWeakObjectPtr<UTheatreRouteGroupService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, PrimPath, TakePath, Key, StagePath, ShotId](bool /*bWasDeferred*/)
	{
		UTheatreRouteGroupService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		Self->bPreviewInFlight = false;
		FTheatreRouteGroupMember* Member = Self->FindReadMutable(PrimPath);
		if (!Self->IsActive() || !Member || Member->TakePath != TakePath || !Member->View.bValid)
		{
			return; // superseded while queued (the selection, the take or the read changed): the next round decides
		}
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		// The SAME entry point as the tray's preview and AcceptRowVault: the leader's number (recorded when it plays FRESH, else its own
		// plan, "plan, not recorded") is resolved inside it by theatre_py (querylib/_route_sync_preview.py, doc 94 5.4) - not here.
		check(GUndo == nullptr && !GIsTransacting);
		const double T0 = FPlatformTime::Seconds();
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.preview_route_take_solve"), Kwargs, Result, PyError);
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		const TSharedPtr<FJsonObject> Root = bOk ? RgsAsObject(Result) : nullptr;

		FString Entry;
		int32 LeaderPreviews = 0;
		int32 LeaderCacheHits = 0;
		if (Root.IsValid())
		{
			UTheatreRouteEditService::MergeSolvePreview(Root, Member->View);
			Entry = FString::Printf(TEXT("%s %.0f ms%s"), *Member->DisplayName, Ms,
				Member->View.bPreviewOk ? TEXT("") : *FString::Printf(TEXT(" (no prediction: %s)"), *Member->View.PreviewMessage));
			const TSharedPtr<FJsonObject>* SyncStats = nullptr;
			if (Root->TryGetObjectField(TEXT("sync_stats"), SyncStats) && SyncStats && SyncStats->IsValid())
			{
				double Count = 0.0;
				LeaderPreviews = (*SyncStats)->TryGetNumberField(TEXT("leader_previews"), Count) ? static_cast<int32>(Count) : 0;
				Count = 0.0;
				LeaderCacheHits = (*SyncStats)->TryGetNumberField(TEXT("leader_cache_hits"), Count) ? static_cast<int32>(Count) : 0;
			}
		}
		else
		{
			const FString Message = RgsExtractRefusal(PyError);
			UTheatreRouteEditService::ClearSolvePreview(Member->View);
			Member->View.PreviewMessage = FString::Printf(TEXT("Path prediction unavailable: %s"), *Message);
			Entry = FString::Printf(TEXT("%s FAILED %.0f ms: %s"), *Member->DisplayName, Ms, *Message);
		}

		const FString Signature = TheatreRouteGroup::PreviewSignature(Member->View);
		const bool bNumbersMoved = Signature != Member->PreviewSignature;
		Member->PreviewSignature = Signature;
		Member->PreviewKey = Key;
		// A read that landed while this ran may already have moved the key: then it is still "predicting..." and the next round re-solves.
		Member->bPreviewPending = Self->PreviewKeyOf(*Member) != Key;
		if (bNumbersMoved)
		{
			// Followers re-time against these numbers: every member waiting for this one (transitively) is solved again, this round.
			const TArray<FString> Waiting = TheatreRouteGroup::MembersWaitingFor(PrimPath, Self->MemberLeadersOf());
			for (const FString& Follower : Waiting)
			{
				Self->PreviewForced.Add(Follower);
				if (Self->Round.bActive && !Self->PreviewQueue.Contains(Follower))
				{
					Self->PreviewQueue.Add(Follower);
				}
				if (FTheatreRouteGroupMember* F = Self->FindReadMutable(Follower))
				{
					F->bPreviewPending = RgsPreviewable(*F);
				}
			}
			if (Waiting.Num() > 0)
			{
				Entry += FString::Printf(TEXT(" -> re-solves %s"), *FString::JoinBy(Waiting, TEXT(", "), [](const FString& P) { return RgsLastSegment(P); }));
			}
		}
		else
		{
			Entry += TEXT(" (numbers unchanged)");
		}
		if (Self->Round.bActive) // a round superseded while this ran has already logged its line
		{
			Self->Round.PythonMs += Ms;
			Self->Round.LeaderPreviews += LeaderPreviews;
			Self->Round.LeaderCacheHits += LeaderCacheHits;
			Self->Round.Entries.Add(MoveTemp(Entry));
		}
		Self->bDirty = true;
	});
}

void UTheatreRouteGroupService::FinishPreviewRound(bool bSuperseded)
{
	if (!Round.bActive)
	{
		return;
	}
	Round.bActive = false;
	if (Round.Entries.Num() == 0 && Round.UpToDate == 0 && !bSuperseded)
	{
		return;
	}
	// THE one line per round (doc 94 17d): who was solved and how long each took, who was already up to date, the round's wall time and
	// the Python share, and the leader plans theatre_py solved / reused inside the followers' calls.
	UE_LOG(LogTheatreRouteGroup, Log, TEXT("together: preview round%s: %d solved [%s], %d up to date, %.0f ms total (%.0f ms in Python; leader plans inside: %d solved, %d cached)"),
		bSuperseded ? TEXT(" SUPERSEDED (an edit / read landed; re-planned)") : TEXT(""), Round.Entries.Num(), *FString::Join(Round.Entries, TEXT("; ")),
		Round.UpToDate, (FPlatformTime::Seconds() - Round.StartSeconds) * 1000.0, Round.PythonMs, Round.LeaderPreviews, Round.LeaderCacheHits);
	bDirty = true;
}

#undef LOCTEXT_NAMESPACE
