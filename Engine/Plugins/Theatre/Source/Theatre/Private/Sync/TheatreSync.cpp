// Copyright Mihira Visual Labs Pvt Ltd.

#include "Sync/TheatreSync.h"

#include "Sync/TheatreSyncRules.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Usd/TheatreSceneFormat.h"
#include "ITheatreAppCloseGuard.h"
#include "ITheatreViewportService.h"
#include "TheatreRenderChild.h"
#include "TheatreSky.h"
#include "TheatreStatics.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/IModularFeatures.h"
#include "Application/SlateApplicationBase.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/SWindow.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "IPythonScriptPlugin.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MessageDialog.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

#if USE_USD_SDK
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

#define LOCTEXT_NAMESPACE "TheatreSync"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSync, Log, All);

namespace TheatreSync
{
	namespace
	{
		using namespace TheatreSyncRules;

		constexpr const TCHAR* SyncDirName = TEXT(".theatre_sync");
		constexpr float PollSeconds = 2.0f;

		struct FSequenceState
		{
			FString SequenceDir;
			FString ExpectedUnit;
			bool bManaged = false;
			FDecision Decision;
			FCheckoutInfo Info;
			FString Message;
			// session.json
			FString SessionId;
			bool bSessionWritten = false;
			// what the close path did
			FString SavePrompt = TEXT("not_asked");
			bool bDepsWritten = false;
			// the checkout.json watcher
			FDateTime CheckoutStamp;
			int64 CheckoutSize = -2;
			bool bBrokenWhileOpen = false;
			FString BrokenMessage;
		};

		/** Writable only because of -TheatreDevNoLocks: Theatre must not touch this sequence's .theatre_sync/ at all. */
		bool IsDevOverridden(const FSequenceState& State)
		{
			return State.Decision.Reason == TEXT("dev_override");
		}

		TMap<FString, FSequenceState> GStates;	   // key: Key(SequenceDir)
		FString GCurrentKey;
		FString GMarkerSequenceDir, GMarkerSessionId;	 // -TheatreSessionMarker=
		FDelegateHandle GActorLoadedHandle;
		TMap<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle> GStageChangedHandles;
		FTSTicker::FDelegateHandle GPollTicker;
		FTSTicker::FDelegateHandle GPythonFlushTicker;
		FDelegateHandle GPreExitHandle;
		TArray<FString> GPendingPython;	   // payloads waiting for Python to initialise
		TSharedPtr<SWidget> GBadgeWidget;
		bool GBadgeMounted = false;
		TWeakPtr<IWindowTitleBar> GBadgeTitleBar;	 // set when the badge sits in the main window's title bar
		TMap<FString, double> GLastRefusalLog;

		FString Key(const FString& SequenceDir)
		{
			return NormaliseDir(FPaths::ConvertRelativePathToFull(SequenceDir)).ToLower();
		}

		FString SyncPath(const FString& SequenceDir, const FString& Relative)
		{
			return FPaths::Combine(SequenceDir, SyncDirName, Relative);
		}

		FString UtcNow()
		{
			return FDateTime::UtcNow().ToString(TEXT("%Y-%m-%dT%H:%M:%SZ"));
		}

		bool ReadText(const FString& Path, FString& Out)
		{
			return IFileManager::Get().FileExists(*Path) && FFileHelper::LoadFileToString(Out, *Path);
		}

		/** Write via a temp file and a replace, so a reader never sees half a file. */
		bool WriteAtomic(const FString& Path, const FString& Text)
		{
			const FString Tmp = Path + TEXT(".tmp");
			if (!FFileHelper::SaveStringToFile(Text, *Tmp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				return false;
			}
			return IFileManager::Get().Move(*Path, *Tmp, /*bReplace*/ true, /*bEvenIfReadOnly*/ false);
		}

		void Identity(FString& OutSub, FString& OutMachineId)
		{
			OutSub = FPlatformMisc::GetEnvironmentVariable(EnvSub()).TrimStartAndEnd();
			OutMachineId = FPlatformMisc::GetEnvironmentVariable(EnvMachineId()).TrimStartAndEnd();
		}

		int32 TheatreBuild()
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
			return Plugin.IsValid() ? Plugin->GetDescriptor().Version : 0;
		}

		/** The sequence directory holding Path: the nearest ancestor D with D/master/{D}_master.usda (theatre_py
		 *  scene_format.find_sequence_dir). Empty when none. */
		FString FindSequenceDir(const FString& Path)
		{
			FString Dir = NormaliseDir(FPaths::ConvertRelativePathToFull(Path));
			if (!IFileManager::Get().DirectoryExists(*Dir))
			{
				Dir = FPaths::GetPath(Dir);
			}
			for (int32 Depth = 0; Depth < 8 && !Dir.IsEmpty(); ++Depth)
			{
				const FString Name = FPaths::GetCleanFilename(Dir);
				if (!Name.IsEmpty() && IFileManager::Get().FileExists(*FPaths::Combine(Dir, TEXT("master"), Name + TEXT("_master.usda"))))
				{
					return Dir;
				}
				const FString Parent = FPaths::GetPath(Dir);
				if (Parent == Dir)
				{
					break;
				}
				Dir = Parent;
			}
			return FString();
		}

		// --- processes ------------------------------------------------------------------------------------------

