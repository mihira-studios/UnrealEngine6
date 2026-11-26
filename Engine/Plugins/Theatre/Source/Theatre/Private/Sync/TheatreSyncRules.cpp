// Copyright Mihira Visual Labs Pvt Ltd.

#include "Sync/TheatreSyncRules.h"

#include "Algo/AllOf.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreSyncRules
{
	namespace
	{
		TSharedPtr<FJsonObject> ParseObject(const FString& Text)
		{
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			if (!FJsonSerializer::Deserialize(Reader, Object))
			{
				return nullptr;
			}
			return Object;
		}

		/** A JSON number holding an integer (Python's isinstance(x, int) and not bool). */
		bool AsInteger(const TSharedPtr<FJsonValue>& Value, int64& Out)
		{
			if (!Value.IsValid() || Value->Type != EJson::Number)
			{
				return false;
			}
			double Number = 0.0;
			if (!Value->TryGetNumber(Number) || FMath::FloorToDouble(Number) != Number || FMath::Abs(Number) > 9.0e15)
			{
				return false;
			}
			Out = static_cast<int64>(Number);
			return true;
		}

		bool AsString(const TSharedPtr<FJsonValue>& Value, FString& Out)
		{
			if (!Value.IsValid() || Value->Type != EJson::String)
			{
				return false;
			}
			Out = Value->AsString();
			return true;
		}

		FString StringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name)
		{
			FString Out;
			if (Object.IsValid())
			{
				AsString(Object->TryGetField(Name), Out);
			}
			return Out;
		}

		/** Python's rec.get("format", 1) followed by the integer / >= 1 check. INDEX_NONE = unparseable. */
		int64 FormatOf(const TSharedPtr<FJsonObject>& Object)
		{
			const TSharedPtr<FJsonValue> Value = Object->TryGetField(TEXT("format"));
			if (!Value.IsValid())
			{
				return 1;
			}
			int64 Format = 0;
			return AsInteger(Value, Format) && Format >= 1 ? Format : INDEX_NONE;
		}

		/** JSON string literal, ASCII only (\uXXXX above 0x7e), like Python json.dumps(ensure_ascii=True). */
		FString Quote(const FString& In)
		{
			FString Out = TEXT("\"");
			for (const TCHAR C : In)
			{
				switch (C)
				{
				case TEXT('"'): Out += TEXT("\\\""); break;
				case TEXT('\\'): Out += TEXT("\\\\"); break;
				case TEXT('\n'): Out += TEXT("\\n"); break;
				case TEXT('\r'): Out += TEXT("\\r"); break;
				case TEXT('\t'): Out += TEXT("\\t"); break;
				case TEXT('\b'): Out += TEXT("\\b"); break;
				case TEXT('\f'): Out += TEXT("\\f"); break;
				default:
					if (C < 0x20 || C > 0x7e)
					{
						Out += FString::Printf(TEXT("\\u%04x"), static_cast<uint32>(C) & 0xFFFF);
					}
					else
					{
						Out.AppendChar(C);
					}
				}
			}
			Out += TEXT("\"");
			return Out;
		}

		FString QuoteOrNull(const FString& In) { return In.IsEmpty() ? FString(TEXT("null")) : Quote(In); }

		FString Since(const FCheckoutInfo& Info)
		{
			if (Info.AcquiredUtc.IsEmpty())
			{
				return TEXT("an unknown time");
			}
			return Info.AcquiredUtc.Replace(TEXT("T"), TEXT(" ")).Replace(TEXT("Z"), TEXT(" UTC"));
		}

		FString Who(const FCheckoutInfo& Info)
		{
			const FString Name = !Info.HolderName.IsEmpty() ? Info.HolderName : !Info.HolderOsUser.IsEmpty() ? Info.HolderOsUser : FString(TEXT("someone"));
			return Info.HolderMachine.IsEmpty() ? Name : FString::Printf(TEXT("%s on %s"), *Name, *Info.HolderMachine);
		}
	}

	FDecision Decide(bool bSyncDirExists, const FString* CheckoutText, const FString& Sub, const FString& MachineId)
	{
		const auto ReadOnly = [](const TCHAR* Reason) { return FDecision{false, Reason}; };
		if (!bSyncDirExists)
		{
			return FDecision{true, TEXT("unmanaged")};
		}
		if (!CheckoutText)
		{
			return ReadOnly(TEXT("no_checkout"));
		}
		const TSharedPtr<FJsonObject> Record = ParseObject(*CheckoutText);
		if (!Record.IsValid())
		{
			return ReadOnly(TEXT("unparseable"));
		}
		const int64 Format = FormatOf(Record);
		if (Format == INDEX_NONE)
		{
			return ReadOnly(TEXT("unparseable"));
		}
		if (Format > CheckoutFormatVersion)
		{
			return ReadOnly(TEXT("newer_format"));
		}
		FString State;
		AsString(Record->TryGetField(TEXT("state")), State);
		if (State == TEXT("broken"))
		{
			return ReadOnly(TEXT("lock_broken"));
		}
		if (State != TEXT("held"))
		{
			return ReadOnly(TEXT("not_held"));
		}
		if (Sub.IsEmpty() || MachineId.IsEmpty())
		{
			return ReadOnly(TEXT("no_identity"));
		}
		const TSharedPtr<FJsonValue> HolderValue = Record->TryGetField(TEXT("holder"));
		if (!HolderValue.IsValid() || HolderValue->Type != EJson::Object)
		{
			return ReadOnly(TEXT("unparseable"));
		}
		const TSharedPtr<FJsonObject> Holder = HolderValue->AsObject();
		FString HolderSub, HolderMachineId;
		if (!AsString(Holder->TryGetField(TEXT("sub")), HolderSub) || !AsString(Holder->TryGetField(TEXT("machine_id")), HolderMachineId)
			|| HolderSub.IsEmpty() || HolderMachineId.IsEmpty())
		{
			return ReadOnly(TEXT("unparseable"));
		}
		if (!HolderSub.Equals(Sub, ESearchCase::IgnoreCase))
		{
			return ReadOnly(TEXT("other_user"));
		}
		if (!HolderMachineId.Equals(MachineId, ESearchCase::IgnoreCase))
		{
			return ReadOnly(TEXT("other_machine"));
		}
		return FDecision{true, TEXT("held_by_you")};
	}

	FCheckoutInfo ReadCheckoutInfo(const FString& CheckoutText)
	{
		FCheckoutInfo Info;
		const TSharedPtr<FJsonObject> Record = ParseObject(CheckoutText);
		if (!Record.IsValid())
		{
			return Info;
		}
		Info.Unit = StringField(Record, TEXT("unit"));
		Info.State = StringField(Record, TEXT("state"));
		Info.AcquiredUtc = StringField(Record, TEXT("acquired_utc"));
		int64 Base = 0;
		if (AsInteger(Record->TryGetField(TEXT("base_version")), Base))
		{
			Info.BaseVersion = Base;
		}
		const TSharedPtr<FJsonValue> Holder = Record->TryGetField(TEXT("holder"));
		if (Holder.IsValid() && Holder->Type == EJson::Object)
		{
			Info.HolderName = StringField(Holder->AsObject(), TEXT("name"));
			Info.HolderOsUser = StringField(Holder->AsObject(), TEXT("os_user"));
			Info.HolderMachine = StringField(Holder->AsObject(), TEXT("machine"));
		}
		const TSharedPtr<FJsonValue> Broken = Record->TryGetField(TEXT("broken"));
		if (Broken.IsValid() && Broken->Type == EJson::Object)
		{
			Info.BrokenBy = StringField(Broken->AsObject(), TEXT("by"));
			Info.BrokenReason = StringField(Broken->AsObject(), TEXT("reason"));
			Info.BrokenUtc = StringField(Broken->AsObject(), TEXT("utc"));
		}
		return Info;
	}

	FString NormaliseDir(const FString& Path)
	{
		FString Out = Path;
		FPaths::NormalizeFilename(Out);
		while (Out.Len() > 1 && Out.EndsWith(TEXT("/")))
		{
			Out.LeftChopInline(1);
		}
		return Out;
	}

	bool SameDir(const FString& A, const FString& B)
	{
		return NormaliseDir(A).Equals(NormaliseDir(B), ESearchCase::IgnoreCase);
	}

	FString ExpectedSceneUnit(const FString& SequenceDir)
	{
		const FString Seq = NormaliseDir(SequenceDir);
		const FString Sequences = FPaths::GetPath(Seq);
		const FString Publish = FPaths::GetPath(Sequences);
		const FString Proj = FPaths::GetCleanFilename(FPaths::GetPath(Publish));
		if (!FPaths::GetCleanFilename(Sequences).Equals(TEXT("sequences"), ESearchCase::IgnoreCase)
			|| !FPaths::GetCleanFilename(Publish).Equals(TEXT("publish"), ESearchCase::IgnoreCase) || Proj.IsEmpty()
			|| FPaths::GetCleanFilename(Seq).IsEmpty())
		{
			return FString();
		}
		return FString::Printf(TEXT("%s/scene/%s"), *Proj, *FPaths::GetCleanFilename(Seq));
	}

	FDecision DecideForSequence(bool bSyncDirExists, const FString* CheckoutText, const FString& Sub, const FString& MachineId,
		const FString& ExpectedUnit)
	{
		FDecision Decision = Decide(bSyncDirExists, CheckoutText, Sub, MachineId);
		if (Decision.bWritable && bSyncDirExists && CheckoutText && !ExpectedUnit.IsEmpty()
			&& !ReadCheckoutInfo(*CheckoutText).Unit.Equals(ExpectedUnit, ESearchCase::IgnoreCase))
		{
			Decision = FDecision{false, TEXT("wrong_unit")};
		}
		return Decision;
	}

	FString Describe(const FString& Reason, const FCheckoutInfo& Info, const FString& ExpectedUnit)
	{
		if (Reason == TEXT("other_user"))
		{
			return FString::Printf(TEXT("it is checked out by %s since %s."), *Who(Info), *Since(Info));
		}
		if (Reason == TEXT("other_machine"))
		{
			return FString::Printf(TEXT("you have it checked out on another machine (%s, since %s). Check it in there first."),
				Info.HolderMachine.IsEmpty() ? TEXT("unknown") : *Info.HolderMachine, *Since(Info));
		}
		if (Reason == TEXT("no_identity"))
		{
			return TEXT("Theatre does not know who is signed in. Start Theatre from the launcher to edit a scene that is managed by show sync.");
		}
		if (Reason == TEXT("lock_broken"))
		{
			return FString::Printf(TEXT("your lock was broken by %s (%s). Nothing you change is saved; edits already saved will be moved to .orphaned, not published."),
				Info.BrokenBy.IsEmpty() ? TEXT("an admin") : *Info.BrokenBy, Info.BrokenReason.IsEmpty() ? TEXT("no reason given") : *Info.BrokenReason);
		}
		if (Reason == TEXT("not_held"))
		{
			// 2026-11-24 (E1 run sheet block 4): the launcher records who holds the lock in a read-only fetch; saying
			// "check it out" then sends the artist into a refusal. Twin: theatre_py utils/sync_access.describe.
			if (!Info.HolderName.IsEmpty() || !Info.HolderOsUser.IsEmpty())
			{
				return FString::Printf(TEXT("it is checked out by %s; this is a read-only copy. Ask them to check it in to edit it."), *Who(Info));
			}
			return TEXT("it was fetched read-only. Check it out from the launcher to edit it.");
		}
		if (Reason == TEXT("no_checkout"))
		{
			return TEXT("it is managed by show sync but has no checkout record here. Open it from the launcher.");
		}
		if (Reason == TEXT("unparseable"))
		{
			return TEXT("its checkout record (.theatre_sync/checkout.json) cannot be read.");
		}
		if (Reason == TEXT("newer_format"))
		{
			return TEXT("its checkout record was written by a newer launcher. Update Theatre.");
		}
		if (Reason == TEXT("wrong_unit"))
		{
			return FString::Printf(TEXT("its checkout record is for %s, not %s."), Info.Unit.IsEmpty() ? TEXT("another unit") : *Info.Unit,
				ExpectedUnit.IsEmpty() ? TEXT("this sequence") : *ExpectedUnit);
		}
		if (Reason == TEXT("open_elsewhere"))
		{
			return TEXT("another Theatre on this machine has it open.");
		}
		return FString::Printf(TEXT("show sync says it is not yours to edit (%s)."), *Reason);
	}

	FString BadgeText(const FDecision& Decision, const FCheckoutInfo& Info)
	{
		if (Decision.Reason == TEXT("unmanaged"))
		{
			return FString();
		}
		if (Decision.bWritable)
		{
			return FString::Printf(TEXT("Checked out by you since %s"), *Since(Info));
		}
		if (Decision.Reason == TEXT("other_user"))
		{
			return FString::Printf(TEXT("READ-ONLY - checked out by %s since %s"), *Who(Info), *Since(Info));
		}
		if (Decision.Reason == TEXT("lock_broken"))
		{
			return FString::Printf(TEXT("READ-ONLY - your lock was broken by %s"), Info.BrokenBy.IsEmpty() ? TEXT("an admin") : *Info.BrokenBy);
		}
		if (Decision.Reason == TEXT("other_machine"))
		{
			return FString::Printf(TEXT("READ-ONLY - checked out by you on %s since %s"),
				Info.HolderMachine.IsEmpty() ? TEXT("another machine") : *Info.HolderMachine, *Since(Info));
		}
		if (Decision.Reason == TEXT("no_identity"))
		{
			return TEXT("READ-ONLY - not signed in (start Theatre from the launcher)");
		}
		if (Decision.Reason == TEXT("not_held"))
		{
			return Info.HolderName.IsEmpty() ? FString(TEXT("READ-ONLY - fetched read-only"))
											 : FString::Printf(TEXT("READ-ONLY - checked out by %s since %s"), *Who(Info), *Since(Info));
		}
		if (Decision.Reason == TEXT("open_elsewhere"))
		{
			return TEXT("READ-ONLY - open in another Theatre");
		}
		return FString::Printf(TEXT("READ-ONLY (%s)"), *Decision.Reason);
	}

	// --- session ------------------------------------------------------------------------------------------------

	bool IsValidSessionId(const FString& Id)
	{
		if (Id.IsEmpty() || Id.Len() > 64)
		{
			return false;
		}
		for (const TCHAR C : Id)
		{
			if (!((C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('A') && C <= TEXT('Z')) || (C >= TEXT('0') && C <= TEXT('9'))
				|| C == TEXT('_') || C == TEXT('-')))
			{
				return false;
			}
		}
		return true;
	}

	FString MarkerRelativePath(const FString& SessionId)
	{
		return FString::Printf(TEXT("sessions/%s.clean"), *SessionId);
	}

	FString BuildSessionJson(const FSessionRecord& R)
	{
		const FString Marker = R.Marker.IsEmpty() ? MarkerRelativePath(R.SessionId) : R.Marker;
		// Keys sorted (canonical, like showsync's canonical_json); process_start a decimal STRING (FILETIME > 2^53).
		return FString::Printf(
			TEXT("{\"access\":%s,\"format\":%d,\"machine\":%s,\"machine_id\":%s,\"marker\":%s,\"opened_utc\":%s,\"os_user\":%s,")
			TEXT("\"pid\":%lld,\"process_start\":\"%llu\",\"reason\":%s,\"session_id\":%s,\"sub\":%s,\"theatre_build\":%d,\"unit\":%s}"),
			*Quote(R.Access), SessionFormatVersion, *Quote(R.Machine), *QuoteOrNull(R.MachineId), *Quote(Marker), *Quote(R.OpenedUtc),
			*Quote(R.OsUser), static_cast<long long>(R.Pid), static_cast<unsigned long long>(R.ProcessStart), *Quote(R.Reason),
			*Quote(R.SessionId), *QuoteOrNull(R.Sub), R.TheatreBuild, *QuoteOrNull(R.Unit));
	}

	bool ParseSession(const FString& Text, FSessionRecord& Out, FString& OutWhy)
	{
		const TSharedPtr<FJsonObject> Record = ParseObject(Text);
		if (!Record.IsValid())
		{
			OutWhy = TEXT("not a JSON object");
			return false;
		}
		const int64 Format = FormatOf(Record);
		if (Format == INDEX_NONE)
		{
			OutWhy = TEXT("bad format");
			return false;
		}
		if (Format > SessionFormatVersion)
		{
			OutWhy = FString::Printf(TEXT("format %lld is newer than this reader's %d"), static_cast<long long>(Format), SessionFormatVersion);
			return false;
		}
		FString Id;
		if (!AsString(Record->TryGetField(TEXT("session_id")), Id) || !IsValidSessionId(Id))
		{
			OutWhy = TEXT("bad session_id");
			return false;
		}
		int64 Pid = 0;
		if (!AsInteger(Record->TryGetField(TEXT("pid")), Pid) || Pid <= 0)
		{
			OutWhy = TEXT("bad pid");
			return false;
		}
		FString StartText;
		const bool bDigits = AsString(Record->TryGetField(TEXT("process_start")), StartText) && !StartText.IsEmpty() && StartText.Len() <= 20
			&& Algo::AllOf(StartText, [](TCHAR C) { return C >= TEXT('0') && C <= TEXT('9'); });
		const uint64 Start = bDigits ? FCString::Strtoui64(*StartText, nullptr, 10) : 0;
		if (!bDigits || Start == 0)
		{
			OutWhy = TEXT("bad process_start");
			return false;
		}
		Out = FSessionRecord();
		Out.SessionId = Id;
		Out.Pid = Pid;
		Out.ProcessStart = Start;
		Out.Unit = StringField(Record, TEXT("unit"));
		Out.OsUser = StringField(Record, TEXT("os_user"));
		Out.Machine = StringField(Record, TEXT("machine"));
		Out.Sub = StringField(Record, TEXT("sub"));
		Out.MachineId = StringField(Record, TEXT("machine_id"));
		Out.Access = StringField(Record, TEXT("access"));
		Out.Reason = StringField(Record, TEXT("reason"));
		Out.OpenedUtc = StringField(Record, TEXT("opened_utc"));
		Out.Marker = StringField(Record, TEXT("marker"));
		if (Out.Marker.IsEmpty())
		{
			Out.Marker = MarkerRelativePath(Id);
		}
		int64 Build = 0;
		Out.TheatreBuild = AsInteger(Record->TryGetField(TEXT("theatre_build")), Build) ? static_cast<int32>(Build) : 0;
		return true;
	}

	const TCHAR* LexSessionState(ESessionState State)
	{
		switch (State)
		{
		case ESessionState::None: return TEXT("none");
		case ESessionState::Unknown: return TEXT("unknown");
		case ESessionState::Open: return TEXT("open");
		case ESessionState::ClosedClean: return TEXT("closed_clean");
		case ESessionState::Crashed: return TEXT("crashed");
		}
		return TEXT("unknown");
	}

	ESessionState DecideSession(const FString* Text, TFunctionRef<bool(const FString&)> MarkerExists,
		TFunctionRef<ELiveness(int64, uint64)> Probe, FSessionRecord* OutRecord)
	{
		if (!Text)
		{
			return ESessionState::None;
		}
		FSessionRecord Record;
		FString Why;
		if (!ParseSession(*Text, Record, Why))
		{
			return ESessionState::Unknown;
		}
		if (OutRecord)
		{
			*OutRecord = Record;
		}
		const ELiveness Live = Probe(Record.Pid, Record.ProcessStart);
		if (Live == ELiveness::Alive)
		{
			return ESessionState::Open;
		}
		if (Live != ELiveness::Dead)
		{
			return ESessionState::Unknown;
		}
		return MarkerExists(Record.Marker) ? ESessionState::ClosedClean : ESessionState::Crashed;
	}

	FString BuildMarkerJson(const FMarkerRecord& R)
	{
		TArray<FString> Quoted;
		for (const FString& Layer : R.UnsavedLayers)
		{
			Quoted.Add(Quote(Layer));
		}
		return FString::Printf(TEXT("{\"closed_utc\":%s,\"deps_written\":%s,\"format\":%d,\"save_prompt\":%s,\"session_id\":%s,\"unsaved_layers\":[%s]}"),
			*Quote(R.ClosedUtc), R.bDepsWritten ? TEXT("true") : TEXT("false"), MarkerFormatVersion, *Quote(R.SavePrompt), *Quote(R.SessionId),
			*FString::Join(Quoted, TEXT(",")));
	}

	bool ParseMarkerArgument(const FString& MarkerPath, FString& OutSequenceDir, FString& OutSessionId)
	{
		const FString Path = NormaliseDir(MarkerPath.TrimQuotes());
		const FString File = FPaths::GetCleanFilename(Path);
		const FString SessionsDir = FPaths::GetPath(Path);
		const FString SyncDir = FPaths::GetPath(SessionsDir);
		if (!File.EndsWith(TEXT(".clean"), ESearchCase::IgnoreCase) || !FPaths::GetCleanFilename(SessionsDir).Equals(TEXT("sessions"), ESearchCase::IgnoreCase)
			|| !FPaths::GetCleanFilename(SyncDir).Equals(TEXT(".theatre_sync"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		const FString Id = File.LeftChop(6);
		if (!IsValidSessionId(Id))
		{
			return false;
		}
		OutSessionId = Id;
		OutSequenceDir = FPaths::GetPath(SyncDir);
		return !OutSequenceDir.IsEmpty();
	}
}
