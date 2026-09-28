// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// TheatreGenAnimDispatch — the shared C++<->Python call helper for the whole TheatreGenAnimTake
// feature (doc 53 Phase C projection + Phase E baker). Owned by unreal-engineer (Phase C); the Phase E
// baker worker codes against CallPython's signature as a fixed contract — see
// .crew/RUN-STATE.md Phase 4 for the exact text both workers were briefed against.
//
// WHY THIS FILE EXISTS AND ISN'T JUST UTheatreStatics::TheatreExecutePythonCmd.
//
// TheatreExecutePythonCmd/_Internal (TheatreStatics.h/.cpp) already exist and are used everywhere
// else in this plugin, but they have two properties that make them unsuitable for a caller that needs
// to DECODE a handler's structured (dict/list) return value and tell a genuine Python exception apart
// from a clean empty/None result:
//
//   1. EXCEPTION TEXT IS DROPPED. TheatreExecutePythonCmd_Internal calls
//      IPythonScriptPlugin::ExecPythonCommandEx and gets back a bool success flag plus
//      CmdEx.CommandResult. On failure (a Python exception unwound through theatre_dispatch), UE's
//      PythonScriptPlugin ALREADY put the formatted exception text into CommandResult (see
//      PythonScriptPlugin.cpp: on `!PyResult`, `PyUtil::LogPythonError(&InOutPythonCommand.CommandResult)`
//      runs before returning false) — but TheatreExecutePythonCmd_Internal ignores CommandResult
//      entirely on that path and returns a hardcoded empty FString instead (TheatreStatics.cpp, the
//      `if (!bSuccess) { UE_LOG(...); return FString::Printf(TEXT("")); }` branch — and that UE_LOG line
//      does not print CommandResult either). So today, a raised GenAnimError and a clean None return are
//      BOTH observed as "" by every existing caller — genuinely indistinguishable. This dispatch layer
//      needs the real message (it is what get_gen_anim_take/create_gen_anim_take's refusals read out on
//      an activation console command), so it goes through UTheatreStatics::TheatreExecutePythonCmdJson
//      instead — a new, ADDITIVE method on UTheatreStatics (declared in TheatreStatics.h, implemented in
//      TheatreStatics.cpp) that preserves bSuccess and CmdEx.CommandResult on BOTH paths. It duplicates
//      TheatreExecutePythonCmd_Internal's ~15 lines of payload-building rather than modifying that
//      shared, heavily-used method's control flow — a deliberate, reported tradeoff (see this session's
//      report): safer than risking every other call site's behaviour with no way to compile-check it.
//
//   2. THE WIRE FORMAT IS PYTHON repr(), NOT RAW JSON, AND NAIVE QUOTE-STRIPPING CORRUPTS BACKSLASHES.
//      UTheatreStatics::TheatreExecutePythonCmd_Internal always runs theatre_dispatch(...) under
//      EPythonCommandExecutionMode::EvaluateStatement (Py_eval_input). Verified against the UE5 GitHub
//      source (Tier 3, this session): PythonScriptPlugin.cpp's RunString unconditionally does
//      `InOutPythonCommand.CommandResult = PyUtil::PyObjectToUEStringRepr(PyResult);` for EvaluateStatement
//      — not str(), REPR, always, regardless of the evaluated type — and PyUtil::PyObjectToUEStringRepr
//      (PyUtil.cpp) is `PyObject_Repr(InPyObj)` with no special-casing for str. theatre_dispatch.py's
//      own theatre_dispatch() always returns a Python str (raw string for a str result, "" for None,
//      json.dumps(result) for everything else — theatre_dispatch.py:229-234), so what
//      ExecPythonCommandEx hands back is ALWAYS `repr(<that str>)`: a Python string LITERAL — quoted,
//      with every backslash and the delimiter quote character escaped per CPython's str.__repr__ rules.
//      This codebase's existing naive pattern elsewhere (e.g. UTheatreStatics::AddAnimationToLayer,
//      ListPrimsOnStage) strips only a leading/trailing quote character and lets it go at that — lossless
//      ONLY because none of those call sites' return values happen to carry an embedded backslash
//      (USD prim paths use forward slashes; a stringified Python bool has none either). The genanim
//      handlers this file calls DO return Windows file paths with backslashes (bake cache path,
//      genanim_file) inside their returned dict, and json.dumps has ALREADY escaped each literal
//      backslash as two characters in the JSON text before repr() escapes each of THOSE two characters
//      again — so naive stripping would silently double every backslash in a decoded path. UnescapePythonStrRepr
//      below performs the FULL reverse of CPython's string-literal escaping (not just a quote strip) so a
//      round-tripped path is byte-identical to what Python authored.
// =====================================================================================

