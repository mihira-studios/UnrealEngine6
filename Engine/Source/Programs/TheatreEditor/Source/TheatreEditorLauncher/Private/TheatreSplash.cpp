// Copyright Mihira Studios. All Rights Reserved.

#include "TheatreSplash.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSplash, Log, All);

FTheatreSplash& FTheatreSplash::Get()
{
	static FTheatreSplash Instance;
	return Instance;
}

#if PLATFORM_WINDOWS

#include "Windows/WindowsHWrapper.h"
#include "Microsoft/COMPointer.h"
#include "Windows/AllowWindowsPlatformTypes.h"

THIRD_PARTY_INCLUDES_START
#include <d2d1.h>
// dwrite_1.h, NOT dwrite_3.h. UBT defines NTDDI_VERSION as TargetWindowsVersion << 16
// (UEBuildWindows.cs:493-497) = NTDDI_WIN10, and the whole font-set API - IDWriteFactory5,
// IDWriteFontSetBuilder1::AddFontFile - sits behind #if NTDDI_VERSION >= NTDDI_WIN10_RS2/RS3/RS4
// (dwrite_3.h:2045, 2402, 3490). dwrite_3.h does not even self-compile at this level. Raising the macro
// is not an option: WindowsPlatform.TargetWindowsMinorVersion is [RequiresUniqueBuildEnvironment], which
// would force a separate build environment for every engine module - exactly what this target's
// "never force an engine rebuild" rule forbids. dwrite.h has NO version gates at all and carries
// everything we need; dwrite_1.h adds IDWriteTextLayout1 (letter spacing), also ungated.
#include <dwrite_1.h>
#include <wincodec.h>
#include <dwmapi.h>
THIRD_PARTY_INCLUDES_END

