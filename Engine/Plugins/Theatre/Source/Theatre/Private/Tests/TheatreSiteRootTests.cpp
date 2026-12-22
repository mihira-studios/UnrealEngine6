// Copyright Mihira Visual Labs Pvt Ltd.

// TheatreSiteRoot::Normalize against the golden file shared with theatre_py's twin:
//   <THEATRE_PY_API>/theatre_py/tests/data/site_root_vectors.json
// A JSON array of {"in": "<str>", "out": "T:"} or {"in": "<str>", "error": "<kind>"}.
// THEATRE_PY_API is the directory CONTAINING the theatre_py package (e.g. C:/dev/python). Unset env var or a missing
// file FAILS the test, naming the path: a shared-vector test that silently passes proves nothing.

#include "TheatreSiteRoot.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSiteRootVectorsTest,
	"Theatre.SiteRoot.Vectors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSiteRootVectorsTest::RunTest(const FString&)
{
	const FString ApiRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("THEATRE_PY_API"));
	if (ApiRoot.IsEmpty())
	{
		AddError(TEXT("THEATRE_PY_API is not set; cannot find <THEATRE_PY_API>/theatre_py/tests/data/site_root_vectors.json"));
		return false;
	}
	const FString Path = FPaths::Combine(ApiRoot, TEXT("theatre_py"), TEXT("tests"), TEXT("data"), TEXT("site_root_vectors.json"));

	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		AddError(FString::Printf(TEXT("Golden file missing or unreadable: %s"), *Path));
		return false;
	}

	TArray<TSharedPtr<FJsonValue>> Entries;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Entries))
	{
		AddError(FString::Printf(TEXT("Golden file is not a JSON array: %s"), *Path));
		return false;
	}
	if (Entries.IsEmpty())
	{
		AddError(FString::Printf(TEXT("Golden file has no vectors: %s"), *Path));
		return false;
	}

	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* ObjPtr = nullptr;
		if (!Entries[Index].IsValid() || !Entries[Index]->TryGetObject(ObjPtr) || !ObjPtr || !ObjPtr->IsValid())
		{
			AddError(FString::Printf(TEXT("vector %d is not an object"), Index));
			continue;
		}
		const FJsonObject& Obj = **ObjPtr;

		FString In;
		if (!Obj.TryGetStringField(TEXT("in"), In))
		{
			AddError(FString::Printf(TEXT("vector %d has no string \"in\""), Index));
			continue;
		}

		FString WantOut, WantError;
		const bool bHasOut = Obj.TryGetStringField(TEXT("out"), WantOut);
		const bool bHasError = Obj.TryGetStringField(TEXT("error"), WantError);
		if (bHasOut == bHasError)
		{
			AddError(FString::Printf(TEXT("vector %d (\"%s\") needs exactly one of \"out\" / \"error\""), Index, *In));
			continue;
		}

		FString GotOut, GotKind;
		const bool bOk = TheatreSiteRoot::Normalize(In, GotOut, GotKind);
		const FString Label = FString::Printf(TEXT("vector %d in=\"%s\""), Index, *In);
		if (bHasOut)
		{
			TestTrue(Label + TEXT(" accepted"), bOk);
			TestEqual(Label + TEXT(" root"), GotOut, WantOut);
		}
		else
		{
			TestFalse(Label + TEXT(" refused"), bOk);
			TestEqual(Label + TEXT(" error kind"), GotKind, WantError);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
