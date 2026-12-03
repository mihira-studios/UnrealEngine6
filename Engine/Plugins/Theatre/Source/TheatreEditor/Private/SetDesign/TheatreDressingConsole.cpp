// Copyright Mihira Visual Labs Pvt Ltd.

// Console twins of the set dressing panel (brief 138, lane A2). They act on the open scene's stage, exactly like the
// panel's buttons; unattended runs drive them with `py unreal.SystemLibrary.execute_console_command(...)` or ExecCmds.
//   Theatre.Dressing.Seed <research_json_path> [x y z] [yaw]
//   Theatre.Dressing.Accept | Reject | Retry | Close | Refresh
//   Theatre.Dressing.Hover <entry_id|none>
//   Theatre.Dressing.Dump

#include "SetDesign/TheatreDressingProposal.h"
#include "SetDesign/TheatreDressingChat.h"
#include "SetDesign/TheatreGhostLook.h"

#include "Async/Async.h"
#include "CollisionQueryParams.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/World.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "ITheatreViewportService.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "TheatreDressingChat"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreDressingConsole, Log, All);

namespace TheatreDressingConsole
{
	UTheatreDressingProposalService* Service()
	{
		UTheatreDressingProposalService* S = UTheatreDressingProposalService::Get();
		if (!S)
		{
			UE_LOG(LogTheatreDressingConsole, Warning, TEXT("set dressing service is not available (no editor)"));
		}
		return S;
	}