#include "Blocking/TheatreGenAnimDispatch.h"

#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreStatics.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimDispatch, Log, All);

namespace TheatreGenAnim
{
	/**
	 * Reverse CPython's str.__repr__ output back to the raw string it represents. See this file's
	 * top-of-file comment (point 2) for why a naive "strip the outer quote" is not enough here.
	 *
	 * Handles the escapes CPython's repr() actually emits for a plain (non-bytes) str: \\, the
	 * delimiter quote (\' or \", whichever repr chose), \n \r \t \a \b \f \v, and \xHH. json.dumps runs
	 * with its default ensure_ascii=True, so any non-ASCII codepoint in the underlying string is
	 * already an ASCII "\uXXXX" ESCAPE SEQUENCE (six literal ASCII characters) inside the JSON text by
	 * the time repr() sees it — repr only doubles the leading backslash of that sequence (an ordinary
	 * backslash char), never re-encodes the hex digits, so this function does not need to understand
	 * \u / \U itself for that case to round-trip correctly. An unrecognised escape is kept literally
	 * (backslash + the character) rather than silently dropped, so a genuine gap here breaks the
	 * subsequent JSON parse LOUDLY instead of quietly corrupting one character.
	 */
	bool UnescapePythonStrRepr(const FString& InRepr, FString& OutValue, FString& OutError)
	{
		FString Trimmed = InRepr;
		Trimmed.TrimStartAndEndInline();
		if (Trimmed.Len() < 2)
		{
			OutError = FString::Printf(TEXT("repr text too short to be a quoted Python string: '%s'"), *InRepr);
			return false;
		}

		const TCHAR Quote = Trimmed[0];
		if ((Quote != TEXT('\'') && Quote != TEXT('"')) || Trimmed[Trimmed.Len() - 1] != Quote)
		{
			OutError = FString::Printf(TEXT("repr text is not a quoted Python string: '%s'"), *InRepr);
			return false;
		}

		const int32 ContentEnd = Trimmed.Len() - 1; // exclusive; Trimmed[ContentEnd] is the closing quote
		OutValue.Reset(Trimmed.Len());

		auto HexDigit = [](TCHAR C) -> int32
		{
			if (C >= TEXT('0') && C <= TEXT('9')) return C - TEXT('0');
			if (C >= TEXT('a') && C <= TEXT('f')) return 10 + (C - TEXT('a'));
			if (C >= TEXT('A') && C <= TEXT('F')) return 10 + (C - TEXT('A'));
			return -1;
		};

		for (int32 i = 1; i < ContentEnd; ++i)
		{
			const TCHAR C = Trimmed[i];
			if (C != TEXT('\\'))
			{
				OutValue.AppendChar(C);
				continue;
			}
			++i;
			if (i >= ContentEnd)
			{
				OutError = FString::Printf(TEXT("repr text ends with a dangling backslash: '%s'"), *InRepr);
				return false;
			}
			const TCHAR Esc = Trimmed[i];
			switch (Esc)
			{
			case TEXT('\\'): OutValue.AppendChar(TEXT('\\')); break;
			case TEXT('\''): OutValue.AppendChar(TEXT('\'')); break;
			case TEXT('"'):  OutValue.AppendChar(TEXT('"'));  break;
			case TEXT('n'):  OutValue.AppendChar(TEXT('\n')); break;
			case TEXT('r'):  OutValue.AppendChar(TEXT('\r')); break;
			case TEXT('t'):  OutValue.AppendChar(TEXT('\t')); break;
			case TEXT('a'):  OutValue.AppendChar(static_cast<TCHAR>(0x07)); break;
			case TEXT('b'):  OutValue.AppendChar(static_cast<TCHAR>(0x08)); break;
			case TEXT('f'):  OutValue.AppendChar(static_cast<TCHAR>(0x0C)); break;
			case TEXT('v'):  OutValue.AppendChar(static_cast<TCHAR>(0x0B)); break;
			case TEXT('0'):  OutValue.AppendChar(static_cast<TCHAR>(0x00)); break;
			case TEXT('x'):
				{
					if (i + 2 >= ContentEnd)
					{
						OutError = FString::Printf(TEXT("truncated \\x escape in repr text: '%s'"), *InRepr);
						return false;
					}
					const int32 Hi = HexDigit(Trimmed[i + 1]);
					const int32 Lo = HexDigit(Trimmed[i + 2]);
					if (Hi < 0 || Lo < 0)
					{
						OutError = FString::Printf(TEXT("malformed \\x escape in repr text: '%s'"), *InRepr);
						return false;
					}
					OutValue.AppendChar(static_cast<TCHAR>((Hi << 4) | Lo));
					i += 2;
					break;
				}
			default:
				// CPython's repr() of a plain str never emits an escape outside the set above. Keep both
				// characters literally -- visibly wrong (breaks the JSON parse below) rather than
				// silently wrong (a dropped backslash).
				OutValue.AppendChar(TEXT('\\'));
				OutValue.AppendChar(Esc);
				break;
			}
		}
		return true;
	}
}

