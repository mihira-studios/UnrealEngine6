// Copyright Mihira Visual Labs Pvt Ltd.

// Console twins of the set dressing panel (brief 138, lane A2). They act on the open scene's stage, exactly like the
// panel's buttons; unattended runs drive them with `py unreal.SystemLibrary.execute_console_command(...)` or ExecCmds.
//   Theatre.Dressing.Seed <research_json_path> [x y z] [yaw]
//   Theatre.Dressing.Accept | Reject | Retry | Close | Refresh
//   Theatre.Dressing.Hover <entry_id|none>
//   Theatre.Dressing.Dump

#include "SetDesign/TheatreDressingProposal.h"
#include "SetDesign/TheatreGhostLook.h"

#include "CollisionQueryParams.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "ITheatreViewportService.h"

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