	/**
	 * A spot on the ground in front of the active viewport camera: the first hit of the camera's forward ray (50 m), else
	 * where that ray meets z = 0, else the origin. The row yaw is NOT derived from the camera (Python owns what the row's
	 * yaw means); it stays 0 unless given.
	 */
	FVector DefaultSpot()
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		bool bHaveView = false;
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			bHaveView = VS->GetViewTransform(Location, Rotation);
		}
		if (!bHaveView)
		{
			if (FEditorViewportClient* Client = TheatreGhostLook::FindViewportClient())
			{
				Location = Client->GetViewLocation();
				Rotation = Client->GetViewRotation();
				bHaveView = true;
			}
		}
		if (!bHaveView)
		{
			return FVector::ZeroVector;
		}
		const FVector Forward = Rotation.Vector();
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (World)
		{
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(TheatreDressingSeedSpot), /*bTraceComplex*/ true);
			if (World->LineTraceSingleByChannel(Hit, Location, Location + Forward * 5000.0, ECC_Visibility, Params))
			{
				return Hit.ImpactPoint;
			}
		}
		if (Forward.Z < -0.05)
		{
			const double T = -Location.Z / Forward.Z;
			if (T > 0.0 && T < 20000.0)
			{
				return Location + Forward * T;
			}
		}
		return FVector::ZeroVector;
	}

	void Seed(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogTheatreDressingConsole, Warning, TEXT("usage: Theatre.Dressing.Seed <research_json_path> [x y z] [yaw]"));
			return;
		}
		UTheatreDressingProposalService* S = Service();
		if (!S)
		{
			return;
		}
		TOptional<FVector> Origin;
		double Yaw = 0.0;
		if (Args.Num() >= 4)
		{
			Origin = FVector(FCString::Atod(*Args[1]), FCString::Atod(*Args[2]), FCString::Atod(*Args[3]));
			if (Args.Num() >= 5)
			{
				Yaw = FCString::Atod(*Args[4]);
			}
		}
		else
		{
			Origin = DefaultSpot();
			if (Args.Num() == 2)
			{
				Yaw = FCString::Atod(*Args[1]);
			}
		}
		UE_LOG(LogTheatreDressingConsole, Log, TEXT("Theatre.Dressing.Seed %s at %s yaw %.1f"), *Args[0], *Origin.GetValue().ToString(), Yaw);
		S->Seed(Args[0].TrimQuotes(), Origin, Yaw);
	}

	FAutoConsoleCommand CmdSeed(
		TEXT("Theatre.Dressing.Seed"),
		TEXT("Seed the set dressing proposal from a research JSON: <research_json_path> [x y z] [yaw]. No location = on the ground in front of the viewport camera."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Seed));

	FAutoConsoleCommand CmdAccept(
		TEXT("Theatre.Dressing.Accept"),
		TEXT("Accept the open set dressing proposal: every proposed item placed in master in ONE undo step, then catalog registration."),
		FConsoleCommandDelegate::CreateLambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->Accept(); } }));

	FAutoConsoleCommand CmdReject(
		TEXT("Theatre.Dressing.Reject"),
		TEXT("Reject the open set dressing proposal (nothing is written)."),
		FConsoleCommandDelegate::CreateLambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->Reject(); } }));

	FAutoConsoleCommand CmdRetry(
		TEXT("Theatre.Dressing.Retry"),
		TEXT("Retry the catalog registration of the accepted set dressing (same registration key: no duplicates)."),
		FConsoleCommandDelegate::CreateLambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->RetryRegistration(); } }));

	FAutoConsoleCommand CmdClose(
		TEXT("Theatre.Dressing.Close"),
		TEXT("Close the card of the accepted set dressing proposal (the panel's Close; only once registration has finished)."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (UTheatreDressingProposalService* S = Service())
			{
				if (!S->CanDismiss())
				{
					UE_LOG(LogTheatreDressingConsole, Warning, TEXT("nothing to close: the proposal is not accepted, or its registration is still running"));
					return;
				}
				S->Dismiss();
			}
		}));

	FAutoConsoleCommand CmdRefresh(
		TEXT("Theatre.Dressing.Refresh"),
		TEXT("Re-read the set dressing proposal from Python now."),
		FConsoleCommandDelegate::CreateLambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->RequestRefresh(); } }));

	FAutoConsoleCommand CmdHover(
		TEXT("Theatre.Dressing.Hover"),
		TEXT("Hover a dressing ghost as the mouse would (label + highlight): <entry_id|none>. Held until 'none'."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (UTheatreDressingProposalService* S = Service())
			{
				S->SetConsoleHover(Args.Num() > 0 ? Args[0] : FString(TEXT("none")));
				UE_LOG(LogTheatreDressingConsole, Log, TEXT("hovered '%s', label '%s'"), *S->GetHoveredEntry(), *TheatreGhostLook::GetVisibleLabel());
			}
		}));

	FAutoConsoleCommand CmdDump(
		TEXT("Theatre.Dressing.Dump"),
		TEXT("Log the set dressing view and each ghost's component world bounds."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (UTheatreDressingProposalService* S = Service())
			{
				UE_LOG(LogTheatreDressingConsole, Log, TEXT("DRESSING DUMP %s"), *S->Describe());
				UE_LOG(LogTheatreDressingConsole, Log, TEXT("DRESSING UNDO %s"), *UTheatreDressingProposalLibrary::DescribeUndoBuffer());
			}
		}));
}

// ── "Build my set" from the chat (TheatreDressingChat.h) ─────────────────────────────────────────────────────────────

namespace TheatreDressingChat
{
	namespace
	{
		/** The one open offer: a newer list replaces it. */
		TWeakPtr<SNotificationItem> GOpenOffer;

		void CloseOffer(SNotificationItem::ECompletionState State)
		{
			if (const TSharedPtr<SNotificationItem> Item = GOpenOffer.Pin())
			{
				Item->SetCompletionState(State);
				Item->ExpireAndFadeout();
			}
			GOpenOffer.Reset();
		}

		void PostFailure(const FText& Message)
		{
			FNotificationInfo Info(Message);
			Info.ExpireDuration = 10.f;
			Info.bUseSuccessFailIcons = true;
			if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(SNotificationItem::CS_Fail);
			}
		}