		uint64 SelfProcessStart()
		{
#if PLATFORM_WINDOWS
			FILETIME Created, Exited, Kernel, User;
			if (::GetProcessTimes(::GetCurrentProcess(), &Created, &Exited, &Kernel, &User))
			{
				return (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
			}
#endif
			return 0;
		}

		/** showsync windows_process_probe: alive only with the same pid AND creation time. */
		ELiveness ProbeProcess(int64 Pid, uint64 ProcessStart)
		{
#if PLATFORM_WINDOWS
			HANDLE Handle = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, static_cast<DWORD>(Pid));
			if (!Handle)
			{
				return ::GetLastError() == ERROR_INVALID_PARAMETER ? ELiveness::Dead : ELiveness::Unknown;
			}
			ELiveness Result = ELiveness::Unknown;
			DWORD Code = 0;
			FILETIME Created, Exited, Kernel, User;
			if (::GetExitCodeProcess(Handle, &Code))
			{
				if (Code != STILL_ACTIVE)
				{
					Result = ELiveness::Dead;
				}
				else if (::GetProcessTimes(Handle, &Created, &Exited, &Kernel, &User))
				{
					const uint64 Start = (static_cast<uint64>(Created.dwHighDateTime) << 32) | Created.dwLowDateTime;
					Result = Start == ProcessStart ? ELiveness::Alive : ELiveness::Dead;
				}
			}
			::CloseHandle(Handle);
			return Result;
#else
			return ELiveness::Unknown;
#endif
		}

		// --- the decision ---------------------------------------------------------------------------------------

		/** Decide from the files, now. */
		void Evaluate(FSequenceState& State)
		{
			const FString SyncDir = FPaths::Combine(State.SequenceDir, SyncDirName);
			State.ExpectedUnit = ExpectedSceneUnit(State.SequenceDir);
			State.bManaged = IFileManager::Get().DirectoryExists(*SyncDir);
			FString Text;
			const bool bHasCheckout = State.bManaged && ReadText(SyncPath(State.SequenceDir, TEXT("checkout.json")), Text);
			FString Sub, MachineId;
			Identity(Sub, MachineId);
			State.Decision = DecideForSequence(State.bManaged, bHasCheckout ? &Text : nullptr, Sub, MachineId, State.ExpectedUnit);
			if (State.bManaged && !State.Decision.bWritable && IsDevLockOverride())
			{
				UE_LOG(LogTheatreSync, Warning, TEXT("%s: would open READ-ONLY (%s) - opened WRITABLE by -TheatreDevNoLocks. Nothing is written to .theatre_sync/; these edits are never checked in."),
					*State.SequenceDir, *State.Decision.Reason);
				State.Decision = FDecision{true, TEXT("dev_override")};
			}
			State.Info = bHasCheckout ? ReadCheckoutInfo(Text) : FCheckoutInfo();
			State.Message = State.Decision.bWritable ? FString() : Describe(State.Decision.Reason, State.Info, State.ExpectedUnit);
			const FString CheckoutPath = SyncPath(State.SequenceDir, TEXT("checkout.json"));
			State.CheckoutStamp = IFileManager::Get().GetTimeStamp(*CheckoutPath);
			State.CheckoutSize = IFileManager::Get().FileSize(*CheckoutPath);
		}