// Linked here rather than in the .Build.cs to keep the whole feature to one translation unit. This
// mirrors WindowsPlatformSplash.cpp, which links windowscodecs.lib the same way. Note that gdi32,
// ole32, user32 and dwmapi are already linked globally for every Win64 target
// (UEBuildWindows.cs:2076-2113); these three are not.
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace TheatreSplashInternal
{
	static const TCHAR* const WindowClassName = TEXT("TheatreSplashScreenClass");
	static const TCHAR* const WindowTitle = TEXT("Theatre");

	/** Both relative to FPaths::EngineContentDir(). Deployed from External/TheatreBranding by tools/apply_branding.ps1. */
	static const TCHAR* const BackgroundRelativePath = TEXT("Splash/TheatreSplash.png");
	static const TCHAR* const FontRelativePath = TEXT("Splash/Fonts/Inter-Medium.ttf");

	/**
	 * Asset pixels per DIP for the background art.
	 *
	 * The layout below is authored in DIPs; this is what converts the asset's pixel size into that space.
	 * 1.0 means the art is authored at 100% (the current 1440x640 asset -> a 1440x640 DIP layout). If the
	 * art is ever re-exported at 2x FOR THE SAME CROP (2880x1280), set this to 2.0: the DIP layout, and
	 * therefore every text position below, stays identical while the raster gets sharper on scaled displays.
	 *
	 * NOTE the crop caveat: TheatreBranding also holds a 2504x1252 master, which is 2.00:1 against this
	 * asset's 2.25:1. It is a DIFFERENT crop, not a higher-res version, so it cannot be swapped in by
	 * changing this number alone.
	 */
	static constexpr float BackgroundDesignScale = 1.0f;

	/**
	 * *** THE KNOB FOR OVERALL SPLASH SIZE. *** Multiplier on the whole presentation, art and text together.
	 *
	 * 1.0 renders the DIP layout at its authored size (1440x640 on a 100% display, which is 75% of the width
	 * of a 1920 screen - large). 0.75 gives 1080x480, 0.6 gives 864x384.
	 *
	 * It works by scaling the DIP->pixel mapping rather than the layout itself, which is what makes it the
	 * right lever: every text size and rect is expressed in DIPs, so they scale with the art and the
	 * composition is preserved exactly. Text stays crisp at any value because DirectWrite renders vectors at
	 * the final size, and the background gets *sharper* below 1.0 because a downscale of the 1440-wide asset
	 * is filtered rather than interpolated up.
	 *
	 * Prefer changing this over re-exporting the art smaller: keeping the large asset is what lets a 150%
	 * display consume the extra detail instead of upscaling a small one.
	 */
	static constexpr float SplashScale = 0.75f;

	/**
	 * Shown as the version line. Three candidate sources disagree - Theatre.uplugin's VersionName is "1.0",
	 * the branch is Theatre-3.2.0, and the reverted engine-hook commit displayed "2.3.0" - so this is a
	 * deliberate single point of truth rather than a guess spread across the codebase. Update on release.
	 */
	static const TCHAR* const TheatreVersionString = TEXT("3.2.0");

	/** Owned by the game thread. */
	static HANDLE Thread = nullptr;
	static HANDLE WindowCreatedEvent = nullptr;
	static HWND ZOrderGuard = nullptr;

	/** Written by the splash thread, read by the game thread only to decide whether to post messages. */
	static HWND Wnd = nullptr;

	/** Status line and progress floor, shared: game thread writes, splash thread reads while painting. */
	static FCriticalSection StatusLock;
	static FText Status;
	static float ProgressFloor = 0.0f;

	/** Animation state. Splash thread only - never touched by the game thread. */
	static float DisplayedProgress = 0.0f;
	static double LastAnimateTime = 0.0;

	/**
	 * How far past the announced floor the bar is allowed to creep, and how fast it approaches that limit
	 * (as an exponential time constant in seconds).
	 *
	 * The bound is the honesty mechanism: the bar can never imply more than one stage of progress beyond
	 * what actually happened, so an unexpectedly long phase makes it visibly ease to a stop rather than
	 * sail on to 99%. Raising CreepSpan buys smoother motion at the cost of that guarantee.
	 */
	static constexpr float ProgressCreepSpan = 0.20f;
	static constexpr float ProgressCreepTimeConstant = 6.0f;

	/** Smallest floor movement worth a repaint. Keeps the high-frequency module-load signal cheap. */
	static constexpr float ProgressEpsilon = 0.002f;

	/**
	 * Bar colours. Fill is the brand purple #5B4593; the track is the same colour at low alpha so it reads as
	 * one component rather than two. If the track needs more definition against dark art, white at ~0.15 is
	 * the other sensible choice - change TrackOpacity/TrackColor here, nowhere else.
	 */
	static constexpr uint32 ProgressFillRgb = 0x5B4593;
	static constexpr float ProgressTrackOpacity = 0.22f;

	/** Repaint cadence for the bar animation. ~20fps is ample for a slow bar and costs a full-surface blit. */
	static constexpr uint32 AnimationTimerId = 1;
	static constexpr uint32 AnimationTimerMs = 50;

	/** Geometry, resolved once on the splash thread before the window is created. */
	static FIntPoint BackgroundPixelSize = FIntPoint::ZeroValue;
	static FVector2f LayoutSizeDips = FVector2f::ZeroVector;
	static uint32 WindowDpi = 96;

	/**
	 * The DIP->pixel mapping actually used, i.e. monitor DPI folded together with SplashScale, and the window
	 * size it produces. Both are computed ONCE before the window is created and then reused, so the window
	 * and the render target cannot disagree by a rounding step.
	 */
	static float RenderDpi = 96.0f;
	static FIntPoint WindowPixelSize = FIntPoint::ZeroValue;

	/** Device-independent resources. Created once on the splash thread. */
	static TComPtr<ID2D1Factory> D2DFactory;
	static TComPtr<IWICImagingFactory> WicFactory;
	static TComPtr<IDWriteFactory> DWriteFactory;
	static TComPtr<IDWriteFontCollectionLoader> FontLoader;
	static TComPtr<IDWriteFontCollection> FontCollection;
	static FString FontFamilyName;
	/** Kept alive so the device bitmap can be rebuilt after a D2DERR_RECREATE_TARGET. */
	static TComPtr<IWICFormatConverter> BackgroundSource;

	/** Device-dependent resources. Dropped and rebuilt on device loss. */
	static TComPtr<ID2D1HwndRenderTarget> RenderTarget;
	static TComPtr<ID2D1Bitmap> BackgroundBitmap;
	static TComPtr<ID2D1SolidColorBrush> TextBrush;
	static TComPtr<ID2D1SolidColorBrush> ProgressBrush;

	/** One text style. Sizes and tracking are in DIPs, so they equal the designer's px values. */
	struct FSplashTextStyle
	{
		float SizeDips;
		float TrackingDips;
		DWRITE_FONT_WEIGHT Weight;
		DWRITE_TEXT_ALIGNMENT Alignment;
		float Opacity;
	};

	/** One drawn line. Rect is in DIPs, in the layout space defined by BackgroundDesignScale. */
	struct FSplashTextLine
	{
		D2D1_RECT_F Rect;
		FSplashTextStyle Style;
		/** Static text. Empty means "draw the live status line instead". */
		FText Text;
		TComPtr<IDWriteTextFormat> Format;

		/**
		 * Cached layout, rebuilt only when the string changes. Now that the window repaints continuously to
		 * animate the bar, building four layouts per frame would be pure waste on a machine that is already
		 * busy compiling shaders.
		 */
		TComPtr<IDWriteTextLayout> CachedLayout;
		FString CachedText;
	};

	static TArray<FSplashTextLine> TextLines;

	/** Progress bar geometry, in DIPs, in the same layout space as the text. */
	static D2D1_RECT_F ProgressBarRect = D2D1::RectF();

	/**
	 * The whole layout, in DIPs. Two knobs to tune against the comp: the rects here, and Alignment in each
	 * style (DWRITE_TEXT_ALIGNMENT_CENTER centers within the rect). Everything scales with monitor DPI
	 * automatically, so these numbers are resolution-independent.
	 */
	static void BuildTextLayout()
	{
		TextLines.Reset();

		const float Width = LayoutSizeDips.X;
		const float Height = LayoutSizeDips.Y;
		const float MarginX = 48.0f;
		const float Right = Width - MarginX;

		// Spec from design: Inter Medium, #ffffff at 100%, 0.2px tracking. Left-aligned bottom cluster is a
		// deliberate placeholder for the exact comp - switch Alignment to CENTER per line if that is wanted.
		const FSplashTextStyle TitleStyle{ 20.0f, 0.2f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, 1.0f };
		const FSplashTextStyle BodyStyle{ 12.0f, 0.2f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, 1.0f };
		const FSplashTextStyle SmallStyle{ 10.0f, 0.2f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, 1.0f };

		TextLines.Add({ D2D1::RectF(MarginX, Height - 132.0f, Right, Height - 104.0f), TitleStyle,
			NSLOCTEXT("Theatre", "SplashName", "Theatre"), nullptr });

		TextLines.Add({ D2D1::RectF(MarginX, Height - 100.0f, Right, Height - 80.0f), BodyStyle,
			FText::FromString(TheatreVersionString), nullptr });

		TextLines.Add({ D2D1::RectF(MarginX, Height - 76.0f, Right, Height - 58.0f), SmallStyle,
			NSLOCTEXT("Theatre", "SplashCopyright", "© Mihira Visual Labs"), nullptr });

		// Live status line - empty Text marks it. Kept last so it reads as the active row.
		TextLines.Add({ D2D1::RectF(MarginX, Height - 44.0f, Right, Height - 22.0f), BodyStyle,
			FText::GetEmpty(), nullptr });

		// Progress bar: a thin rule under the status line, spanning the same gutters.
		ProgressBarRect = D2D1::RectF(MarginX, Height - 16.0f, Right, Height - 13.0f);
	}

	/**
	 * Makes the process per-monitor DPI aware BEFORE our window is created.
	 *
	 * Without this the splash visibly resizes partway through boot. TheatreEditor is a TargetType.Editor
	 * target, and UBT attaches the -dpiaware manifest only to Game/Client targets
	 * (UEBuildWindows.cs:1504-1522), so Default-Win64.manifest applies and it declares no DPI awareness at
	 * all. The process therefore starts DPI-UNAWARE: we ask for a pixel size and Windows DPI-virtualizes the
	 * window, stretching it by the monitor scale factor. Later FSlateApplication::Create calls
	 * FPlatformApplicationMisc::SetHighDPIMode (SlateApplication.cpp:1035 ->
	 * WindowsPlatformApplicationMisc.cpp:292), which sets PROCESS_PER_MONITOR_DPI_AWARE; virtualization stops
	 * and the live window snaps down to true pixels.
	 *
	 * We set the SAME awareness the engine sets, only earlier, so the end state is unchanged and just the
	 * jump disappears. Deliberately V1, not V2: PerMonitorV2 also changes non-client-area scaling
	 * process-wide, which this fix does not need. Resolved via GetProcAddress because the declaration is
	 * gated on the Windows SDK version.
	 */
	static void EnsureProcessDpiAware()
	{
		using FSetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);

		// DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE is the documented sentinel (DPI_AWARENESS_CONTEXT)-3.
		HANDLE const PerMonitorAwareContext = reinterpret_cast<HANDLE>(static_cast<intptr_t>(-3));

		if (HMODULE User32 = GetModuleHandle(TEXT("user32.dll")))
		{
			if (FSetProcessDpiAwarenessContext SetContext = reinterpret_cast<FSetProcessDpiAwarenessContext>(
				(void*)GetProcAddress(User32, "SetProcessDpiAwarenessContext")))
			{
				// Fails harmlessly (ERROR_ACCESS_DENIED) when awareness is already established - by a
				// manifest, or because Show() ran twice - in which case there is nothing to fix.
				SetContext(PerMonitorAwareContext);
				return;
			}
		}

		UE_LOG(LogTheatreSplash, Verbose,
			TEXT("Could not set per-monitor DPI awareness; the splash may be DPI-virtualized until Slate starts."));
	}

	/**
	 * DPI of the primary monitor, which is the one we centre on. GetDpiForSystem lives in user32 (globally
	 * linked) unlike GetDpiForMonitor, which would pull in shcore.lib; it is resolved dynamically for the
	 * same SDK-gating reason as above. 96 (100%) is the correct fallback.
	 */
	static uint32 GetPrimaryMonitorDpi()
	{
		using FGetDpiForSystem = UINT(WINAPI*)();

		if (HMODULE User32 = GetModuleHandle(TEXT("user32.dll")))
		{
			if (FGetDpiForSystem GetDpi = reinterpret_cast<FGetDpiForSystem>(
				(void*)GetProcAddress(User32, "GetDpiForSystem")))
			{
				const UINT Dpi = GetDpi();
				if (Dpi > 0)
				{
					return static_cast<uint32>(Dpi);
				}
			}
		}

		return 96;
	}

	/**
	 * The application icon, for the taskbar and alt-tab entries.
	 * The file fallback exists only for a target that somehow shipped without the resource compiled in.
	 */
	static HICON LoadAppIcon(HINSTANCE InInstance, int32 InWidth, int32 InHeight)
	{
		// IDICON_UEGame, from Runtime/Launch/Resources/Windows/resource.h:15. Hardcoded because that header
		// is not on this module's include path; the value is part of the engine's resource contract.
		constexpr int32 IconResourceId = 123;

		if (HICON Icon = static_cast<HICON>(LoadImage(InInstance, MAKEINTRESOURCE(IconResourceId),
			IMAGE_ICON, InWidth, InHeight, 0)))
		{
			return Icon;
		}

		const FString IconPath = FPaths::ConvertRelativePathToFull(
			FPaths::EngineDir() / TEXT("Build/Windows/Resources/Default.ico"));

		return static_cast<HICON>(LoadImage(nullptr, *IconPath, IMAGE_ICON, InWidth, InHeight, LR_LOADFROMFILE));
	}

	/** Decodes the splash art into a device-independent WIC source. Splash thread only. */
	static bool LoadBackground()
	{
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir() / BackgroundRelativePath);

		TComPtr<IWICBitmapDecoder> Decoder;
		if (FAILED(WicFactory->CreateDecoderFromFilename(*Path, nullptr, GENERIC_READ,
			WICDecodeMetadataCacheOnLoad, &Decoder)))
		{
			UE_LOG(LogTheatreSplash, Warning, TEXT("Splash art not found or undecodable: '%s'. No splash will be shown."), *Path);
			return false;
		}

		TComPtr<IWICBitmapFrameDecode> Frame;
		if (FAILED(Decoder->GetFrame(0, &Frame)))
		{
			return false;
		}

		TComPtr<IWICFormatConverter> Converter;
		if (FAILED(WicFactory->CreateFormatConverter(&Converter)))
		{
			return false;
		}

		if (FAILED(Converter->Initialize(Frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
			nullptr, 0.0f, WICBitmapPaletteTypeMedianCut)))
		{
			return false;
		}

		UINT Width = 0;
		UINT Height = 0;
		if (FAILED(Converter->GetSize(&Width, &Height)) || Width == 0 || Height == 0)
		{
			return false;
		}

		BackgroundSource = Converter;
		BackgroundPixelSize = FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height));
		LayoutSizeDips = FVector2f(Width / BackgroundDesignScale, Height / BackgroundDesignScale);
		return true;
	}

	/**
	 * Builds a private font collection containing ONLY our shipped Inter file, then reads the family name
	 * back out of it.
	 *
	 * Reading the name rather than hardcoding it is the point: GDI's four-styles-per-family limit is what
	 * made Inter's non-RIBBI weights show up under invented names like "Inter 18pt Medium", and guessing that
	 * string wrong is a silent failure. DirectWrite has no such limit and we ask the file what it is called,
	 * so the class of bug cannot occur. No system install is involved either.
	 */
	/**
	 * Enumerates exactly one font file - the Inter we ship. DWrite calls this to walk a custom collection.
	 *
	 * NOTE on lifetime for both this class and the loader below: RefCount starts at ZERO, not one, because
	 * UE's TComPtr AddRefs in its raw-pointer constructor (COMPointer.h:36-43). Starting at one and wrapping
	 * in a TComPtr would leak the object. Do not "fix" this to 1.
	 */
	class FSplashFontFileEnumerator final : public IDWriteFontFileEnumerator
	{
	public:
		FSplashFontFileEnumerator(IDWriteFactory* InFactory, const FString& InPath)
			: RefCount(0)
			, Factory(InFactory)
			, Path(InPath)
			, bConsumed(false)
		{
			if (Factory != nullptr)
			{
				Factory->AddRef();
			}
		}

		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Riid, void** OutObject) override
		{
			if (OutObject == nullptr)
			{
				return E_INVALIDARG;
			}

			if (Riid == __uuidof(IDWriteFontFileEnumerator) || Riid == __uuidof(IUnknown))
			{
				*OutObject = this;
				AddRef();
				return S_OK;
			}

			*OutObject = nullptr;
			return E_NOINTERFACE;
		}

		ULONG STDMETHODCALLTYPE AddRef() override
		{
			return static_cast<ULONG>(FPlatformAtomics::InterlockedIncrement(&RefCount));
		}

		ULONG STDMETHODCALLTYPE Release() override
		{
			const int32 Remaining = FPlatformAtomics::InterlockedDecrement(&RefCount);
			if (Remaining == 0)
			{
				delete this;
			}
			return static_cast<ULONG>(Remaining);
		}

		HRESULT STDMETHODCALLTYPE MoveNext(BOOL* bOutHasCurrentFile) override
		{
			if (bOutHasCurrentFile == nullptr)
			{
				return E_INVALIDARG;
			}

			*bOutHasCurrentFile = FALSE;
			CurrentFile = nullptr;

			if (bConsumed || Factory == nullptr)
			{
				return S_OK;
			}
			bConsumed = true;

			// CreateFontFileReference is on the BASE IDWriteFactory - no version gate.
			if (FAILED(Factory->CreateFontFileReference(*Path, nullptr, &CurrentFile)))
			{
				return E_FAIL;
			}

			*bOutHasCurrentFile = TRUE;
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE GetCurrentFontFile(IDWriteFontFile** OutFontFile) override
		{
			if (OutFontFile == nullptr)
			{
				return E_INVALIDARG;
			}

			if (!CurrentFile.IsValid())
			{
				*OutFontFile = nullptr;
				return E_FAIL;
			}

			*OutFontFile = CurrentFile;
			(*OutFontFile)->AddRef();
			return S_OK;
		}

	private:
		~FSplashFontFileEnumerator()
		{
			if (Factory != nullptr)
			{
				Factory->Release();
			}
		}

		int32 RefCount;
		IDWriteFactory* Factory;
		FString Path;
		bool bConsumed;
		TComPtr<IDWriteFontFile> CurrentFile;
	};

	/** Hands DWrite an enumerator over our single font file. See the refcount note above. */
	class FSplashFontCollectionLoader final : public IDWriteFontCollectionLoader
	{
	public:
		explicit FSplashFontCollectionLoader(const FString& InPath)
			: RefCount(0)
			, Path(InPath)
		{
		}

		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Riid, void** OutObject) override
		{
			if (OutObject == nullptr)
			{
				return E_INVALIDARG;
			}

			if (Riid == __uuidof(IDWriteFontCollectionLoader) || Riid == __uuidof(IUnknown))
			{
				*OutObject = this;
				AddRef();
				return S_OK;
			}

			*OutObject = nullptr;
			return E_NOINTERFACE;
		}

		ULONG STDMETHODCALLTYPE AddRef() override
		{
			return static_cast<ULONG>(FPlatformAtomics::InterlockedIncrement(&RefCount));
		}

		ULONG STDMETHODCALLTYPE Release() override
		{
			const int32 Remaining = FPlatformAtomics::InterlockedDecrement(&RefCount);
			if (Remaining == 0)
			{
				delete this;
			}
			return static_cast<ULONG>(Remaining);
		}

		HRESULT STDMETHODCALLTYPE CreateEnumeratorFromKey(IDWriteFactory* InFactory, void const* /*Key*/,
			UINT32 /*KeySize*/, IDWriteFontFileEnumerator** OutEnumerator) override
		{
			if (OutEnumerator == nullptr)
			{
				return E_INVALIDARG;
			}

			FSplashFontFileEnumerator* Enumerator = new FSplashFontFileEnumerator(InFactory, Path);
			Enumerator->AddRef(); // The caller owns this reference.
			*OutEnumerator = Enumerator;
			return S_OK;
		}

	private:
		~FSplashFontCollectionLoader() = default;

		int32 RefCount;
		FString Path;
	};

	static bool LoadFont()
	{
		if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
			reinterpret_cast<IUnknown**>(&DWriteFactory))))
		{
			return false;
		}

		const FString FontPath = FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir() / FontRelativePath);

		if (!FPaths::FileExists(FontPath))
		{
			UE_LOG(LogTheatreSplash, Warning, TEXT("Splash font not found: '%s'. Falling back to a system font."), *FontPath);
			return false;
		}

		// A private collection built from our own file: no system install, and nothing here depends on an
		// NTDDI level above this target's.
		FontLoader = new FSplashFontCollectionLoader(FontPath);

		// The key just has to identify the collection to DWrite; the path serves, and it only needs to stay
		// valid for the duration of this call.
		const void* CollectionKey = *FontPath;
		const UINT32 CollectionKeySize = static_cast<UINT32>((FontPath.Len() + 1) * sizeof(TCHAR));

		if (FAILED(DWriteFactory->RegisterFontCollectionLoader(FontLoader))
			|| FAILED(DWriteFactory->CreateCustomFontCollection(FontLoader, CollectionKey, CollectionKeySize, &FontCollection)))
		{
			UE_LOG(LogTheatreSplash, Warning, TEXT("Failed to build a font collection from '%s'."), *FontPath);
			FontCollection = nullptr;
			return false;
		}

		// Ask the font what its family is actually called.
		TComPtr<IDWriteFontFamily> Family;
		TComPtr<IDWriteLocalizedStrings> FamilyNames;
		if (FontCollection->GetFontFamilyCount() == 0
			|| FAILED(FontCollection->GetFontFamily(0, &Family))
			|| FAILED(Family->GetFamilyNames(&FamilyNames)))
		{
			FontCollection = nullptr;
			return false;
		}

		UINT32 NameIndex = 0;
		BOOL bLocaleExists = FALSE;
		if (FAILED(FamilyNames->FindLocaleName(L"en-us", &NameIndex, &bLocaleExists)) || !bLocaleExists)
		{
			NameIndex = 0;
		}

		UINT32 NameLength = 0;
		if (FAILED(FamilyNames->GetStringLength(NameIndex, &NameLength)) || NameLength == 0)
		{
			FontCollection = nullptr;
			return false;
		}

		TArray<WCHAR> NameBuffer;
		NameBuffer.SetNumZeroed(static_cast<int32>(NameLength) + 1);
		if (FAILED(FamilyNames->GetString(NameIndex, NameBuffer.GetData(), NameLength + 1)))
		{
			FontCollection = nullptr;
			return false;
		}

		FontFamilyName = NameBuffer.GetData();
		UE_LOG(LogTheatreSplash, Log, TEXT("Splash font loaded from file; family resolved as '%s'."), *FontFamilyName);
		return true;
	}

	/** Creates one IDWriteTextFormat per line. Device-independent, so done once. */
	static void CreateTextFormats()
	{
		if (!DWriteFactory.IsValid())
		{
			return;
		}

		// With no private collection the family name is meaningless, so fall back to a face that always
		// exists rather than drawing nothing.
		const bool bHasPrivateFont = FontCollection.IsValid() && !FontFamilyName.IsEmpty();
		const FString Family = bHasPrivateFont ? FontFamilyName : TEXT("Segoe UI");

		for (FSplashTextLine& Line : TextLines)
		{
			TComPtr<IDWriteTextFormat> Format;
			if (SUCCEEDED(DWriteFactory->CreateTextFormat(*Family, bHasPrivateFont ? FontCollection.Get() : nullptr,
				Line.Style.Weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
				Line.Style.SizeDips, L"en-us", &Format)))
			{
				Format->SetTextAlignment(Line.Style.Alignment);
				Format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
				Format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
				Line.Format = Format;
			}
		}
	}

	static void DiscardDeviceResources()
	{
		ProgressBrush = nullptr;
		TextBrush = nullptr;
		BackgroundBitmap = nullptr;
		RenderTarget = nullptr;
	}

	/** Splash thread only. Idempotent - returns true when the render target and its resources are ready. */
	static bool CreateDeviceResources()
	{
		if (RenderTarget.IsValid())
		{
			return true;
		}

		if (!D2DFactory.IsValid() || !BackgroundSource.IsValid() || Wnd == nullptr)
		{
			return false;
		}

		// RenderDpi, not 96 and not the raw monitor DPI: it is the monitor DPI times SplashScale. Because it
		// defines the DIP->pixel mapping, the art rect and every text size - all authored in DIPs - scale
		// together, so the splash keeps the same relative footprint on any monitor (ADR 31 D4b) and SplashScale
		// resizes the whole composition without touching a single coordinate.
		const D2D1_SIZE_U PixelSize = D2D1::SizeU(
			static_cast<UINT32>(WindowPixelSize.X), static_cast<UINT32>(WindowPixelSize.Y));

		const D2D1_RENDER_TARGET_PROPERTIES RtProperties = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_DEFAULT,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
			static_cast<FLOAT>(RenderDpi), static_cast<FLOAT>(RenderDpi));

		if (FAILED(D2DFactory->CreateHwndRenderTarget(RtProperties,
			D2D1::HwndRenderTargetProperties(Wnd, PixelSize), &RenderTarget)))
		{
			return false;
		}

		if (FAILED(RenderTarget->CreateBitmapFromWicBitmap(BackgroundSource, nullptr, &BackgroundBitmap))
			|| FAILED(RenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &TextBrush))
			|| FAILED(RenderTarget->CreateSolidColorBrush(D2D1::ColorF(ProgressFillRgb), &ProgressBrush)))
		{
			DiscardDeviceResources();
			return false;
		}

		// Smooth the raster when the DIP layout does not land on whole source pixels.
		RenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
		return true;
	}

	static void DrawLine(FSplashTextLine& Line, const FString& InText)
	{
		if (!Line.Format.IsValid() || InText.IsEmpty())
		{
			return;
		}

		if (!Line.CachedLayout.IsValid() || Line.CachedText != InText)
		{
			Line.CachedLayout = nullptr;

			const float BoxWidth = Line.Rect.right - Line.Rect.left;
			const float BoxHeight = Line.Rect.bottom - Line.Rect.top;

			TComPtr<IDWriteTextLayout> Layout;
			if (FAILED(DWriteFactory->CreateTextLayout(*InText, static_cast<UINT32>(InText.Len()),
				Line.Format, BoxWidth, BoxHeight, &Layout)))
			{
				return;
			}

			// Letter spacing needs IDWriteTextLayout1. This is the piece GDI could not express at all - its
			// tracking (SetTextCharacterExtra) is integer pixels, so the designer's 0.2px rounded to zero.
			if (!FMath::IsNearlyZero(Line.Style.TrackingDips))
			{
				TComPtr<IDWriteTextLayout1> Layout1;
				if (SUCCEEDED(Layout->QueryInterface(IID_PPV_ARGS(&Layout1))))
				{
					const DWRITE_TEXT_RANGE Range{ 0, static_cast<UINT32>(InText.Len()) };
					Layout1->SetCharacterSpacing(0.0f, Line.Style.TrackingDips, 0.0f, Range);
				}
			}

			Line.CachedLayout = Layout;
			Line.CachedText = InText;
		}

		TextBrush->SetOpacity(Line.Style.Opacity);
		RenderTarget->DrawTextLayout(D2D1::Point2F(Line.Rect.left, Line.Rect.top), Line.CachedLayout, TextBrush,
			D2D1_DRAW_TEXT_OPTIONS_NONE);
	}

	/**
	 * Advances the bar toward - but never past - a bounded distance beyond the announced floor.
	 *
	 * Exponential approach rather than linear: motion is obvious when a stage has just landed and tapers off
	 * the longer a stage runs, which is the honest shape. It cannot reach the next floor on its own, so the
	 * bar is never ahead of reality, and it never moves backwards even if a caller passes a lower floor.
	 */
	static void AnimateProgress(float InFloor)
	{
		const double Now = FPlatformTime::Seconds();
		const float DeltaTime = (LastAnimateTime > 0.0)
			? static_cast<float>(FMath::Min(Now - LastAnimateTime, 1.0))
			: 0.0f;
		LastAnimateTime = Now;

		DisplayedProgress = FMath::Max(DisplayedProgress, InFloor);

		const float Ceiling = FMath::Min(1.0f, InFloor + ProgressCreepSpan);
		if (DeltaTime > 0.0f && DisplayedProgress < Ceiling)
		{
			const float Alpha = 1.0f - FMath::Exp(-DeltaTime / ProgressCreepTimeConstant);
			DisplayedProgress += (Ceiling - DisplayedProgress) * Alpha;
		}

		DisplayedProgress = FMath::Clamp(DisplayedProgress, 0.0f, 1.0f);
	}

	static void DrawProgressBar()
	{
		const float TrackWidth = ProgressBarRect.right - ProgressBarRect.left;
		const float Radius = (ProgressBarRect.bottom - ProgressBarRect.top) * 0.5f;
		if (TrackWidth <= 0.0f || Radius <= 0.0f)
		{
			return;
		}

		// Track, then fill, from one brush at two opacities.
		ProgressBrush->SetOpacity(ProgressTrackOpacity);
		RenderTarget->FillRoundedRectangle(D2D1::RoundedRect(ProgressBarRect, Radius, Radius), ProgressBrush);

		if (DisplayedProgress <= 0.0f)
		{
			return;
		}

		// Never let the fill get narrower than its own corner rounding, or it renders as a lopsided blob.
		const float FillWidth = FMath::Max(TrackWidth * DisplayedProgress, Radius * 2.0f);
		const D2D1_RECT_F FillRect = D2D1::RectF(ProgressBarRect.left, ProgressBarRect.top,
			ProgressBarRect.left + FillWidth, ProgressBarRect.bottom);

		ProgressBrush->SetOpacity(1.0f);
		RenderTarget->FillRoundedRectangle(D2D1::RoundedRect(FillRect, Radius, Radius), ProgressBrush);
	}

	static void Paint(HWND InWnd)
	{
		PAINTSTRUCT PaintStruct;
		BeginPaint(InWnd, &PaintStruct);
		ON_SCOPE_EXIT{ EndPaint(InWnd, &PaintStruct); };

		if (!CreateDeviceResources())
		{
			return;
		}

		// Snapshot the shared state under the lock; never hold it across drawing.
		FString StatusText;
		float Floor = 0.0f;
		{
			FScopeLock Lock(&StatusLock);
			StatusText = Status.ToString();
			Floor = ProgressFloor;
		}

		AnimateProgress(Floor);

		RenderTarget->BeginDraw();
		RenderTarget->Clear(D2D1::ColorF(D2D1::ColorF::Black));

		if (BackgroundBitmap.IsValid())
		{
			RenderTarget->DrawBitmap(BackgroundBitmap,
				D2D1::RectF(0.0f, 0.0f, LayoutSizeDips.X, LayoutSizeDips.Y));
		}

		for (FSplashTextLine& Line : TextLines)
		{
			// An empty authored Text marks the live status row.
			DrawLine(Line, Line.Text.IsEmpty() ? StatusText : Line.Text.ToString());
		}

		DrawProgressBar();

		if (RenderTarget->EndDraw() == D2DERR_RECREATE_TARGET)
		{
			// Device loss (display change, driver reset). Drop everything; the next WM_PAINT rebuilds it.
			DiscardDeviceResources();
		}
	}

	static LRESULT CALLBACK SplashWndProc(HWND InWnd, uint32 Message, WPARAM WParam, LPARAM LParam)
	{
		switch (Message)
		{
		case WM_PAINT:
			Paint(InWnd);
			return 0;

		case WM_TIMER:
			// Drives the progress-bar animation. Fires on the splash thread, so it keeps running while the
			// game thread is blocked - which is the entire reason the bar can animate at all here.
			if (WParam == AnimationTimerId)
			{
				InvalidateRect(InWnd, nullptr, /*bErase=*/FALSE);
				return 0;
			}
			break;

		case WM_ERASEBKGND:
			// D2D covers every pixel; letting GDI erase first only causes flicker.
			return 1;

		case WM_DESTROY:
			KillTimer(InWnd, AnimationTimerId);
			PostQuitMessage(0);
			return 0;

		default:
			break;
		}

		// WM_DPICHANGED is deliberately not handled: the window is fixed-position, not user-movable, and
		// lives for seconds. A display reconfiguration mid-boot leaves it at the launch DPI.
		return DefWindowProc(InWnd, Message, WParam, LParam);
	}

	static DWORD WINAPI SplashThreadProc(LPVOID)
	{
		const bool bComInitialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
		ON_SCOPE_EXIT
		{
			DiscardDeviceResources();
			TextLines.Reset();
			FontCollection = nullptr;

			// The factory holds the loader registration; drop it before the factory itself. Harmlessly
			// returns an error if registration never succeeded, which is why the HRESULT is ignored.
			if (DWriteFactory.IsValid() && FontLoader.IsValid())
			{
				DWriteFactory->UnregisterFontCollectionLoader(FontLoader);
			}
			FontLoader = nullptr;
			FontFamilyName.Reset();

			DWriteFactory = nullptr;
			BackgroundSource = nullptr;
			WicFactory = nullptr;
			D2DFactory = nullptr;

			if (bComInitialized)
			{
				CoUninitialize();
			}
		};

		{
			// Whatever happens below, release the game thread - it waits on this event before deciding
			// whether there is a window to talk to. Never let a failure path deadlock startup.
			ON_SCOPE_EXIT{ ::SetEvent(WindowCreatedEvent); };

			if (!bComInitialized)
			{
				UE_LOG(LogTheatreSplash, Warning, TEXT("CoInitializeEx failed; no splash will be shown."));
				return 0;
			}

			if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &D2DFactory))
				|| FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
					IID_PPV_ARGS(&WicFactory))))
			{
				UE_LOG(LogTheatreSplash, Warning, TEXT("Failed to create D2D/WIC factories; no splash will be shown."));
				return 0;
			}

			if (!LoadBackground())
			{
				return 0;
			}

			// Text is best-effort: a missing font must not cost us the splash itself.
			LoadFont();
			BuildTextLayout();
			CreateTextFormats();

			WindowDpi = GetPrimaryMonitorDpi();
			RenderDpi = static_cast<float>(WindowDpi) * SplashScale;

			const float DpiScale = RenderDpi / 96.0f;
			WindowPixelSize = FIntPoint(
				FMath::RoundToInt(LayoutSizeDips.X * DpiScale),
				FMath::RoundToInt(LayoutSizeDips.Y * DpiScale));

			const int32 WindowWidth = WindowPixelSize.X;
			const int32 WindowHeight = WindowPixelSize.Y;

			UE_LOG(LogTheatreSplash, Log,
				TEXT("Splash: art %dx%d px, layout %.0fx%.0f DIP, monitor %u DPI, scale %.2f -> window %dx%d px."),
				BackgroundPixelSize.X, BackgroundPixelSize.Y, LayoutSizeDips.X, LayoutSizeDips.Y,
				WindowDpi, SplashScale, WindowWidth, WindowHeight);

			const HINSTANCE Instance = static_cast<HINSTANCE>(GetModuleHandle(nullptr));

			WNDCLASSEX WndClass;
			FMemory::Memzero(&WndClass, sizeof(WndClass));
			WndClass.cbSize = sizeof(WndClass);
			WndClass.style = CS_HREDRAW | CS_VREDRAW;
			WndClass.lpfnWndProc = SplashWndProc;
			WndClass.hInstance = Instance;
			WndClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
			WndClass.lpszClassName = WindowClassName;

			// Without these the taskbar and alt-tab show the blank default. Both sizes are set deliberately:
			// hIcon feeds alt-tab and the taskbar, hIconSm the window's own small icon, and letting Windows
			// downscale the large one for the small slot looks noticeably worse than loading it at size.
			WndClass.hIcon = LoadAppIcon(Instance, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
			WndClass.hIconSm = LoadAppIcon(Instance, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));

			if (RegisterClassEx(&WndClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
			{
				UE_LOG(LogTheatreSplash, Warning, TEXT("RegisterClassEx failed; no splash will be shown."));
				return 0;
			}

			// Centred on the primary monitor - the same one GetDpiForSystem reported, so the scale matches.
			const int32 PosX = (GetSystemMetrics(SM_CXSCREEN) - WindowWidth) / 2;
			const int32 PosY = (GetSystemMetrics(SM_CYSCREEN) - WindowHeight) / 2;

			// WS_EX_APPWINDOW puts us in the taskbar and alt-tab under our own title. The engine splash does
			// the same, but its label comes from GSplashScreenAppName, which is unconditionally
			// "Unreal Editor - <Project>" (WindowsPlatformSplash.cpp:817). Owning the window owns the label.
			Wnd = CreateWindowEx(WS_EX_APPWINDOW, WindowClassName, WindowTitle, WS_POPUP,
				PosX, PosY, WindowWidth, WindowHeight, nullptr, nullptr, Instance, nullptr);

			if (Wnd == nullptr)
			{
				UE_LOG(LogTheatreSplash, Warning, TEXT("CreateWindowEx failed; no splash will be shown."));
				return 0;
			}

#if defined(NTDDI_WIN10_CO) && WDK_NTDDI_VERSION >= NTDDI_WIN10_CO
			// Match the OS window style on Windows 11 (drop shadow, thin border, rounded corners).
			constexpr DWM_WINDOW_CORNER_PREFERENCE Corners = DWMWCP_ROUND;
			DwmSetWindowAttribute(Wnd, DWMWA_WINDOW_CORNER_PREFERENCE, &Corners, sizeof(Corners));
#endif

			ShowWindow(Wnd, SW_SHOW);
			UpdateWindow(Wnd);

			// Repaint clock for the progress animation. Owned by this thread's message loop.
			SetTimer(Wnd, AnimationTimerId, AnimationTimerMs, nullptr);
		}

		MSG Message;
		while (GetMessageW(&Message, nullptr, 0, 0) > 0)
		{
			TranslateMessage(&Message);
			DispatchMessageW(&Message);
		}

		Wnd = nullptr;
		return 0;
	}
}