		/** Saved/TheatreDressing/research_<UTC>.json, absolute; empty on failure. */
		FString WriteResearch(const TSharedRef<FJsonObject>& Research)
		{
			FString Json;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
			if (!FJsonSerializer::Serialize(Research, Writer))
			{
				return FString();
			}
			const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TheatreDressing"));
			const FString Path = Dir / FString::Printf(TEXT("research_%s.json"), *FDateTime::UtcNow().ToString(TEXT("%Y%m%d_%H%M%S")));
			return FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? Path : FString();
		}

		void DressIt(const FString& ResearchPath)
		{
			CloseOffer(SNotificationItem::CS_Success);
			UTheatreDressingProposalService* S = TheatreDressingConsole::Service();
			if (!S)
			{
				return;
			}
			const FVector Spot = TheatreDressingConsole::DefaultSpot();
			UE_LOG(LogTheatreDressingConsole, Log, TEXT("chat Dress it: seeding %s at %s"), *ResearchPath, *Spot.ToString());
			S->Seed(ResearchPath, Spot, 0.0);
		}

		void OfferOnGameThread(const TSharedPtr<FJsonObject>& Event)
		{
			const TSharedPtr<FJsonObject>* Research = nullptr;
			if (!Event.IsValid() || !Event->TryGetObjectField(TEXT("research"), Research) || !Research || !Research->IsValid())
			{
				UE_LOG(LogTheatreDressingConsole, Warning, TEXT("dressing_list event without a research object; ignored"));
				PostFailure(LOCTEXT("NoResearch", "SetDesg sent a set dressing list Theatre can't read. Ask again."));
				return;
			}
			const FString Path = WriteResearch(Research->ToSharedRef());
			if (Path.IsEmpty())
			{
				PostFailure(LOCTEXT("WriteFailed", "Couldn't save SetDesg's set dressing list under Saved/TheatreDressing. Ask again."));
				return;
			}
			FString Summary;
			Event->TryGetStringField(TEXT("text"), Summary);
			if (Summary.IsEmpty())
			{
				Summary = TEXT("SetDesg's set dressing list is ready.");
			}
			UE_LOG(LogTheatreDressingConsole, Log, TEXT("chat dressing list saved: %s (%s)"), *Path, *Summary);

			CloseOffer(SNotificationItem::CS_None);  // a newer list replaces an older open offer
			FNotificationInfo Info(FText::FromString(Summary));
			Info.SubText = LOCTEXT("OfferSub", "Dress it shows the props as ghost stand-ins in Set Design. Nothing is placed until you Accept there.");
			Info.bFireAndForget = false;
			Info.bUseLargeFont = false;
			Info.WidthOverride = 460.f;
			Info.ButtonDetails.Add(FNotificationButtonInfo(
				LOCTEXT("DressIt", "Dress it"),
				LOCTEXT("DressItTip", "Show the list as ghost stand-ins (Set Design), the same as Theatre.Dressing.Seed. Script props start building in Generate It."),
				FSimpleDelegate::CreateLambda([Path]() { DressIt(Path); }),
				SNotificationItem::CS_None));
			Info.ButtonDetails.Add(FNotificationButtonInfo(
				LOCTEXT("Cancel", "Cancel"),
				LOCTEXT("CancelTip", "Drop this list. Nothing is shown or placed. Ask SetDesg again to change it."),
				FSimpleDelegate::CreateLambda([]() { CloseOffer(SNotificationItem::CS_Fail); }),
				SNotificationItem::CS_None));
			GOpenOffer = FSlateNotificationManager::Get().AddNotification(Info);
		}
	}

	void OfferFromEvent(const TSharedPtr<FJsonObject>& Event)
	{
		if (IsInGameThread())
		{
			OfferOnGameThread(Event);
			return;
		}
		AsyncTask(ENamedThreads::GameThread, [Event]() { OfferOnGameThread(Event); });
	}
}

#undef LOCTEXT_NAMESPACE