		/** session.json for this process (doc in TheatreSync.h). May turn the decision read-only (open_elsewhere). */
		void EnsureSession(FSequenceState& State)
		{
			if (!State.bManaged || State.bSessionWritten || IsDevOverridden(State))
			{
				return;	   // dev override: never tell the launcher about this session (no session.json, so no marker either)
			}
			const FString SessionPath = SyncPath(State.SequenceDir, TEXT("session.json"));
			const int64 SelfPid = static_cast<int64>(FPlatformProcess::GetCurrentProcessId());
			const uint64 SelfStart = SelfProcessStart();
			FString Existing;
			const bool bHasExisting = ReadText(SessionPath, Existing);
			FSessionRecord Old;
			const ESessionState OldState = DecideSession(bHasExisting ? &Existing : nullptr,
				[&State](const FString& Marker) { return IFileManager::Get().FileExists(*SyncPath(State.SequenceDir, Marker)); },
				[](int64 Pid, uint64 Start) { return ProbeProcess(Pid, Start); }, &Old);
			const bool bOurs = (OldState == ESessionState::Open) && Old.Pid == SelfPid && Old.ProcessStart == SelfStart;
			if (bOurs)
			{
				State.SessionId = Old.SessionId;
				State.bSessionWritten = true;
				return;
			}
			if (OldState == ESessionState::Open || (OldState == ESessionState::Unknown && Old.Pid > 0))
			{
				// Another live Theatre (or one we cannot rule out) has it: never two writers, never overwrite its record.
				State.Decision = FDecision{false, TEXT("open_elsewhere")};
				State.Message = Describe(State.Decision.Reason, State.Info, State.ExpectedUnit) + FString::Printf(TEXT(" (pid %lld)"), Old.Pid);
				UE_LOG(LogTheatreSync, Warning, TEXT("%s: session.json names a running Theatre (pid %lld, session %s): opening READ-ONLY."),
					*State.SequenceDir, Old.Pid, *Old.SessionId);
				return;
			}
			if (bHasExisting && OldState != ESessionState::Unknown && IsValidSessionId(Old.SessionId))
			{
				// Keep the previous session's record beside its marker (the launcher may still owe it a check-in / prompt).
				const FString Archive = SyncPath(State.SequenceDir, FString::Printf(TEXT("sessions/%s.session.json"), *Old.SessionId));
				IFileManager::Get().MakeDirectory(*FPaths::GetPath(Archive), true);
				FFileHelper::SaveStringToFile(Existing, *Archive, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
				UE_LOG(LogTheatreSync, Log, TEXT("%s: previous session %s was %s; its record is kept as %s."), *State.SequenceDir,
					*Old.SessionId, LexSessionState(OldState), *Archive);
			}
			else if (bHasExisting)
			{
				UE_LOG(LogTheatreSync, Warning, TEXT("%s: session.json could not be read; replacing it."), *SessionPath);
			}

			State.SessionId = SameDir(GMarkerSequenceDir, State.SequenceDir) && !GMarkerSessionId.IsEmpty()
				? GMarkerSessionId
				: FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
			FSessionRecord Record;
			Record.SessionId = State.SessionId;
			Record.Unit = State.ExpectedUnit;
			Record.Pid = SelfPid;
			Record.ProcessStart = SelfStart;
			Record.OsUser = FPlatformProcess::UserName(false);
			Record.Machine = FPlatformProcess::ComputerName();
			Identity(Record.Sub, Record.MachineId);
			Record.Access = State.Decision.bWritable ? TEXT("writable") : TEXT("readonly");
			Record.Reason = State.Decision.Reason;
			Record.OpenedUtc = UtcNow();
			Record.TheatreBuild = TheatreBuild();
			IFileManager::Get().MakeDirectory(*SyncPath(State.SequenceDir, TEXT("sessions")), true);
			if (SelfStart == 0 || !WriteAtomic(SessionPath, BuildSessionJson(Record)))
			{
				UE_LOG(LogTheatreSync, Error, TEXT("%s: could not write session.json - the launcher cannot tell this Theatre has the scene open. Do not refresh it from the launcher while Theatre is open."),
					*SessionPath);
				return;
			}
			State.bSessionWritten = true;
			UE_LOG(LogTheatreSync, Log, TEXT("%s: session %s (pid %lld) written."), *SessionPath, *State.SessionId, SelfPid);
		}

		// --- theatre_py ----------------------------------------------------------------------------------------

		void FlushPython()
		{
			IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
			if (!Python || !Python->IsPythonInitialized() || GPendingPython.IsEmpty())
			{
				return;
			}
			for (const FString& Payload : GPendingPython)
			{
				FPythonCommandEx Cmd;
				Cmd.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;
				Cmd.Command = FString::Printf(
					TEXT("__import__('theatre_py.python.utils.sync_access', fromlist=['x']).note_editor_sequence_b64('%s')"), *Payload);
				if (!Python->ExecPythonCommandEx(Cmd))
				{
					UE_LOG(LogTheatreSync, Warning, TEXT("Could not tell theatre_py which sequence is open (%s). Its write guard still reads checkout.json itself."),
						*Cmd.CommandResult);
				}
			}
			GPendingPython.Reset();
		}

		void NotePython(const FSequenceState* State)
		{
			TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("seq_dir"), State ? State->SequenceDir : FString());
			Json->SetStringField(TEXT("access"), State && !State->Decision.bWritable ? TEXT("readonly") : TEXT("writable"));
			Json->SetStringField(TEXT("reason"), State ? State->Decision.Reason : FString());
			Json->SetStringField(TEXT("message"), State ? State->Message : FString());
			FString Text;
			FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text, 0));
			FTCHARToUTF8 Utf8(*Text);
			GPendingPython.Add(FBase64::Encode(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
			// Next tick, never inside OnStageChanged (mid-SetRootLayer); Poll retries until Python is up.
			if (!GPythonFlushTicker.IsValid())
			{
				GPythonFlushTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
				{
					GPythonFlushTicker.Reset();
					FlushPython();
					return false;
				}));
			}
		}

		// --- the badge -------------------------------------------------------------------------------------------

		FString CurrentBadge()
		{
			const FSequenceState* State = GStates.Find(GCurrentKey);
			if (!State || !State->bManaged)
			{
				return FString();
			}
			if (IsDevOverridden(*State))
			{
				return TEXT("DEV OVERRIDE (-TheatreDevNoLocks) - show sync locks ignored; edits here are NOT checked in");
			}
			if (State->bBrokenWhileOpen)
			{
				return FString::Printf(TEXT("LOCK BROKEN by %s - what you save will NOT be published"),
					State->Info.BrokenBy.IsEmpty() ? TEXT("an admin") : *State->Info.BrokenBy);
			}
			return BadgeText(State->Decision, State->Info);
		}

		void EnsureBadge()
		{
			if (GBadgeMounted || !FSlateApplication::IsInitialized() || TheatreRenderChild::IsRenderChild())
			{
				return;
			}
			ITheatreViewportService* Service = GetTheatreViewportService();
			if (!Service)
			{
				return;	   // the stock editor (no Theatre.exe shell): the notices still say it
			}
			if (!GBadgeWidget.IsValid())
			{
				// Lives in the main window's TITLE BAR (lead 2026-11-26: the viewport overlay sat behind the main toolbar),
				// in the stock title bar's right-side slot, just left of minimise / maximise / close. Hit-test invisible
				// so the title bar still drags the window from under it.
				GBadgeWidget = SNew(SBox)
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.Padding(FMargin(0.f, 0.f, 12.f, 0.f))
					.Visibility(EVisibility::SelfHitTestInvisible)
					[
						SNew(SBorder)
						.Visibility_Lambda([]() { return CurrentBadge().IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
						.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
						.BorderBackgroundColor_Lambda([]()
						{
							const FSequenceState* State = GStates.Find(GCurrentKey);
							if (State && IsDevOverridden(*State))
							{
								return FSlateColor(FLinearColor(0.60f, 0.38f, 0.02f, 0.90f));	 // amber: writable, but not synced
							}
							const bool bOk = State && State->Decision.bWritable && !State->bBrokenWhileOpen;
							return FSlateColor(bOk ? FLinearColor(0.05f, 0.30f, 0.12f, 0.85f) : FLinearColor(0.55f, 0.06f, 0.06f, 0.90f));
						})
						.Padding(FMargin(10.f, 3.f))
						[
							SNew(STextBlock)
							.Text_Lambda([]() { return FText::FromString(CurrentBadge()); })
							.ColorAndOpacity(FLinearColor::White)
						]
					];
			}
			// The launcher hands its main window to the global tab manager (TheatreMainWindow.cpp CreateRootWindow), and
			// that window draws a Slate title bar (no OS border). No title bar (an OS-bordered window): back to the
			// viewport overlay, so the badge is never lost.
			const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
			const TSharedPtr<IWindowTitleBar> TitleBar = RootWindow.IsValid() ? RootWindow->GetTitleBar() : nullptr;
			if (TitleBar.IsValid())
			{
				TitleBar->UpdateBackgroundContent(GBadgeWidget);
				GBadgeTitleBar = TitleBar;
			}
			else
			{
				UE_LOG(LogTheatreSync, Log, TEXT("The main window has no Slate title bar; the show sync badge goes on the viewport instead."));
				Service->AddViewportOverlay(GBadgeWidget.ToSharedRef());
			}
			GBadgeMounted = true;
		}

		// --- notices ---------------------------------------------------------------------------------------------

		void PostPersistent(const FText& Message)
		{
			if (!FSlateApplication::IsInitialized() || IsEngineExitRequested())
			{
				return;
			}
			FNotificationInfo Info(Message);
			Info.bFireAndForget = false;
			Info.ExpireDuration = 0.f;
			Info.bUseSuccessFailIcons = true;
			Info.bUseLargeFont = false;
			TSharedPtr<TWeakPtr<SNotificationItem>> Holder = MakeShared<TWeakPtr<SNotificationItem>>();
			Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("Dismiss", "Dismiss"), FText::GetEmpty(),
				FSimpleDelegate::CreateLambda([Holder]()
				{
					if (TSharedPtr<SNotificationItem> Item = Holder->Pin())
					{
						Item->SetCompletionState(SNotificationItem::CS_None);
						Item->ExpireAndFadeout();
					}
				}), SNotificationItem::CS_Fail));
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				*Holder = Item;
				Item->SetCompletionState(SNotificationItem::CS_Fail);
			}
		}

		// --- the open hook ---------------------------------------------------------------------------------------

		bool IsEditorWorldActor(const AUsdStageActor* StageActor)
		{
			const UWorld* World = IsValid(StageActor) ? StageActor->GetWorld() : nullptr;
			return World && World->WorldType == EWorldType::Editor;
		}

		FString SequenceDirOfActor(const AUsdStageActor& StageActor)
		{
			FString MasterPath;
			TheatreSceneFormat::ReadSceneFormat(StageActor, &MasterPath);
			return MasterPath.IsEmpty() ? FString() : NormaliseDir(FPaths::GetPath(FPaths::GetPath(FPaths::ConvertRelativePathToFull(MasterPath))));
		}

		/** The state for a sequence, decided once per session (sticky, like the layer lock). */
		FSequenceState& StateFor(const FString& SequenceDir)
		{
			const FString K = Key(SequenceDir);
			if (FSequenceState* Existing = GStates.Find(K))
			{
				return *Existing;
			}
			FSequenceState& State = GStates.Add(K);
			State.SequenceDir = NormaliseDir(FPaths::ConvertRelativePathToFull(SequenceDir));
			Evaluate(State);
			if (State.bManaged)
			{
				UE_LOG(LogTheatreSync, Log, TEXT("%s: managed by show sync; unit %s; %s (%s)%s%s"), *State.SequenceDir,
					State.ExpectedUnit.IsEmpty() ? TEXT("(not derivable: unit not checked)") : *State.ExpectedUnit,
					State.Decision.bWritable ? TEXT("WRITABLE") : TEXT("READ-ONLY"), *State.Decision.Reason,
					State.Message.IsEmpty() ? TEXT("") : TEXT(": "), *State.Message);
			}
			return State;
		}

		void ApplyToActor(AUsdStageActor* StageActor)
		{
			if (!IsEditorWorldActor(StageActor) || TheatreRenderChild::IsRenderChild() || IsEngineExitRequested())
			{
				return;
			}
			const FString SequenceDir = SequenceDirOfActor(*StageActor);
			if (SequenceDir.IsEmpty())
			{
				if (!GCurrentKey.IsEmpty())
				{
					GCurrentKey.Reset();
					NotePython(nullptr);
				}
				return;
			}
			FSequenceState& State = StateFor(SequenceDir);
			GCurrentKey = Key(SequenceDir);
			if (!State.bManaged)
			{
				NotePython(&State);	   // unmanaged: the editor sequence only; nothing else, ever
				return;
			}
			EnsureSession(State);
			if (!State.Decision.bWritable)
			{
				TheatreSceneFormat::LockReadOnly(*StageActor, FText::FromString(State.Message));
			}
			NotePython(&State);
			EnsureBadge();
		}

		void BindStageActor(AUsdStageActor* StageActor)
		{
			if (!IsEditorWorldActor(StageActor) || TheatreRenderChild::IsRenderChild())
			{
				return;
			}
			for (auto It = GStageChangedHandles.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid())
				{
					It.RemoveCurrent();
				}
			}
			const TWeakObjectPtr<AUsdStageActor> Weak(StageActor);
			if (const FDelegateHandle* Existing = GStageChangedHandles.Find(Weak))
			{
				StageActor->OnStageChanged.Remove(*Existing);
			}
			// Synchronous on purpose: TheatreSceneFormat's upgrade offer runs a tick later, and a read-only sequence must
			// be locked (and so never offered an upgrade) before it looks.
			GStageChangedHandles.Add(Weak, StageActor->OnStageChanged.AddLambda([Weak]() { ApplyToActor(Weak.Get()); }));
			ApplyToActor(StageActor);
		}

		// --- while open: the checkout.json watcher -----------------------------------------------------------------

		bool Poll(float)
		{
			FlushPython();
			if (GStates.Contains(GCurrentKey))
			{
				EnsureBadge();	  // the viewport service may register after the first stage opened
			}
			for (TPair<FString, FSequenceState>& Pair : GStates)
			{
				FSequenceState& State = Pair.Value;
				if (!State.bManaged || !State.Decision.bWritable || State.bBrokenWhileOpen || IsDevOverridden(State))
				{
					continue;	 // only a writable session can lose its lock (a dev override never held one)
				}
				const FString CheckoutPath = SyncPath(State.SequenceDir, TEXT("checkout.json"));
				const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*CheckoutPath);
				const int64 Size = IFileManager::Get().FileSize(*CheckoutPath);
				if (Stamp == State.CheckoutStamp && Size == State.CheckoutSize)
				{
					continue;
				}
				FSequenceState Fresh;
				Fresh.SequenceDir = State.SequenceDir;
				Evaluate(Fresh);
				State.CheckoutStamp = Fresh.CheckoutStamp;
				State.CheckoutSize = Fresh.CheckoutSize;
				if (Fresh.Decision.bWritable)
				{
					State.Info = Fresh.Info;
					continue;
				}
				// No longer ours. The session stays writable (doc 111 section 12): what is saved is orphaned by the
				// launcher after Theatre closes, never published. Locking now would only lose unsaved work.
				State.bBrokenWhileOpen = true;
				State.Info = Fresh.Info;
				State.BrokenMessage = Describe(Fresh.Decision.Reason, Fresh.Info, State.ExpectedUnit);
				const FString Seq = FPaths::GetCleanFilename(State.SequenceDir);
				// Describe() words a lock_broken scene as opened READ-ONLY ("Nothing you change is saved"); this session stays
				// writable, so the log says what actually happens instead (2026-11-24, D1 run sheet block 5).
				const FString LostLog = Fresh.Decision.Reason == TEXT("lock_broken")
					? FString::Printf(TEXT("broken by %s (%s). This session stays writable; what is saved is moved to .orphaned when Theatre closes and is NOT published."),
						Fresh.Info.BrokenBy.IsEmpty() ? TEXT("an admin") : *Fresh.Info.BrokenBy,
						Fresh.Info.BrokenReason.IsEmpty() ? TEXT("no reason given") : *Fresh.Info.BrokenReason)
					: State.BrokenMessage;
				UE_LOG(LogTheatreSync, Warning, TEXT("%s: show sync lock LOST while open (%s): %s"), *State.SequenceDir, *Fresh.Decision.Reason, *LostLog);
				PostPersistent(Fresh.Decision.Reason == TEXT("lock_broken")
					? FText::Format(LOCTEXT("Broken", "Your lock on {0} was broken by {1}: {2}.\nYou can keep saving, but your changes will be moved to .orphaned when Theatre closes and will NOT be published."),
						FText::FromString(Seq), FText::FromString(Fresh.Info.BrokenBy.IsEmpty() ? TEXT("an admin") : Fresh.Info.BrokenBy),
						FText::FromString(Fresh.Info.BrokenReason.IsEmpty() ? TEXT("no reason given") : Fresh.Info.BrokenReason))
					: FText::Format(LOCTEXT("Lost", "Show sync no longer lists {0} as yours: {1}\nWhat you save now will NOT be published."),
						FText::FromString(Seq), FText::FromString(State.BrokenMessage)));
			}
			return true;
		}

		// --- close ------------------------------------------------------------------------------------------------

		/** Dirty, saveable layers inside SequenceDir (never the scene root: its sublayer list is runtime wiring). */
		TArray<FString> UnsavedLayers(const FString& SequenceDir)
		{
			TArray<FString> Out;
#if USE_USD_SDK
			FScopedUsdAllocs Allocs;
			const FString Prefix = NormaliseDir(SequenceDir) + TEXT("/");
			const FString SceneRoot = FPaths::Combine(NormaliseDir(SequenceDir), FPaths::GetCleanFilename(SequenceDir) + TEXT("_scene.usda"));
			for (const pxr::SdfLayerHandle& Layer : pxr::SdfLayer::GetLoadedLayers())
			{
				if (!Layer || Layer->IsAnonymous() || !Layer->IsDirty())
				{
					continue;
				}
				FString Path = UTF8_TO_TCHAR(Layer->GetRealPath().c_str());
				FPaths::NormalizeFilename(Path);
				if (!Path.StartsWith(Prefix, ESearchCase::IgnoreCase) || Path.Equals(SceneRoot, ESearchCase::IgnoreCase))
				{
					continue;
				}
				Out.Add(Path.RightChop(Prefix.Len()));
			}
			Out.Sort();
#endif	  // USE_USD_SDK
			return Out;
		}

		void WriteDeps(FSequenceState& State)
		{
			const FString Seq = FPaths::GetCleanFilename(State.SequenceDir);
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), FPaths::Combine(State.SequenceDir, TEXT("master"), Seq + TEXT("_master.usda")));
			FString Result;
			State.bDepsWritten = UTheatreStatics::TheatreExecutePythonCmdJson(TEXT("stagelib.write_sync_deps"), Kwargs, Result);
			UE_LOG(LogTheatreSync, Log, TEXT("%s: deps.json %s %s"), *State.SequenceDir, State.bDepsWritten ? TEXT("written:") : TEXT("FAILED:"), *Result);
		}

		/** The close guard: save prompt + deps.json for the managed sequences this session may write. */
		class FSyncCloseGuard final : public ITheatreAppCloseGuard
		{
		public:
			virtual bool CanCloseApp() override
			{
				UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				AUsdStageActor* Stage = World ? TheatreSky::FindStageActor(World) : nullptr;
				FSequenceState* Current = GStates.Find(GCurrentKey);
				if (Current && Current->bManaged && Current->Decision.bWritable && !IsDevOverridden(*Current) && Stage)
				{
					if (!UTheatreStatics::HasUnsavedStageChanges(Stage))
					{
						Current->SavePrompt = TEXT("none_dirty");
					}
					else
					{
						const FString Seq = FPaths::GetCleanFilename(Current->SequenceDir);
						const FText Message = FText::Format(Current->bBrokenWhileOpen
							? LOCTEXT("SaveBroken", "{0} has unsaved changes. Your lock on it was broken, so anything you save goes to .orphaned and is NOT published.\n\nSave before closing?")
							: LOCTEXT("Save", "{0} has unsaved changes.\n\nUnsaved changes are NOT uploaded when the scene is checked in - only what is saved to disk is.\n\nSave before closing?"),
							FText::FromString(Seq));
						const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNoCancel, Message, LOCTEXT("SaveTitle", "Theatre - save before check-in"));
						if (Answer == EAppReturnType::Cancel)
						{
							return false;
						}
						if (Answer == EAppReturnType::Yes)
						{
							UTheatreStatics::SaveStage(Stage);
							Current->SavePrompt = TEXT("saved");
						}
						else
						{
							Current->SavePrompt = TEXT("discarded");
						}
					}
				}
				for (TPair<FString, FSequenceState>& Pair : GStates)
				{
					FSequenceState& State = Pair.Value;
					if (State.bManaged && State.Decision.bWritable && State.bSessionWritten)
					{
						WriteDeps(State);
					}
				}
				return true;
			}
		};
		TSharedPtr<FSyncCloseGuard> GCloseGuard;

		/** The clean-close marker, the LAST thing Theatre writes for each managed sequence it opened. */
		void OnEnginePreExit()
		{
			for (TPair<FString, FSequenceState>& Pair : GStates)
			{
				FSequenceState& State = Pair.Value;
				if (!State.bSessionWritten)
				{
					continue;
				}
				FMarkerRecord Marker;
				Marker.SessionId = State.SessionId;
				Marker.ClosedUtc = UtcNow();
				Marker.SavePrompt = State.SavePrompt;
				Marker.UnsavedLayers = UnsavedLayers(State.SequenceDir);
				Marker.bDepsWritten = State.bDepsWritten;
				const FString Path = SyncPath(State.SequenceDir, MarkerRelativePath(State.SessionId));
				IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
				const bool bOk = WriteAtomic(Path, BuildMarkerJson(Marker));
				UE_LOG(LogTheatreSync, Log, TEXT("%s: clean-close marker %s (%d unsaved layer(s), deps %s)."), *Path, bOk ? TEXT("written") : TEXT("FAILED"),
					Marker.UnsavedLayers.Num(), Marker.bDepsWritten ? TEXT("written") : TEXT("not written"));
			}
		}

		// --- console ---------------------------------------------------------------------------------------------

		AUsdStageActor* EditorStageActor()
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			return World ? TheatreSky::FindStageActor(World) : nullptr;
		}

		void PrepareCommand(const TArray<FString>& Args)
		{
			AUsdStageActor* Stage = EditorStageActor();
			const FString SequenceDir = Args.Num() > 0 ? FindSequenceDir(Args[0]) : (Stage ? SequenceDirOfActor(*Stage) : FString());
			if (SequenceDir.IsEmpty())
			{
				UE_LOG(LogTheatreSync, Error, TEXT("Theatre.Sync.Prepare: no sequence (open a scene, or pass any layer path inside one)."));
				return;
			}
			const FTheatreSyncAccess Access = QuerySequenceAccess(SequenceDir);
			if (!Access.bWritable)
			{
				UE_LOG(LogTheatreSync, Error, TEXT("Theatre.Sync.Prepare: %s is open READ-ONLY (%s); only the holder prepares it. Nothing written."),
					*SequenceDir, *Access.Message);
				return;
			}
			const TArray<FString> Unsaved = UnsavedLayers(SequenceDir);
			for (const FString& Layer : Unsaved)
			{
				UE_LOG(LogTheatreSync, Warning, TEXT("Theatre.Sync.Prepare: UNSAVED %s - save first: its in-memory edits are read, but only the file on disk is uploaded."), *Layer);
			}
			const FString Seq = FPaths::GetCleanFilename(SequenceDir);
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), FPaths::Combine(SequenceDir, TEXT("master"), Seq + TEXT("_master.usda")));
			FString OutPath;
			if (!Access.bManaged || Access.Reason == TEXT("dev_override"))
			{
				// Never create .theatre_sync/ here (nor write into it under -TheatreDevNoLocks): that would turn this unmanaged scene into a managed, read-only one.
				const FString Unit = ExpectedSceneUnit(SequenceDir);
				const FString Proj = Unit.IsEmpty() ? FString(TEXT("unknown")) : Unit.Left(Unit.Find(TEXT("/")));
				OutPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Theatre"), TEXT("Sync"),
					FString::Printf(TEXT("%s_%s_deps.json"), *Proj, *Seq)));
				Kwargs->SetStringField(TEXT("out_path"), OutPath);
			}
			FString Result;
			if (!UTheatreStatics::TheatreExecutePythonCmdJson(TEXT("stagelib.write_sync_deps"), Kwargs, Result))
			{
				UE_LOG(LogTheatreSync, Error, TEXT("Theatre.Sync.Prepare: FAILED: %s"), *Result);
				return;
			}
			// The result is CPython's str repr of the JSON text ('{"path": ...}'), not JSON: decode it first. Before
			// 2026-11-24 it was parsed raw, failed, and every Prepare logged "0 problem(s)" with no path, even for
			// cor sc01's 66 draft placements (E1 run sheet block 11).
			FString Decoded, DecodeError;
			if (!TheatreGenAnim::UnescapePythonStrRepr(Result, Decoded, DecodeError))
			{
				Decoded = Result;
			}
			TSharedPtr<FJsonObject> Json;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Decoded), Json) || !Json.IsValid())
			{
				UE_LOG(LogTheatreSync, Error, TEXT("Theatre.Sync.Prepare: the report could not be read (%s): %s"), *DecodeError, *Result);
			}
			const TArray<TSharedPtr<FJsonValue>>* Problems = nullptr;
			int32 NumProblems = 0;
			if (Json.IsValid() && Json->TryGetArrayField(TEXT("problems"), Problems))
			{
				NumProblems = Problems->Num();
				for (const TSharedPtr<FJsonValue>& Problem : *Problems)
				{
					const TSharedPtr<FJsonObject>* Obj = nullptr;
					if (Problem->TryGetObject(Obj))
					{
						UE_LOG(LogTheatreSync, Warning, TEXT("Theatre.Sync.Prepare: PROBLEM %s: %s"), *(*Obj)->GetStringField(TEXT("code")),
							*(*Obj)->GetStringField(TEXT("message")));
					}
				}
			}
			const FString Written = Json.IsValid() ? Json->GetStringField(TEXT("path")) : OutPath;
			UE_LOG(LogTheatreSync, Display, TEXT("Theatre.Sync.Prepare: %s written: %d problem(s)%s; %d unsaved layer(s). %s"), *Written, NumProblems,
				NumProblems ? TEXT(" - a check-in would be REFUSED until they are fixed") : TEXT(""), Unsaved.Num(), *Result);
			if (FSlateApplication::IsInitialized())
			{
				FNotificationInfo Info(FText::Format(LOCTEXT("Prepared", "Prepared {0} for sync: {1} problem(s), {2} unsaved layer(s). Details in the log (LogTheatreSync)."),
					FText::FromString(Seq), FText::AsNumber(NumProblems), FText::AsNumber(Unsaved.Num())));
				Info.ExpireDuration = 10.f;
				FSlateNotificationManager::Get().AddNotification(Info);
			}
		}

		void StatusCommand(const TArray<FString>&)
		{
			FString Sub, MachineId;
			Identity(Sub, MachineId);
			UE_LOG(LogTheatreSync, Display, TEXT("Theatre.Sync.Status: identity %s / %s (%s, %s); marker argument: %s"),
				Sub.IsEmpty() ? TEXT("(no MVL_COGNITO_SUB)") : *Sub, MachineId.IsEmpty() ? TEXT("(no MVL_MACHINE_ID)") : *MachineId, EnvSub(), EnvMachineId(),
				GMarkerSessionId.IsEmpty() ? TEXT("none") : *FString::Printf(TEXT("%s in %s"), *GMarkerSessionId, *GMarkerSequenceDir));
			for (const TPair<FString, FSequenceState>& Pair : GStates)
			{
				const FSequenceState& S = Pair.Value;
				UE_LOG(LogTheatreSync, Display, TEXT("  %s%s: %s, %s (%s), unit %s, session %s%s%s"), Pair.Key == GCurrentKey ? TEXT("* ") : TEXT("  "), *S.SequenceDir,
					S.bManaged ? TEXT("managed") : TEXT("unmanaged"), S.Decision.bWritable ? TEXT("WRITABLE") : TEXT("READ-ONLY"), *S.Decision.Reason,
					S.ExpectedUnit.IsEmpty() ? TEXT("-") : *S.ExpectedUnit, S.bSessionWritten ? *S.SessionId : TEXT("-"),
					S.bBrokenWhileOpen ? TEXT(", LOCK BROKEN WHILE OPEN") : TEXT(""), S.Message.IsEmpty() ? TEXT("") : *(TEXT(": ") + S.Message));
			}
		}

		FAutoConsoleCommand GPrepareCmd(TEXT("Theatre.Sync.Prepare"),
			TEXT("Write the open scene's show sync dependency report (deps.json) now and log every problem that would refuse a check-in. ")
			TEXT("Managed + yours: {seq}/.theatre_sync/deps.json. Unmanaged (before the launcher's import): Saved/Theatre/Sync/<proj>_<seq>_deps.json ")
			TEXT("(never creates .theatre_sync/). Refused on a read-only scene. Usage: Theatre.Sync.Prepare [any layer path in the sequence]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&PrepareCommand));
		FAutoConsoleCommand GStatusCmd(TEXT("Theatre.Sync.Status"),
			TEXT("Log this session's show sync identity and every sequence it has judged (managed / read-only / why / session)."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&StatusCommand));
	}

	bool IsDevLockOverride()
	{
		static const bool bOverride = FParse::Param(FCommandLine::Get(), TEXT("TheatreDevNoLocks"));
		return bOverride;
	}

	FTheatreSyncAccess QuerySequenceAccess(const FString& AnyPathInSequence)
	{
		FTheatreSyncAccess Out;
		const FString SequenceDir = FindSequenceDir(AnyPathInSequence);
		if (SequenceDir.IsEmpty())
		{
			Out.Reason = TEXT("not_a_sequence");
			return Out;
		}
		const FSequenceState& State = StateFor(SequenceDir);
		Out.SequenceDir = State.SequenceDir;
		Out.bManaged = State.bManaged;
		Out.bWritable = State.Decision.bWritable;
		Out.Reason = State.Decision.Reason;
		Out.Message = State.Message;
		Out.HolderName = State.Info.HolderName.IsEmpty() ? State.Info.HolderOsUser : State.Info.HolderName;
		Out.HolderMachine = State.Info.HolderMachine;
		Out.HolderSince = State.Info.AcquiredUtc;
		Out.bBrokenWhileOpen = State.bBrokenWhileOpen;
		return Out;
	}

	FTheatreSyncAccess QueryStageAccess(const AUsdStageActor* StageActor)
	{
		if (!StageActor)
		{
			return FTheatreSyncAccess();
		}
		const FString SequenceDir = SequenceDirOfActor(*StageActor);
		return SequenceDir.IsEmpty() ? FTheatreSyncAccess() : QuerySequenceAccess(SequenceDir);
	}

	bool IsStageReadOnly(const AUsdStageActor* StageActor)
	{
		return TheatreSceneFormat::IsStageReadOnly(StageActor);
	}

	FString RefuseTakeSwitchIfReadOnly(const AUsdStageActor* StageActor, const FString& AnyPathInSequence, const FString& What)
	{
		if (!TheatreSceneFormat::IsStageReadOnly(StageActor) && !TheatreSceneFormat::IsPathInReadOnlySequence(AnyPathInSequence))
		{
			return FString();
		}
		const FTheatreSyncAccess Access = AnyPathInSequence.IsEmpty() ? QueryStageAccess(StageActor) : QuerySequenceAccess(AnyPathInSequence);
		// No show-sync reason = the other read-only cause (a newer scene format, slice A0).
		const FString Why = !Access.bWritable && !Access.Message.IsEmpty() ? Access.Message : FString(TEXT("made with a newer Theatre"));
		if (FSlateApplication::IsInitialized() && !IsEngineExitRequested())
		{
			// The read-only refusal style used by the previz update and the open notice (fail icon), but fire-and-forget:
			// this answers a click, so it must not pile up persistent notices.
			FNotificationInfo Info(FText::Format(LOCTEXT("TakeSwitchReadOnly", "This scene is open read-only ({0}): the take was not switched."),
				FText::FromString(Why)));
			Info.bUseSuccessFailIcons = true;
			Info.bUseLargeFont = false;
			Info.bFireAndForget = true;
			Info.ExpireDuration = 8.f;
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(SNotificationItem::CS_Fail);
			}
		}
		return FString::Printf(TEXT("REFUSED: %s - this scene is open READ-ONLY (%s); nothing was changed."), *What, *Why);
	}

	void LogSaveRefused(const AUsdStageActor* Stage, const TCHAR* What)
	{
		const FString SequenceDir = Stage ? SequenceDirOfActor(*Stage) : FString();
		const double Now = FPlatformTime::Seconds();
		double& Last = GLastRefusalLog.FindOrAdd(Key(SequenceDir), -1.0e9);
		if (Now - Last < 60.0)
		{
			return;	   // autosave asks every interval: once a minute is enough
		}
		Last = Now;
		const FSequenceState* State = SequenceDir.IsEmpty() ? nullptr : GStates.Find(Key(SequenceDir));
		if (State && !State->Decision.bWritable)
		{
			UE_LOG(LogTemp, Warning, TEXT("REFUSED: %s - this scene is open READ-ONLY: %s Nothing saved."), What, *State->Message);
			return;
		}
		UE_LOG(LogTemp, Warning, TEXT("REFUSED: %s - this scene was made with a newer Theatre and is open READ-ONLY; nothing saved. Update Theatre to edit it."), What);
	}

	void Startup()
	{
		if (TheatreRenderChild::IsRenderChild())
		{
			return;
		}
		FString MarkerArg;
		if (FParse::Value(FCommandLine::Get(), TEXT("-TheatreSessionMarker="), MarkerArg, /*bShouldStopOnSeparator*/ false))
		{
			if (!ParseMarkerArgument(MarkerArg, GMarkerSequenceDir, GMarkerSessionId))
			{
				UE_LOG(LogTheatreSync, Error, TEXT("-TheatreSessionMarker=%s is not {seq}/.theatre_sync/sessions/<id>.clean; ignored (Theatre mints its own session ids)."), *MarkerArg);
				GMarkerSequenceDir.Reset();
				GMarkerSessionId.Reset();
			}
		}
		if (IsDevLockOverride())
		{
			UE_LOG(LogTheatreSync, Warning, TEXT("-TheatreDevNoLocks: DEV OVERRIDE - show sync locks are ignored this session. Managed scenes open writable and nothing is written to their .theatre_sync/ (never checked in). Scenes made with a newer Theatre stay read-only."));
		}
		GActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddStatic(&BindStageActor);
		if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
		{
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				BindStageActor(*It);
			}
		}
		GPollTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Poll), PollSeconds);
		GPreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&OnEnginePreExit);
		GCloseGuard = MakeShared<FSyncCloseGuard>();
		IModularFeatures::Get().RegisterModularFeature(ITheatreAppCloseGuard::GetFeatureName(), GCloseGuard.Get());
	}

	void Shutdown()
	{
		AUsdStageActor::OnActorLoaded.Remove(GActorLoadedHandle);
		GActorLoadedHandle.Reset();
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			for (const TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>& Pair : GStageChangedHandles)
			{
				if (AUsdStageActor* StageActor = Pair.Key.Get())
				{
					StageActor->OnStageChanged.Remove(Pair.Value);
				}
			}
		}
		GStageChangedHandles.Reset();
		if (GPollTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GPollTicker);
			GPollTicker.Reset();
		}
		if (GPythonFlushTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GPythonFlushTicker);
			GPythonFlushTicker.Reset();
		}
		FCoreDelegates::OnEnginePreExit.Remove(GPreExitHandle);
		if (GCloseGuard.IsValid())
		{
			IModularFeatures::Get().UnregisterModularFeature(ITheatreAppCloseGuard::GetFeatureName(), GCloseGuard.Get());
			GCloseGuard.Reset();
		}
		if (GBadgeMounted && GBadgeWidget.IsValid())
		{
			if (const TSharedPtr<IWindowTitleBar> TitleBar = GBadgeTitleBar.Pin())
			{
				TitleBar->UpdateBackgroundContent(nullptr);
			}
			else if (ITheatreViewportService* Service = GetTheatreViewportService())
			{
				Service->RemoveViewportOverlay(GBadgeWidget.ToSharedRef());
			}
		}
		GBadgeTitleBar.Reset();
		GBadgeWidget.Reset();
		GBadgeMounted = false;
	}
}

#undef LOCTEXT_NAMESPACE
