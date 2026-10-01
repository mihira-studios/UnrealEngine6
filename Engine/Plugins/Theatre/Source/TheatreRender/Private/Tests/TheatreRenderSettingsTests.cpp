// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "TheatreRenderSettings.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// Plan 61 P4.1 V14 cases (i), (ii), (vi) plus the refusal paths, against the pure resolver. Run with
// "Automation RunTests Theatre.Render" (Session Frontend or -ExecCmds).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRenderResolutionTest, "Theatre.Render.ResolveOutputResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRenderResolutionTest::RunTest(const FString& Parameters)
{
	// cor sc_01 filmback (all five cameras).
	constexpr double HAp = 24.89;
	constexpr double VAp = 10.41;

	auto Resolve = [](const FTheatreRenderResolutionPolicy& Policy, double W, double H, FIntPoint& Out)
	{
		FString Error;
		return TheatreRender::ResolveOutputResolution(Policy, W, H, Out, Error);
	};

	auto TestSize = [this](const TCHAR* What, const FIntPoint& Got, const FIntPoint& Want)
	{
		TestTrue(FString::Printf(TEXT("%s (got %s)"), What, *Got.ToString()), Got == Want);
	};

	FTheatreRenderResolutionPolicy Policy;
	FIntPoint Size;

	// (i) FitWidth 1920 -> 1920 x 804 (803.06 rounds to even 804), the size S5 proved band-free.
	TestTrue(TEXT("(i) FitWidth resolves"), Resolve(Policy, HAp, VAp, Size));
	TestSize(TEXT("(i) FitWidth 1920 x 804"), Size, FIntPoint(1920, 804));

	// (ii) FitHeight 1080 -> width from the 2.391 aspect, even: 1080 * 2.39097 = 2582.25 -> 2582.
	Policy.Mode = ETheatreRenderResolutionMode::FitHeight;
	Policy.Anchor = 1080;
	TestTrue(TEXT("(ii) FitHeight resolves"), Resolve(Policy, HAp, VAp, Size));
	TestSize(TEXT("(ii) FitHeight 2582 x 1080"), Size, FIntPoint(2582, 1080));
	TestEqual(TEXT("(ii) FitHeight width even"), Size.X % 2, 0);

	// (vi) RoundToEven off -> un-rounded value; odd sizes allowed. FitWidth 1919: 1919 * 0.418240 = 802.6 -> 803.
	Policy.Mode = ETheatreRenderResolutionMode::FitWidth;
	Policy.Anchor = 1919;
	Policy.bRoundToEven = false;
	TestTrue(TEXT("(vi) no rounding resolves"), Resolve(Policy, HAp, VAp, Size));
	TestSize(TEXT("(vi) FitWidth 1919 x 803"), Size, FIntPoint(1919, 803));

	// Explicit ignores the filmback, even an invalid one.
	Policy = FTheatreRenderResolutionPolicy();
	Policy.Mode = ETheatreRenderResolutionMode::Explicit;
	Policy.Explicit = FIntPoint(2048, 858);
	TestTrue(TEXT("Explicit resolves without a filmback"), Resolve(Policy, 0.0, 0.0, Size));
	TestSize(TEXT("Explicit unchanged"), Size, FIntPoint(2048, 858));

	// Refusals: never a substituted size.
	Policy.Explicit = FIntPoint(1921, 1080);
	TestFalse(TEXT("Explicit odd with RoundToEven refuses"), Resolve(Policy, HAp, VAp, Size));
	Policy.Explicit = FIntPoint(0, 1080);
	TestFalse(TEXT("Explicit non-positive refuses"), Resolve(Policy, HAp, VAp, Size));

	Policy = FTheatreRenderResolutionPolicy();
	TestFalse(TEXT("FitWidth zero filmback refuses"), Resolve(Policy, 0.0, VAp, Size));
	TestFalse(TEXT("FitWidth NaN filmback refuses"), Resolve(Policy, HAp, std::numeric_limits<double>::quiet_NaN(), Size));
	Policy.Anchor = 1;
	TestFalse(TEXT("Anchor below 2 refuses"), Resolve(Policy, HAp, VAp, Size));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