namespace TheatreGenAnim
{
	bool CallPython(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, TSharedPtr<FJsonValue>& OutResult, FString& OutError)
	{
		OutResult.Reset();
		OutError.Reset();

		if (!IsInGameThread())
		{
			OutError = FString::Printf(TEXT("%s: CallPython must run on the game thread"), *Cmd);
			UE_LOG(LogTheatreGenAnimDispatch, Error, TEXT("%s"), *OutError);
			return false;
		}

		UE_LOG(LogTheatreGenAnimDispatch, Log, TEXT("CallPython: %s (%d kwarg(s))"), *Cmd, Kwargs->Values.Num());

		FString Wire;
		const bool bSuccess = UTheatreStatics::TheatreExecutePythonCmdJson(Cmd, Kwargs, Wire);
		if (!bSuccess)
		{
			OutError = FString::Printf(TEXT("%s: Python exception: %s"), *Cmd, *Wire);
			UE_LOG(LogTheatreGenAnimDispatch, Error, TEXT("%s"), *OutError);
			return false;
		}

		FString Decoded, UnescapeError;
		if (!UnescapePythonStrRepr(Wire, Decoded, UnescapeError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Cmd, *UnescapeError);
			UE_LOG(LogTheatreGenAnimDispatch, Error, TEXT("%s"), *OutError);
			return false;
		}

		if (Decoded.IsEmpty())
		{
			// theatre_dispatch returns "" for a handler that returned None (theatre_dispatch.py:230-231).
			OutError = FString::Printf(TEXT("%s: handler returned None"), *Cmd);
			UE_LOG(LogTheatreGenAnimDispatch, Error, TEXT("%s"), *OutError);
			return false;
		}

		// theatre_dispatch's contract (theatre_dispatch.py:232-234): a handler returning a str is passed through RAW,
		// everything else is json.dumps'd. So text that is not JSON IS the string result (e.g.
		// new_gen_anim_cache_path's path, 2026-09-26 first bake) - not an error. Known ambiguity, accepted: a str
		// result that happens to be valid JSON text ("123", "true") decodes as that JSON value instead.
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Decoded);
		if (!FJsonSerializer::Deserialize(Reader, OutResult) || !OutResult.IsValid())
		{
			OutResult = MakeShared<FJsonValueString>(Decoded);
		}

		UE_LOG(LogTheatreGenAnimDispatch, Verbose, TEXT("CallPython: %s -> %s"), *Cmd, *Decoded);
		return true;
	}
}