void FTheatreSplash::Show()
{
	using namespace TheatreSplashInternal;

	if (Thread != nullptr)
	{
		return;
	}

	// Must happen before ANY window of ours exists, or Windows virtualizes it and it visibly resizes when
	// Slate later sets awareness itself. See EnsureProcessDpiAware.
	EnsureProcessDpiAware();

	// A hidden message-only window that receives the Z-order swap when the splash is destroyed. Without it
	// the main window is sent behind other applications as the splash closes. Copied from the engine splash
	// (WindowsPlatformSplash.cpp ~830-845, ~897-901) - it is not optional.
	ZOrderGuard = CreateWindow(TEXT("STATIC"), TEXT("TheatreSplashZOrderGuard"), 0, 0, 0, 0, 0,
		HWND_MESSAGE, nullptr, static_cast<HINSTANCE>(GetModuleHandle(nullptr)), nullptr);
	if (ZOrderGuard != nullptr)
	{
		ShowWindow(ZOrderGuard, SW_SHOW);
	}

	// Manual-reset: Hide() may wait on this long after the thread signalled it.
	WindowCreatedEvent = CreateEvent(nullptr, /*bManualReset=*/TRUE, /*bInitialState=*/FALSE, nullptr);

	DWORD ThreadId = 0;
	Thread = CreateThread(nullptr, 128 * 1024, &SplashThreadProc, nullptr,
		STACK_SIZE_PARAM_IS_A_RESERVATION, &ThreadId);

	if (Thread == nullptr)
	{
		UE_LOG(LogTheatreSplash, Warning, TEXT("Failed to spawn the splash thread; no splash will be shown."));
		Hide();
	}
}

