// Copyright Mihira Visual Labs Pvt Ltd.

// =====================================================================================
// Console twins of the choreoGRAPH tray's Follows pills (doc 101 prop convoy, doc 102 follow camera). Each runs the SAME service
// function the pill runs (UTheatreRouteEditService::SubmitPropFollow / SubmitRemovePropFollow / SubmitCameraFollow /
// SubmitClearCameraFollow / SubmitCaptureCameraFollowOffset): one edit, applied now, one Ctrl+Z, refusals shown in the tray and as a toast.
// The take edited is the one the prim's tab, Play and Record use (UTheatreRouteEditService::GetChosenTakeForPrim). choreoGRAPH must be
// open. A prim is named by its full prim path or a cast member's name (case-insensitive).
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"

#include "Editor.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "TheatreBlockingFollowConsole"

namespace
{
	/** A prim from a console word: a full prim path as given, else the cast member whose display name matches (case-insensitive). */
	FString FollowConsolePrim(const FString& Word)
	{
		if (Word.StartsWith(TEXT("/")))
		{
			return Word;
		}
		if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			for (const FString& Prim : Mode->GetCast())
			{
				if (FTheatreBlockingMode::GetPrimDisplayName(Prim).Equals(Word, ESearchCase::IgnoreCase))
				{
					return Prim;
				}
			}
		}
		return FString();
	}

	/** The prim's chosen Route take (its tab's), or empty with a warning logged. */
	FString FollowConsoleTake(const FString& Word, const TCHAR* Usage, FString& OutPrim)
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
		OutPrim = FollowConsolePrim(Word);
		const FString Take = (Shot && Edit && !OutPrim.IsEmpty()) ? Edit->GetChosenTakeForPrim(Shot, OutPrim) : FString();
		if (Take.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: %s is not in the cast or has no Route take - nothing changed (%s)"), *Word, Usage);
		}
		return Take;
	}

	bool FollowConsoleNumber(const FString& Text, double& Out)
	{
		const FString T = Text.TrimStartAndEnd();
		if (T.IsEmpty() || !T.IsNumeric())
		{
			return false;
		}
		Out = FCString::Atod(*T);
		return true;
	}

	const TCHAR* GFollowSetUsage = TEXT("usage: Theatre.Blocking.Follow.Set <follower> <leader> <spacing|delay> <value> [lateral_cm] (choreoGRAPH open)");
	const TCHAR* GFollowClearUsage = TEXT("usage: Theatre.Blocking.Follow.Clear <follower> (choreoGRAPH open)");
	const TCHAR* GCamFollowSetUsage = TEXT("usage: Theatre.Blocking.CamFollow.Set <camera> <vehicle> [lag_seconds] [pitchroll 0|1] (choreoGRAPH open)");
	const TCHAR* GCamFollowCaptureUsage = TEXT("usage: Theatre.Blocking.CamFollow.Capture <camera> [vehicle] (choreoGRAPH open)");
	const TCHAR* GCamFollowClearUsage = TEXT("usage: Theatre.Blocking.CamFollow.Clear <camera> (choreoGRAPH open)");

	FAutoConsoleCommand GTheatreBlockingFollowSetCmd(
		TEXT("Theatre.Blocking.Follow.Set"),
		TEXT("choreoGRAPH (must be open): what a prop tab's Follows pill does (doc 101 convoy): Theatre.Blocking.Follow.Set <follower> <leader> <spacing|delay> <value> [lateral_cm] - ")
		TEXT("the follower prop drives along the leader prop's recorded path, <value> cm (spacing) or seconds (delay) behind it, lateral_cm to the right (- = left; omitted = kept). One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			const FString Mode = Args.Num() >= 4 ? Args[2].ToLower() : FString();
			double Value = 0.0;
			double Lateral = 0.0;
			if (!FTheatreBlockingMode::IsActive() || !Edit || (Args.Num() != 4 && Args.Num() != 5) || (Mode != TEXT("spacing") && Mode != TEXT("delay"))
				|| !FollowConsoleNumber(Args[3], Value) || (Args.Num() == 5 && !FollowConsoleNumber(Args[4], Lateral)))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: %s"), GFollowSetUsage);
				return;
			}
			FString Follower;
			const FString Take = FollowConsoleTake(Args[0], GFollowSetUsage, Follower);
			const FString Leader = FollowConsolePrim(Args[1]);
			if (Take.IsEmpty())
			{
				return;
			}
			if (Leader.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: leader %s is not in the cast (give its full prim path) - nothing changed"), *Args[1]);
				return;
			}
			const bool bDelay = Mode == TEXT("delay");
			UE_LOG(LogTemp, Display, TEXT("[blocking] follow: %s follows %s, %s %s%s"), *Follower, *Leader, *Mode, *Args[3],
				Args.Num() == 5 ? *FString::Printf(TEXT(", lateral %s cm"), *Args[4]) : TEXT(""));
			Edit->SubmitPropFollow(Take, Leader, bDelay ? TOptional<double>() : TOptional<double>(Value), bDelay ? TOptional<double>(Value) : TOptional<double>(),
				Args.Num() == 5 ? TOptional<double>(Lateral) : TOptional<double>(),
				FText::Format(LOCTEXT("ConsoleFollowSet", "{0} follows {1} (console)"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Follower)),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Leader))));
		}));

	FAutoConsoleCommand GTheatreBlockingFollowClearCmd(
		TEXT("Theatre.Blocking.Follow.Clear"),
		TEXT("choreoGRAPH (must be open): a prop tab's Follows pill set to Not following (doc 101): Theatre.Blocking.Follow.Clear <follower>. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() != 1)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: %s"), GFollowClearUsage);
				return;
			}
			FString Follower;
			const FString Take = FollowConsoleTake(Args[0], GFollowClearUsage, Follower);
			if (!Take.IsEmpty())
			{
				Edit->SubmitRemovePropFollow(Take, FText::Format(LOCTEXT("ConsoleFollowClear", "{0} stops following (console)"),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Follower))));
			}
		}));

	FAutoConsoleCommand GTheatreBlockingCamFollowSetCmd(
		TEXT("Theatre.Blocking.CamFollow.Set"),
		TEXT("choreoGRAPH (must be open): what a camera tab's Follows pill does (doc 102 follow camera): Theatre.Blocking.CamFollow.Set <camera> <vehicle> [lag_seconds] [pitchroll 0|1] - ")
		TEXT("the camera rides with the vehicle prop's recording, looking at it. The offset is kept (a new follow starts 800 cm behind, 250 cm up; set it with CamFollow.Capture). ")
		TEXT("An omitted lag / pitchroll (and the aim offset) is kept when the camera's tab is the one open, else rigid / heading only / the vehicle's pivot. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			double Lag = 0.0;
			const bool bArgsOk = Args.Num() >= 2 && Args.Num() <= 4
				&& (Args.Num() < 3 || FollowConsoleNumber(Args[2], Lag))
				&& (Args.Num() < 4 || Args[3] == TEXT("0") || Args[3] == TEXT("1"));
			if (!FTheatreBlockingMode::IsActive() || !Edit || !bArgsOk)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: %s"), GCamFollowSetUsage);
				return;
			}
			FString Camera;
			const FString Take = FollowConsoleTake(Args[0], GCamFollowSetUsage, Camera);
			const FString Vehicle = FollowConsolePrim(Args[1]);
			if (Take.IsEmpty())
			{
				return;
			}
			if (Vehicle.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: vehicle %s is not in the cast (give its full prim path) - nothing changed"), *Args[1]);
				return;
			}
			Edit->SubmitCameraFollow(Take, Vehicle, Args.Num() >= 3 ? TOptional<double>(Lag) : TOptional<double>(),
				Args.Num() >= 4 ? TOptional<bool>(Args[3] == TEXT("1")) : TOptional<bool>(),
				FText::Format(LOCTEXT("ConsoleCamFollowSet", "{0} follows {1} (console)"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Camera)),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Vehicle))));
		}));

	FAutoConsoleCommand GTheatreBlockingCamFollowCaptureCmd(
		TEXT("Theatre.Blocking.CamFollow.Capture"),
		TEXT("choreoGRAPH (must be open): a camera tab's Capture offset (doc 102): Theatre.Blocking.CamFollow.Capture <camera> [vehicle] - the follow offset becomes where the camera stands now, ")
		TEXT("at the frame the viewport shows, relative to the vehicle's RECORDING there (record the vehicle first). [vehicle] starts / changes the follow too. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() < 1 || Args.Num() > 2)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: %s"), GCamFollowCaptureUsage);
				return;
			}
			FString Camera;
			const FString Take = FollowConsoleTake(Args[0], GCamFollowCaptureUsage, Camera);
			const FString Vehicle = Args.Num() == 2 ? FollowConsolePrim(Args[1]) : FString();
			if (Take.IsEmpty())
			{
				return;
			}
			if (Args.Num() == 2 && Vehicle.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: vehicle %s is not in the cast (give its full prim path) - nothing changed"), *Args[1]);
				return;
			}
			Edit->SubmitCaptureCameraFollowOffset(Take, Vehicle, FText::Format(LOCTEXT("ConsoleCamFollowCapture", "Capture follow offset of {0} (console)"),
				FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Camera))));
		}));

	FAutoConsoleCommand GTheatreBlockingCamFollowClearCmd(
		TEXT("Theatre.Blocking.CamFollow.Clear"),
		TEXT("choreoGRAPH (must be open): a camera tab's Clear (doc 102): Theatre.Blocking.CamFollow.Clear <camera> - the camera stops following (its START keeps aiming at the vehicle). One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() != 1)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] follow: %s"), GCamFollowClearUsage);
				return;
			}
			FString Camera;
			const FString Take = FollowConsoleTake(Args[0], GCamFollowClearUsage, Camera);
			if (!Take.IsEmpty())
			{
				Edit->SubmitClearCameraFollow(Take, FText::Format(LOCTEXT("ConsoleCamFollowClear", "{0} stops following (console)"),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Camera))));
			}
		}));

	// ---- 2026-11-04: twins of the camera tab's Ground clearance pill and the prop tab's Bank into turns toggle ----
	const TCHAR* GCamClearanceUsage = TEXT("usage: Theatre.Blocking.CamClearance <camera> <cm|off> (choreoGRAPH open)");
	const TCHAR* GBankUsage = TEXT("usage: Theatre.Blocking.Bank <prop> <strength|off> (choreoGRAPH open)");

	/** "off" = 0, else a number >= 0. */
	bool FollowConsoleAmountOrOff(const FString& Text, double& Out)
	{
		if (Text.TrimStartAndEnd().Equals(TEXT("off"), ESearchCase::IgnoreCase))
		{
			Out = 0.0;
			return true;
		}
		return FollowConsoleNumber(Text, Out) && Out >= 0.0;
	}

	FAutoConsoleCommand GTheatreBlockingCamClearanceCmd(
		TEXT("Theatre.Blocking.CamClearance"),
		TEXT("choreoGRAPH (must be open): what a camera tab's Ground clearance pill does: Theatre.Blocking.CamClearance <camera> <cm|off> - every frame the camera is kept ")
		TEXT("at least <cm> above the environment's ground under it (50 by default on every camera take), rising smoothly and still aiming at its target; off (or 0) lets it ")
		TEXT("go where its marks / follow put it. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			double Cm = 0.0;
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() != 2 || !FollowConsoleAmountOrOff(Args[1], Cm))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] clearance: %s"), GCamClearanceUsage);
				return;
			}
			FString Camera;
			const FString Take = FollowConsoleTake(Args[0], GCamClearanceUsage, Camera);
			if (!Take.IsEmpty())
			{
				UE_LOG(LogTemp, Display, TEXT("[blocking] clearance: %s kept %s above the ground"), *Camera, Cm > 0.0 ? *FString::Printf(TEXT("%g cm"), Cm) : TEXT("nothing (off)"));
				Edit->SubmitCameraClearance(Take, Cm, FText::Format(LOCTEXT("ConsoleCamClearance", "{0} ground clearance {1} (console)"),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Camera)), FText::FromString(Args[1])));
			}
		}));

	FAutoConsoleCommand GTheatreBlockingBankCmd(
		TEXT("Theatre.Blocking.Bank"),
		TEXT("choreoGRAPH (must be open): what a prop tab's Bank into turns toggle does: Theatre.Blocking.Bank <prop> <strength|off> - the prop leans into its turns like ")
		TEXT("a bike (1 = the physical lean, at most 45 deg), about the line its wheels touch the ground on; off (or 0) keeps it upright. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			double Strength = 0.0;
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() != 2 || !FollowConsoleAmountOrOff(Args[1], Strength))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] bank: %s"), GBankUsage);
				return;
			}
			FString Prop;
			const FString Take = FollowConsoleTake(Args[0], GBankUsage, Prop);
			if (!Take.IsEmpty())
			{
				UE_LOG(LogTemp, Display, TEXT("[blocking] bank: %s strength %g"), *Prop, Strength);
				Edit->SubmitPropBank(Take, Strength, FText::Format(LOCTEXT("ConsoleBank", "{0} bank into turns {1} (console)"),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Prop)), FText::FromString(Args[1])));
			}
		}));

	// ---- 2026-11-17: twin of a prop card's "offset" field ----
	const TCHAR* GFaceOffsetUsage = TEXT("usage: Theatre.Blocking.FaceOffset <prop> <mark> <yaw> <pitch> <roll> | <prop> <mark> off (choreoGRAPH open)");

	FAutoConsoleCommand GTheatreBlockingFaceOffsetCmd(
		TEXT("Theatre.Blocking.FaceOffset"),
		TEXT("choreoGRAPH (must be open): what a prop card's offset field does: Theatre.Blocking.FaceOffset <prop> <mark> <yaw> <pitch> <roll> - degrees layered on ")
		TEXT("how the prop faces on the leg into <mark> (its heading under faceTravel, its own rotation under fixed): yaw + turns it right (a drift / crab angle), ")
		TEXT("pitch + nose up, roll + right side down, about the prop's own axes. 'off' (or 0 0 0) clears it. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			FVector YawPitchRoll = FVector::ZeroVector;
			const bool bOff = Args.Num() == 3 && Args[2].TrimStartAndEnd().Equals(TEXT("off"), ESearchCase::IgnoreCase);
			const bool bValues = Args.Num() == 5 && FollowConsoleNumber(Args[2], YawPitchRoll.X) && FollowConsoleNumber(Args[3], YawPitchRoll.Y)
				&& FollowConsoleNumber(Args[4], YawPitchRoll.Z);
			if (!FTheatreBlockingMode::IsActive() || !Edit || !(bOff || bValues))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] face offset: %s"), GFaceOffsetUsage);
				return;
			}
			FString Prop;
			const FString Take = FollowConsoleTake(Args[0], GFaceOffsetUsage, Prop);
			if (!Take.IsEmpty())
			{
				UE_LOG(LogTemp, Display, TEXT("[blocking] face offset: %s %s yaw %g pitch %g roll %g"), *Prop, *Args[1], YawPitchRoll.X, YawPitchRoll.Y, YawPitchRoll.Z);
				Edit->SubmitPropFaceOffset(Take, Args[1], YawPitchRoll, FText::Format(LOCTEXT("ConsoleFaceOffset", "{0} offset into {1} (console)"),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Prop)), FText::FromString(Args[1])));
			}
		}));
}

#undef LOCTEXT_NAMESPACE