void FTheatreSplash::Hide()
{
	using namespace TheatreSplashInternal;

	if (Thread != nullptr)
	{
		// The window is created on the splash thread, so it may not exist yet. Wait for the creation attempt
		// to resolve before deciding whether there is anything to close - otherwise a fast startup can race
		// past CreateWindowEx and leave the thread pumping forever.
		if (WindowCreatedEvent != nullptr)
		{
			WaitForSingleObject(WindowCreatedEvent, 10000);
		}

		if (Wnd != nullptr)
		{
			// Drive the bar to 100% and give the splash thread a couple of frames to show it. Without this
			// the window is destroyed at whatever fraction the last stage reached, so the bar is never seen
			// completing - it just vanishes mid-way, which reads as "it gave up" rather than "it finished".
			// The floor snaps forward (no easing) so this is a fixed, tiny cost on the boot path.
			{
				FScopeLock Lock(&StatusLock);
				ProgressFloor = 1.0f;
			}
			InvalidateRect(Wnd, nullptr, /*bErase=*/FALSE);
			FPlatformProcess::Sleep(0.12f);

			PostMessageW(Wnd, WM_CLOSE, 0, 0);
		}

		WaitForSingleObject(Thread, 10000);
		CloseHandle(Thread);
		Thread = nullptr;
	}

	if (WindowCreatedEvent != nullptr)
	{
		CloseHandle(WindowCreatedEvent);
		WindowCreatedEvent = nullptr;
	}

	if (ZOrderGuard != nullptr)
	{
		PostMessageW(ZOrderGuard, WM_DESTROY, 0, 0);
		ZOrderGuard = nullptr;
	}
}

void FTheatreSplash::SetStatus(const FText& InStatus)
{
	using namespace TheatreSplashInternal;

	{
		FScopeLock Lock(&StatusLock);
		if (InStatus.IdenticalTo(Status, ETextIdenticalModeFlags::LexicalCompareInvariants))
		{
			return;
		}
		Status = InStatus;
	}

	if (Wnd != nullptr)
	{
		InvalidateRect(Wnd, nullptr, /*bErase=*/FALSE);
	}
}

void FTheatreSplash::SetProgress(float InProgressFloor)
{
	using namespace TheatreSplashInternal;

	{
		FScopeLock Lock(&StatusLock);
		const float NewFloor = FMath::Clamp(InProgressFloor, 0.0f, 1.0f);
		if (NewFloor <= ProgressFloor + ProgressEpsilon)
		{
			// Monotonic, and not worth a repaint for a sub-pixel move. This path is hot: it runs once per
			// engine module load, hundreds of times during PreInit.
			return;
		}
		ProgressFloor = NewFloor;
	}

	if (Wnd != nullptr)
	{
		InvalidateRect(Wnd, nullptr, /*bErase=*/FALSE);
	}
}

void FTheatreSplash::SetStage(const FText& InStatus, float InProgressFloor)
{
	using namespace TheatreSplashInternal;

	{
		FScopeLock Lock(&StatusLock);
		Status = InStatus;
		// Monotonic by construction: a caller passing a lower floor than one already reached cannot rewind
		// the bar. Guarding here rather than in the animation keeps the shared state itself well-formed.
		ProgressFloor = FMath::Clamp(FMath::Max(ProgressFloor, InProgressFloor), 0.0f, 1.0f);
	}

	if (Wnd != nullptr)
	{
		InvalidateRect(Wnd, nullptr, /*bErase=*/FALSE);
	}
}

bool FTheatreSplash::IsShown() const
{
	return TheatreSplashInternal::Wnd != nullptr;
}

#include "Windows/HideWindowsPlatformTypes.h"

#else // !PLATFORM_WINDOWS

// Desktop-only feature. The target declares SupportedPlatforms(Desktop), so these must still link on
// Mac/Linux; they simply do nothing until someone writes a platform implementation.
void FTheatreSplash::Show() {}
void FTheatreSplash::Hide() {}
void FTheatreSplash::SetStatus(const FText&) {}
void FTheatreSplash::SetStage(const FText&, float) {}
void FTheatreSplash::SetProgress(float) {}
bool FTheatreSplash::IsShown() const { return false; }

#endif // PLATFORM_WINDOWS
