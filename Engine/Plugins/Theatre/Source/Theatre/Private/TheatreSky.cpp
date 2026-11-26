// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSky.h"

#include "Usd/TheatreSceneFormat.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "ImageCore.h"
// A Windows header may have turned LoadImage into LoadImageW; FImageUtils::LoadImage is the engine function.
#ifdef LoadImage
#undef LoadImage
#endif
#include "ImageUtils.h"
#include "Async/ParallelFor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK

#include "USDMemory.h"
#include "USDTypesConversion.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/usd/sdf/assetPath.h"
#include "pxr/usd/sdf/attributeSpec.h"
#include "pxr/usd/sdf/changeBlock.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/types.h"
#include "pxr/usd/usd/editContext.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/metrics.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdLux/domeLight.h"
#include "pxr/usd/usdLux/lightAPI.h"
#include "USDIncludesEnd.h"
#ifdef LoadImage
#undef LoadImage
#endif

#endif	  // USE_USD_SDK

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSky, Log, All);

namespace TheatreSky
{
	const TCHAR* ZenithAttr = TEXT("inputs:theatre:sky:zenithColor");
	const TCHAR* HorizonAttr = TEXT("inputs:theatre:sky:horizonColor");
	const TCHAR* GroundAttr = TEXT("inputs:theatre:sky:groundColor");
	const TCHAR* BlendAttr = TEXT("inputs:theatre:sky:blend");
	const TCHAR* ModeAttr = TEXT("inputs:theatre:sky:mode");
	const TCHAR* HdriAttr = TEXT("inputs:theatre:sky:hdri");
	const TCHAR* SunKeyAttr = TEXT("inputs:theatre:sky:sunKey");

	namespace
	{
		const TCHAR* LatitudeAttr = TEXT("inputs:theatre:tod:latitude");
		const TCHAR* LongitudeAttr = TEXT("inputs:theatre:tod:longitude");
		const TCHAR* UtcOffsetAttr = TEXT("inputs:theatre:tod:utcOffset");
		/** "YYYY-MM-DD". */
		const TCHAR* DateAttr = TEXT("inputs:theatre:tod:date");
		/** Local clock hours. */
		const TCHAR* HourAttr = TEXT("inputs:theatre:tod:time");
		const TCHAR* NorthAttr = TEXT("inputs:theatre:tod:north");
		const TCHAR* CloudsAttr = TEXT("inputs:theatre:tod:clouds");

		float Luminance(const FLinearColor& Color)
		{
			return 0.2126f * Color.R + 0.7152f * Color.G + 0.0722f * Color.B;
		}

		/** Dome-local USD direction of a lat-long UV (OpenEXR convention, see DomeUV). */
		FVector LocalFromUV(const FVector2D& UV)
		{
			const double Longitude = (0.5 - UV.X) * 2.0 * UE_DOUBLE_PI;
			const double Latitude = (0.5 - UV.Y) * UE_DOUBLE_PI;
			const double Ring = FMath::Cos(Latitude);
			return FVector(Ring * FMath::Sin(Longitude), FMath::Sin(Latitude), Ring * FMath::Cos(Longitude));
		}
	}

	FLinearColor Evaluate(const FTheatreSkyGradient& Gradient, float Up)
	{
		// Must match the sky mesh material (TheatreLevelEnvironment GradientSkyHlsl).
		if (Up >= 0.f)
		{
			const float T = FMath::Pow(FMath::Clamp(Up, 0.f, 1.f), FMath::Max(Gradient.Blend, 0.01f));
			return FMath::Lerp(Gradient.Horizon, Gradient.Zenith, T);
		}
		return FMath::Lerp(Gradient.Horizon, Gradient.Ground, FMath::Clamp(-Up * 6.f, 0.f, 1.f));
	}

	TArray<FLinearColor> MakeLatLong(const FTheatreSkyGradient& Gradient, int32 Width)
	{
		const int32 Height = FMath::Max(Width / 2, 1);
		TArray<FLinearColor> Pixels;
		Pixels.SetNumUninitialized(Width * Height);
		for (int32 Y = 0; Y < Height; ++Y)
		{
			// Row centre elevation: +90 degrees at the top row, -90 at the bottom.
			const float Elevation = HALF_PI - PI * (Y + 0.5f) / Height;
			FLinearColor Color = Evaluate(Gradient, FMath::Sin(Elevation));
			Color.A = 1.f;
			for (int32 X = 0; X < Width; ++X)
			{
				Pixels[Y * Width + X] = Color;
			}
		}
		return Pixels;
	}

	bool WriteExr(const TArray<FLinearColor>& Pixels, int32 Width, int32 Height, const FString& FilePath)
	{
		if (Pixels.Num() != Width * Height)
		{
			return false;
		}
		IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		TSharedPtr<IImageWrapper> Exr = Module.CreateImageWrapper(EImageFormat::EXR);
		if (!Exr.IsValid() || !Exr->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FLinearColor), Width, Height, ERGBFormat::RGBAF, 32))
		{
			return false;
		}
		const TArray64<uint8> Bytes = Exr->GetCompressed();
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), /*Tree*/ true);
		return Bytes.Num() > 0 && FFileHelper::SaveArrayToFile(Bytes, *FilePath);
	}

	UTextureCube* MakeCubeFromLatLong(const TArray<FLinearColor>& Pixels, int32 Width, int32 Height)
	{
		if (Pixels.Num() != Width * Height)
		{
			return nullptr;
		}
		UTextureCube* Cube = NewObject<UTextureCube>(GetTransientPackage(), NAME_None, RF_Transient);
#if WITH_EDITORONLY_DATA
		// One slice = a long-lat source; the texture build makes the cube faces (as for an imported .hdr).
		Cube->Source.Init(Width, Height, /*NumSlices*/ 1, /*NumMips*/ 1, TSF_RGBA32F, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Cube->CompressionSettings = TC_HDR;
		Cube->SRGB = false;
		// No import data: UnrealToUsd::ConvertSkyLightComponent writes texture:file only from it.
		Cube->AssetImportData = nullptr;
#endif
		Cube->PostEditChange();
		return Cube;
	}

	FString FindRigDome(const UE::FUsdStage& Stage)
	{
		if (!Stage)
		{
			return FString();
		}
		const UE::FUsdPrim World = Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world")));
		if (!World)
		{
			return FString();
		}
		for (const UE::FUsdPrim& Scope : World.GetChildren())
		{
			for (const UE::FUsdPrim& Group : Scope.GetChildren())
			{
				if (Group.GetName() != FName(TEXT("lightrig")))
				{
					continue;
				}
				for (const UE::FUsdPrim& Light : Group.GetChildren())
				{
					if (Light.IsA(FName(TEXT("DomeLight"))) || Light.IsA(FName(TEXT("DomeLight_1"))))
					{
						return Light.GetPrimPath().GetString();
					}
				}
			}
		}
		return FString();
	}

#if USE_USD_SDK
	namespace
	{
		pxr::UsdStageRefPtr ToPxr(const UE::FUsdStage& Stage)
		{
			UE::FUsdStage StageRef = Stage;	  // the wrapper converts to pxr only from a non-const reference
			return pxr::UsdStageRefPtr{StageRef};
		}

		pxr::TfToken Token(const TCHAR* Name)
		{
			return pxr::TfToken(TCHAR_TO_UTF8(Name));
		}

		FLinearColor ToColor(const pxr::GfVec3f& Value)
		{
			return FLinearColor(Value[0], Value[1], Value[2]);
		}

		pxr::GfVec3f ToVec(const FLinearColor& Color)
		{
			return pxr::GfVec3f(Color.R, Color.G, Color.B);
		}

		pxr::SdfLayerHandle FindMasterLayer(const pxr::UsdStageRefPtr& Stage)
		{
			for (const pxr::SdfLayerHandle& Layer : Stage->GetLayerStack(/*includeSessionLayers*/ false))
			{
				if (Layer && pxr::TfStringEndsWith(Layer->GetIdentifier(), "_master.usda"))
				{
					return Layer;
				}
			}
			return pxr::SdfLayerHandle();
		}

		template <typename T>
		void ReadMasterDefault(const pxr::SdfLayerHandle& Layer, const pxr::SdfPath& Prim, const TCHAR* Name, T& InOut)
		{
			if (const pxr::SdfAttributeSpecHandle Spec = Layer->GetAttributeAtPath(Prim.AppendProperty(Token(Name))))
			{
				const pxr::VtValue Value = Spec->GetDefaultValue();
				if (Value.IsHolding<T>())
				{
					InOut = Value.UncheckedGet<T>();
				}
			}
		}
	}
#endif	  // USE_USD_SDK

	bool ReadGradient(const UE::FUsdStage& Stage, const FString& DomePath, double Time, FTheatreSkyGradient& OutGradient)
	{
		OutGradient = FTheatreSkyGradient();
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		if (!Prim)
		{
			return false;
		}
		const pxr::UsdTimeCode TimeCode(Time);
		auto ReadColor = [&](const TCHAR* Name, FLinearColor& InOut)
		{
			pxr::GfVec3f Value;
			if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(Name)); Attr && Attr.Get(&Value, TimeCode))
			{
				InOut = ToColor(Value);
			}
		};
		ReadColor(ZenithAttr, OutGradient.Zenith);
		ReadColor(HorizonAttr, OutGradient.Horizon);
		ReadColor(GroundAttr, OutGradient.Ground);
		float Blend = 0.f;
		if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(BlendAttr)); Attr && Attr.Get(&Blend, TimeCode))
		{
			OutGradient.Blend = Blend;
		}
		return true;
#else
		return false;
#endif
	}

	bool HasTexture(const UE::FUsdStage& Stage, const FString& DomePath)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdLuxDomeLight Dome(ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath))));
		pxr::SdfAssetPath File;
		return Dome && Dome.GetTextureFileAttr().Get(&File) && !File.GetAssetPath().empty();
#else
		return false;
#endif
	}

	FLinearColor ReadTint(const UE::FUsdStage& Stage, const FString& DomePath, double Time)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return FLinearColor::White;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdLuxLightAPI Light(ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath))));
		if (!Light)
		{
			return FLinearColor::White;
		}
		const pxr::UsdTimeCode TimeCode(Time);
		pxr::GfVec3f Color(1.f, 1.f, 1.f);
		float Intensity = 1.f;
		float Exposure = 0.f;
		Light.GetColorAttr().Get(&Color, TimeCode);
		Light.GetIntensityAttr().Get(&Intensity, TimeCode);
		Light.GetExposureAttr().Get(&Exposure, TimeCode);
		FLinearColor Tint = ToColor(Color) * (Intensity * FMath::Exp2(Exposure));
		Tint.A = 1.f;
		return Tint;
#else
		return FLinearColor::White;
#endif
	}

	bool WriteGradient(const UE::FUsdStage& Stage, const FString& DomePath, const FTheatreSkyGradient& Gradient)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		if (!Prim)
		{
			return false;
		}
		auto WriteColor = [&](const TCHAR* Name, const FLinearColor& Color)
		{
			Prim.CreateAttribute(Token(Name), pxr::SdfValueTypeNames->Color3f, /*custom*/ false).Set(ToVec(Color));
		};
		WriteColor(ZenithAttr, Gradient.Zenith);
		WriteColor(HorizonAttr, Gradient.Horizon);
		WriteColor(GroundAttr, Gradient.Ground);
		Prim.CreateAttribute(Token(BlendAttr), pxr::SdfValueTypeNames->Float, /*custom*/ false).Set(Gradient.Blend);
		return true;
#else
		return false;
#endif
	}

	FString BakeMasterGradient(const UE::FUsdStage& Stage, const FString& DomePath)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return FString();
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdStageRefPtr PxrStage = ToPxr(Stage);
		const pxr::SdfLayerHandle Master = FindMasterLayer(PxrStage);
		const pxr::SdfPath Path(TCHAR_TO_UTF8(*DomePath));
		pxr::UsdLuxDomeLight Dome(PxrStage->GetPrimAtPath(Path));
		if (!Master || !Dome || Master->IsAnonymous())
		{
			return FString();
		}

		// Master's own values: what every shot without an override shows, and what other apps should see.
		FTheatreSkyGradient Gradient;
		pxr::GfVec3f Color;
		Color = ToVec(Gradient.Zenith);
		ReadMasterDefault(Master, Path, ZenithAttr, Color);
		Gradient.Zenith = ToColor(Color);
		Color = ToVec(Gradient.Horizon);
		ReadMasterDefault(Master, Path, HorizonAttr, Color);
		Gradient.Horizon = ToColor(Color);
		Color = ToVec(Gradient.Ground);
		ReadMasterDefault(Master, Path, GroundAttr, Color);
		Gradient.Ground = ToColor(Color);
		ReadMasterDefault(Master, Path, BlendAttr, Gradient.Blend);

		const FString MasterRealPath = UsdToUnreal::ConvertString(Master->GetRealPath());
		// A READ-ONLY sequence (newer format or show sync): the image exists for other apps reading the SAVED master, and
		// nothing this session authors is saved, so the file would only be an untracked write into a tree this user may
		// not change (a "local edit" to show sync's scan, which blocks refreshes). Theatre draws the gradient from the
		// dome's inputs, not from this file. Opening a scene bakes for a rig dome with no image (AddToEditorScene).
		if (TheatreSceneFormat::IsPathInReadOnlySequence(MasterRealPath))
		{
			UE_LOG(LogTheatreSky, Display, TEXT("Not baking the sky gradient for %s: its scene is open READ-ONLY."), *DomePath);
			return FString();
		}

		const FString MasterDir = FPaths::GetPath(MasterRealPath);
		const FString FileName = UsdToUnreal::ConvertString(Path.GetName()) + TEXT("_gradient.exr");
		const FString FilePath = FPaths::Combine(MasterDir, TEXT("lights"), FileName);
		constexpr int32 Width = 512;
		if (!WriteExr(MakeLatLong(Gradient, Width), Width, Width / 2, FilePath))
		{
			UE_LOG(LogTheatreSky, Warning, TEXT("Could not write the sky gradient image '%s'."), *FilePath);
			return FString();
		}

		pxr::UsdEditContext EditContext(PxrStage, pxr::UsdEditTarget(Master));
		Dome.CreateTextureFileAttr().Set(pxr::SdfAssetPath(TCHAR_TO_UTF8(*(FString(TEXT("./lights/")) + FileName))));
		Dome.CreateTextureFormatAttr().Set(pxr::TfToken("latlong"));
		UE_LOG(LogTheatreSky, Display, TEXT("Baked the sky gradient for %s to '%s'."), *DomePath, *FilePath);
		return FilePath;
#else
		return FString();
#endif
	}

	namespace
	{
		struct FPendingBake
		{
			TWeakObjectPtr<AUsdStageActor> StageActor;
			FString DomePath;
			double Deadline = 0.0;
		};
		TOptional<FPendingBake> PendingBake;
		FTSTicker::FDelegateHandle BakeTicker;
	}

	void ScheduleBake(AUsdStageActor* StageActor, const FString& DomePath)
	{
		PendingBake = FPendingBake{StageActor, DomePath, FPlatformTime::Seconds() + 0.5};
		if (BakeTicker.IsValid())
		{
			return;
		}
		BakeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
		{
			if (!PendingBake.IsSet())
			{
				BakeTicker.Reset();
				return false;
			}
			if (FPlatformTime::Seconds() < PendingBake->Deadline)
			{
				return true;
			}
			if (AUsdStageActor* StageActor = PendingBake->StageActor.Get())
			{
				UpdateMasterTexture(StageActor->GetUsdStage(), PendingBake->DomePath);
			}
			PendingBake.Reset();
			BakeTicker.Reset();
			return false;
		}));
	}

	AUsdStageActor* FindStageActor(UWorld* World)
	{
		if (World)
		{
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				return *It;
			}
		}
		return nullptr;
	}

	// --- HDRI mode and rotation -------------------------------------------------------------------------------------

	FVector2D DomeUV(const FVector& UeDirection, const FMatrix44d& DomeFromUe)
	{
		// Must match the HDRI sky material (TheatreLevelEnvironment HdriSkyHlsl).
		FVector Local(
			DomeFromUe.M[0][0] * UeDirection.X + DomeFromUe.M[0][1] * UeDirection.Y + DomeFromUe.M[0][2] * UeDirection.Z,
			DomeFromUe.M[1][0] * UeDirection.X + DomeFromUe.M[1][1] * UeDirection.Y + DomeFromUe.M[1][2] * UeDirection.Z,
			DomeFromUe.M[2][0] * UeDirection.X + DomeFromUe.M[2][1] * UeDirection.Y + DomeFromUe.M[2][2] * UeDirection.Z);
		Local = Local.GetSafeNormal();
		// OpenEXR / UsdLux lat-long: pole +Y, longitude 0 = +Z, pi/2 = +X; u runs from longitude +pi to -pi.
		const double Longitude = FMath::Atan2(Local.X, Local.Z);
		const double Latitude = FMath::Asin(FMath::Clamp(Local.Y, -1.0, 1.0));
		return FVector2D(FMath::Frac(0.5 - Longitude / (2.0 * UE_DOUBLE_PI)), 0.5 - Latitude / UE_DOUBLE_PI);
	}

	FVector UeLatLongDirection(double U, double V)
	{
		// The engine's long-lat cube build (TextureCompressorModule.cpp, LookupLongLat + TransformSideToWorldSpace) reads
		// pixel (u, v) for the Unreal world direction with atan2(X, -Y) = (2u - 1) pi and acos(Z) = v pi.
		const double Theta = (2.0 * U - 1.0) * UE_DOUBLE_PI;
		const double Polar = V * UE_DOUBLE_PI;
		const double Ring = FMath::Sin(Polar);
		return FVector(Ring * FMath::Sin(Theta), -Ring * FMath::Cos(Theta), FMath::Cos(Polar));
	}

	FLinearColor FLatLongImage::Sample(const FVector2D& UV) const
	{
		if (Width <= 0 || Height <= 0)
		{
			return FLinearColor::Black;
		}
		const double X = UV.X * Width - 0.5;
		const double Y = FMath::Clamp(UV.Y * Height - 0.5, 0.0, double(Height - 1));
		const int32 X0 = FMath::FloorToInt32(X);
		const int32 Y0 = FMath::FloorToInt32(Y);
		const float FracX = float(X - X0);
		const float FracY = float(Y - Y0);
		auto Wrap = [this](int32 Column) { return ((Column % Width) + Width) % Width; };
		const int32 Xa = Wrap(X0);
		const int32 Xb = Wrap(X0 + 1);
		const int32 Ya = FMath::Clamp(Y0, 0, Height - 1);
		const int32 Yb = FMath::Clamp(Y0 + 1, 0, Height - 1);
		const FLinearColor Top = FMath::Lerp(Pixels[Ya * Width + Xa], Pixels[Ya * Width + Xb], FracX);
		const FLinearColor Bottom = FMath::Lerp(Pixels[Yb * Width + Xa], Pixels[Yb * Width + Xb], FracX);
		return FMath::Lerp(Top, Bottom, FracY);
	}

	bool LoadLatLong(const FString& FilePath, FLatLongImage& OutImage, int32 MaxWidth)
	{
		OutImage = FLatLongImage();
		FImage Image;
		if (!FImageUtils::LoadImage(*FilePath, Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
		{
			UE_LOG(LogTheatreSky, Warning, TEXT("Could not read the sky image '%s'."), *FilePath);
			return false;
		}
		Image.ChangeFormat(ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		const TArrayView64<FLinearColor> Source = Image.AsRGBA32F();

		// Box-shrink by a whole factor so an 8K/16K HDRI does not hold gigabytes of floats.
		const int32 Factor = FMath::Max(1, FMath::DivideAndRoundUp(Image.SizeX, FMath::Max(MaxWidth, 1)));
		OutImage.Width = Image.SizeX / Factor;
		OutImage.Height = Image.SizeY / Factor;
		OutImage.Pixels.SetNumUninitialized(OutImage.Width * OutImage.Height);
		const float Weight = 1.f / float(Factor * Factor);
		ParallelFor(OutImage.Height, [&](int32 Y)
		{
			for (int32 X = 0; X < OutImage.Width; ++X)
			{
				FLinearColor Sum(0.f, 0.f, 0.f, 0.f);
				for (int32 Dy = 0; Dy < Factor; ++Dy)
				{
					const int64 Row = int64(Y * Factor + Dy) * Image.SizeX;
					for (int32 Dx = 0; Dx < Factor; ++Dx)
					{
						Sum += Source[Row + X * Factor + Dx];
					}
				}
				FLinearColor Pixel = Sum * Weight;
				Pixel.A = 1.f;
				OutImage.Pixels[Y * OutImage.Width + X] = Pixel;
			}
		});
		return true;
	}

	TArray<FLinearColor> ResampleForUnreal(const FLatLongImage& Src, const FMatrix44d& DomeFromUe, int32 Width)
	{
		const int32 Height = FMath::Max(Width / 2, 1);
		TArray<FLinearColor> Pixels;
		Pixels.SetNumUninitialized(Width * Height);
		ParallelFor(Height, [&](int32 Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const FVector Direction = UeLatLongDirection((X + 0.5) / Width, (Y + 0.5) / Height);
				Pixels[Y * Width + X] = Src.Sample(DomeUV(Direction, DomeFromUe));
			}
		});
		return Pixels;
	}

	UTexture2D* MakeSkyTexture(const FLatLongImage& Image)
	{
		if (Image.Width <= 0 || Image.Pixels.Num() != Image.Width * Image.Height)
		{
			return nullptr;
		}
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
#if WITH_EDITORONLY_DATA
		Texture->Source.Init(Image.Width, Image.Height, 1, 1, TSF_RGBA32F, reinterpret_cast<const uint8*>(Image.Pixels.GetData()));
		Texture->CompressionSettings = TC_HDR;
		Texture->SRGB = false;
		Texture->MipGenSettings = TMGS_NoMipmaps;
		Texture->AssetImportData = nullptr;
#endif
		Texture->AddressX = TA_Wrap;
		Texture->AddressY = TA_Clamp;
		Texture->PostEditChange();
		return Texture;
	}

#if USE_USD_SDK
	namespace
	{
		FMatrix44d DomeFromUeMatrix(const pxr::UsdPrim& Prim, double Time)
		{
			FMatrix44d Result = FMatrix44d::Identity;
			const pxr::UsdGeomXformable Xformable(Prim);
			if (!Xformable)
			{
				return Result;
			}
			const pxr::GfMatrix4d LocalToWorld = Xformable.ComputeLocalToWorldTransform(pxr::UsdTimeCode(Time));
			const bool bZUp = pxr::UsdGeomGetStageUpAxis(Prim.GetStage()) == pxr::UsdGeomTokens->z;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				// Row-vector convention: row j is the dome's local axis j in USD world. Unreal world -> USD world is
				// (x, z, y) for Y-up and (x, -y, z) for Z-up, so the row is re-expressed against Unreal axes.
				FVector Axis = bZUp
					? FVector(LocalToWorld[Row][0], -LocalToWorld[Row][1], LocalToWorld[Row][2])
					: FVector(LocalToWorld[Row][0], LocalToWorld[Row][2], LocalToWorld[Row][1]);
				Axis = Axis.GetSafeNormal();
				Result.M[Row][0] = Axis.X;
				Result.M[Row][1] = Axis.Y;
				Result.M[Row][2] = Axis.Z;
			}
			return Result;
		}
	}
#endif	  // USE_USD_SDK

	bool ReadState(const UE::FUsdStage& Stage, const FString& DomePath, double Time, FState& OutState)
	{
		OutState = FState();
#if USE_USD_SDK
		if (!ReadGradient(Stage, DomePath, Time, OutState.Gradient))
		{
			return false;
		}
		OutState.Tint = ReadTint(Stage, DomePath, Time);

		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		const pxr::UsdTimeCode TimeCode(Time);
		pxr::TfToken Mode;
		if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(ModeAttr)); Attr && Attr.Get(&Mode, TimeCode))
		{
			OutState.Mode = Mode == pxr::TfToken("hdri") ? EMode::Hdri
				: Mode == pxr::TfToken("timeofday") ? EMode::TimeOfDay
				: EMode::Gradient;
		}
		ReadTimeOfDay(Stage, DomePath, Time, OutState.TimeOfDay);
		pxr::SdfAssetPath Hdri;
		if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(HdriAttr)); Attr && Attr.Get(&Hdri, TimeCode))
		{
			OutState.HdriFile = UsdToUnreal::ConvertString(Hdri.GetResolvedPath());
		}
		OutState.DomeFromUe = DomeFromUeMatrix(Prim, Time);
		OutState.bVisible = pxr::UsdGeomImageable(Prim).ComputeVisibility(TimeCode) != pxr::UsdGeomTokens->invisible;
		return true;
#else
		return false;
#endif
	}

	bool WriteMode(const UE::FUsdStage& Stage, const FString& DomePath, EMode Mode)
	{
#if USE_USD_SDK
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim Prim = Stage ? ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath))) : pxr::UsdPrim();
		if (!Prim)
		{
			return false;
		}
		return Prim.CreateAttribute(Token(ModeAttr), pxr::SdfValueTypeNames->Token, /*custom*/ false)
			.Set(pxr::TfToken(Mode == EMode::Hdri ? "hdri" : Mode == EMode::TimeOfDay ? "timeofday" : "gradient"));
#else
		return false;
#endif
	}

	bool WriteHdri(const UE::FUsdStage& Stage, const FString& DomePath, const FString& AbsoluteFile)
	{
#if USE_USD_SDK
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdStageRefPtr PxrStage = Stage ? ToPxr(Stage) : pxr::UsdStageRefPtr();
		const pxr::SdfLayerHandle Master = PxrStage ? FindMasterLayer(PxrStage) : pxr::SdfLayerHandle();
		pxr::UsdPrim Prim = PxrStage ? PxrStage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath))) : pxr::UsdPrim();
		if (!Master || !Prim)
		{
			return false;
		}
		pxr::UsdEditContext EditContext(PxrStage, pxr::UsdEditTarget(Master));
		pxr::UsdAttribute Attr = Prim.CreateAttribute(Token(HdriAttr), pxr::SdfValueTypeNames->Asset, /*custom*/ false);
		if (AbsoluteFile.IsEmpty())
		{
			return Attr.Clear();
		}
		// Relative to master when the image lives in or under master's folder, so the publish can move.
		FString Authored = AbsoluteFile;
		FPaths::NormalizeFilename(Authored);
		FString Relative = Authored;
		const FString MasterDir = FPaths::GetPath(UsdToUnreal::ConvertString(Master->GetRealPath())) + TEXT("/");
		if (FPaths::MakePathRelativeTo(Relative, *MasterDir) && !Relative.StartsWith(TEXT("..")))
		{
			Authored = TEXT("./") + Relative;
		}
		return Attr.Set(pxr::SdfAssetPath(TCHAR_TO_UTF8(*Authored)));
#else
		return false;
#endif
	}

	FString UpdateMasterTexture(const UE::FUsdStage& Stage, const FString& DomePath)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return FString();
		}
		{
			FScopedUsdAllocs UsdAllocs;
			const pxr::UsdStageRefPtr PxrStage = ToPxr(Stage);
			const pxr::SdfLayerHandle Master = FindMasterLayer(PxrStage);
			const pxr::SdfPath Path(TCHAR_TO_UTF8(*DomePath));
			pxr::UsdLuxDomeLight Dome(PxrStage->GetPrimAtPath(Path));
			if (!Master || !Dome)
			{
				return FString();
			}
			pxr::TfToken Mode;
			ReadMasterDefault(Master, Path, ModeAttr, Mode);
			pxr::SdfAssetPath Hdri;
			ReadMasterDefault(Master, Path, HdriAttr, Hdri);
			if (Mode == pxr::TfToken("hdri") && !Hdri.GetAssetPath().empty())
			{
				pxr::UsdEditContext EditContext(PxrStage, pxr::UsdEditTarget(Master));
				Dome.CreateTextureFileAttr().Set(pxr::SdfAssetPath(Hdri.GetAssetPath()));
				Dome.CreateTextureFormatAttr().Set(pxr::TfToken("latlong"));
				return UsdToUnreal::ConvertString(Hdri.GetAssetPath());
			}
		}
		return BakeMasterGradient(Stage, DomePath);
#else
		return FString();
#endif
	}

	bool EnsureVisibleToCamera(const UE::FUsdStage& Stage, const FString& DomePath)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdStageRefPtr PxrStage = ToPxr(Stage);
		const pxr::SdfLayerHandle Master = FindMasterLayer(PxrStage);
		const pxr::SdfPath Path(TCHAR_TO_UTF8(*DomePath));
		pxr::UsdPrim Prim = PxrStage->GetPrimAtPath(Path);
		if (!Master || !Prim)
		{
			return false;
		}
		// Karma's dome lights the scene but leaves the background empty unless "Render Light Geometry" is on (Houdini's
		// Dome Light LOP sets it; plain USD doesn't), so a Theatre sky rendered black in Karma.
		const pxr::TfToken Name("inputs:karma:light:renderlightgeo");
		if (Master->GetAttributeAtPath(Path.AppendProperty(Name)))
		{
			return false;
		}
		pxr::UsdEditContext EditContext(PxrStage, pxr::UsdEditTarget(Master));
		return Prim.CreateAttribute(Name, pxr::SdfValueTypeNames->Bool, /*custom*/ false).Set(true);
#else
		return false;
#endif
	}

	// --- Time of day -------------------------------------------------------------------------------------------------

	bool ReadTimeOfDay(const UE::FUsdStage& Stage, const FString& DomePath, double Time, FTimeOfDay& OutTimeOfDay)
	{
		OutTimeOfDay = FTimeOfDay();
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		if (!Prim)
		{
			return false;
		}
		const pxr::UsdTimeCode TimeCode(Time);
		auto ReadFloat = [&](const TCHAR* Name, float& InOut)
		{
			float Value = 0.f;
			if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(Name)); Attr && Attr.Get(&Value, TimeCode))
			{
				InOut = Value;
			}
		};
		ReadFloat(LatitudeAttr, OutTimeOfDay.Latitude);
		ReadFloat(LongitudeAttr, OutTimeOfDay.Longitude);
		ReadFloat(UtcOffsetAttr, OutTimeOfDay.UtcOffset);
		ReadFloat(HourAttr, OutTimeOfDay.Hour);
		ReadFloat(NorthAttr, OutTimeOfDay.North);
		ReadFloat(CloudsAttr, OutTimeOfDay.Clouds);
		std::string Date;
		if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(DateAttr)); Attr && Attr.Get(&Date, TimeCode))
		{
			TArray<FString> Parts;
			UsdToUnreal::ConvertString(Date).ParseIntoArray(Parts, TEXT("-"));
			int32 Year = 0, Month = 0, Day = 0;
			if (Parts.Num() == 3 && LexTryParseString(Year, *Parts[0]) && LexTryParseString(Month, *Parts[1])
				&& LexTryParseString(Day, *Parts[2]) && FDateTime::Validate(Year, Month, Day, 0, 0, 0, 0))
			{
				OutTimeOfDay.Year = Year;
				OutTimeOfDay.Month = Month;
				OutTimeOfDay.Day = Day;
			}
		}
		return true;
#else
		return false;
#endif
	}

	bool HasTimeOfDay(const UE::FUsdStage& Stage, const FString& DomePath)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		const pxr::UsdAttribute Attr = Prim ? Prim.GetAttribute(Token(HourAttr)) : pxr::UsdAttribute();
		return Attr && Attr.HasValue();
#else
		return false;
#endif
	}

	bool WriteTimeOfDay(const UE::FUsdStage& Stage, const FString& DomePath, const FTimeOfDay& TimeOfDay)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		if (!Prim)
		{
			return false;
		}
		pxr::SdfChangeBlock ChangeBlock;
		auto WriteFloat = [&](const TCHAR* Name, float Value)
		{
			Prim.CreateAttribute(Token(Name), pxr::SdfValueTypeNames->Float, /*custom*/ false).Set(Value);
		};
		WriteFloat(LatitudeAttr, TimeOfDay.Latitude);
		WriteFloat(LongitudeAttr, TimeOfDay.Longitude);
		WriteFloat(UtcOffsetAttr, TimeOfDay.UtcOffset);
		WriteFloat(HourAttr, TimeOfDay.Hour);
		WriteFloat(NorthAttr, TimeOfDay.North);
		WriteFloat(CloudsAttr, TimeOfDay.Clouds);
		const FString Date = FString::Printf(TEXT("%04d-%02d-%02d"), TimeOfDay.Year, TimeOfDay.Month, TimeOfDay.Day);
		Prim.CreateAttribute(Token(DateAttr), pxr::SdfValueTypeNames->String, /*custom*/ false).Set(std::string(TCHAR_TO_UTF8(*Date)));
		return true;
#else
		return false;
#endif
	}

	void SunPosition(const FTimeOfDay& TimeOfDay, double& OutElevation, double& OutAzimuth)
	{
		// NOAA General Solar Position Calculations (gml.noaa.gov/grad/solcalc/solareqns.PDF), no refraction.
		int32 Year = TimeOfDay.Year, Month = TimeOfDay.Month, Day = TimeOfDay.Day;
		if (!FDateTime::Validate(Year, Month, Day, 0, 0, 0, 0))
		{
			Year = 2026;
			Month = 6;
			Day = 21;
		}
		const double DaysInYear = FDateTime::IsLeapYear(Year) ? 366.0 : 365.0;
		const double Hour = FMath::Clamp<double>(TimeOfDay.Hour, 0.0, 24.0);
		const double DayOfYear = FDateTime(Year, Month, Day).GetDayOfYear();
		const double Gamma = 2.0 * UE_DOUBLE_PI / DaysInYear * (DayOfYear - 1.0 + (Hour - 12.0) / 24.0);
		const double EquationOfTime = 229.18 * (0.000075 + 0.001868 * FMath::Cos(Gamma) - 0.032077 * FMath::Sin(Gamma)
			- 0.014615 * FMath::Cos(2.0 * Gamma) - 0.040849 * FMath::Sin(2.0 * Gamma));
		const double Declination = 0.006918 - 0.399912 * FMath::Cos(Gamma) + 0.070257 * FMath::Sin(Gamma)
			- 0.006758 * FMath::Cos(2.0 * Gamma) + 0.000907 * FMath::Sin(2.0 * Gamma)
			- 0.002697 * FMath::Cos(3.0 * Gamma) + 0.00148 * FMath::Sin(3.0 * Gamma);
		const double TimeOffset = EquationOfTime + 4.0 * TimeOfDay.Longitude - 60.0 * TimeOfDay.UtcOffset;
		const double SolarMinutes = Hour * 60.0 + TimeOffset;
		const double HourAngle = FMath::DegreesToRadians(SolarMinutes / 4.0 - 180.0);
		const double Latitude = FMath::DegreesToRadians(FMath::Clamp<double>(TimeOfDay.Latitude, -90.0, 90.0));

		const double CosZenith = FMath::Sin(Latitude) * FMath::Sin(Declination)
			+ FMath::Cos(Latitude) * FMath::Cos(Declination) * FMath::Cos(HourAngle);
		OutElevation = 90.0 - FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(CosZenith, -1.0, 1.0)));
		const double Azimuth = FMath::RadiansToDegrees(FMath::Atan2(FMath::Sin(HourAngle),
			FMath::Cos(HourAngle) * FMath::Sin(Latitude) - FMath::Tan(Declination) * FMath::Cos(Latitude))) + 180.0;
		OutAzimuth = FMath::Fmod(Azimuth + 360.0, 360.0);
	}

	FVector SunDirection(const FTimeOfDay& TimeOfDay)
	{
		double Elevation = 0.0, Azimuth = 0.0;
		SunPosition(TimeOfDay, Elevation, Azimuth);
		// Heading measured from Unreal +X, clockwise seen from above, which in Unreal's left-handed Z-up is towards +Y.
		const double Heading = FMath::DegreesToRadians(Azimuth - TimeOfDay.North);
		const double Up = FMath::DegreesToRadians(Elevation);
		return FVector(FMath::Cos(Up) * FMath::Cos(Heading), FMath::Cos(Up) * FMath::Sin(Heading), FMath::Sin(Up));
	}

	float SunIntensityFor(const FTimeOfDay& TimeOfDay)
	{
		double Elevation = 0.0, Azimuth = 0.0;
		SunPosition(TimeOfDay, Elevation, Azimuth);
		// Unreal's atmosphere dims a low sun itself; this only puts it out once it has set, and lets clouds take a share.
		const float Night = float(FMath::SmoothStep(-4.0, 0.0, Elevation));
		const float Clouds = 1.f - 0.6f * FMath::Clamp(TimeOfDay.Clouds, 0.f, 1.f);
		return FMath::Max(TimeOfDay.SunIntensity, 0.f) * Night * Clouds;
	}

	FString MakeSunKey(const FTimeOfDay& TimeOfDay)
	{
		// Only what moves or dims the sun: fog, haze and dust change the air, not the sun light.
		return FString::Printf(TEXT("tod:%.4f|%.4f|%.3f|%04d-%02d-%02d|%.4f|%.3f|%.3f|%.4f"), TimeOfDay.Latitude, TimeOfDay.Longitude,
			TimeOfDay.UtcOffset, TimeOfDay.Year, TimeOfDay.Month, TimeOfDay.Day, TimeOfDay.Hour, TimeOfDay.North, TimeOfDay.Clouds,
			TimeOfDay.SunIntensity);
	}

	// --- The sun in an HDRI ------------------------------------------------------------------------------------------

	FVector DirectionFromDomeUV(const FVector2D& UV, const FMatrix44d& DomeFromUe)
	{
		// DomeFromUe's rows map Unreal to dome-local (a rotation), so its transpose maps back.
		const FVector Local = LocalFromUV(UV);
		return FVector(
			DomeFromUe.M[0][0] * Local.X + DomeFromUe.M[1][0] * Local.Y + DomeFromUe.M[2][0] * Local.Z,
			DomeFromUe.M[0][1] * Local.X + DomeFromUe.M[1][1] * Local.Y + DomeFromUe.M[2][1] * Local.Z,
			DomeFromUe.M[0][2] * Local.X + DomeFromUe.M[1][2] * Local.Y + DomeFromUe.M[2][2] * Local.Z).GetSafeNormal();
	}

	namespace
	{
		/** Calls Visit(X, Y, AngleDegrees) for every pixel within MaxDegrees of Centre (a dome-local direction). */
		template <typename FVisit>
		void ForEachPixelNear(const FLatLongImage& Image, const FVector& Centre, double MaxDegrees, FVisit&& Visit)
		{
			const double CentreLatitude = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Centre.Y, -1.0, 1.0)));
			const double MinLatitude = FMath::Max(-90.0, CentreLatitude - MaxDegrees);
			const double MaxLatitude = FMath::Min(90.0, CentreLatitude + MaxDegrees);
			const int32 Y0 = FMath::Clamp(FMath::FloorToInt32((90.0 - MaxLatitude) / 180.0 * Image.Height), 0, Image.Height - 1);
			const int32 Y1 = FMath::Clamp(FMath::CeilToInt32((90.0 - MinLatitude) / 180.0 * Image.Height), 0, Image.Height - 1);
			const double CosMax = FMath::Cos(FMath::DegreesToRadians(MaxDegrees));
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				for (int32 X = 0; X < Image.Width; ++X)
				{
					const FVector Direction = LocalFromUV(FVector2D((X + 0.5) / Image.Width, (Y + 0.5) / Image.Height));
					const double Cos = FVector::DotProduct(Direction, Centre);
					if (Cos >= CosMax)
					{
						Visit(X, Y, FMath::RadiansToDegrees(FMath::Acos(FMath::Min(Cos, 1.0))));
					}
				}
			}
		}

		/** Solid angle of one pixel on row Y. */
		double PixelSolidAngle(const FLatLongImage& Image, int32 Y)
		{
			const double Latitude = (0.5 - (Y + 0.5) / Image.Height) * UE_DOUBLE_PI;
			return (2.0 * UE_DOUBLE_PI / Image.Width) * (UE_DOUBLE_PI / Image.Height) * FMath::Cos(Latitude);
		}

		/** The furthest the sun's disc may reach, and the ring around it the sky behind is read from (degrees). */
		constexpr double MaxSunRadius = 6.0;
		constexpr double RingInner = 8.0;
		constexpr double RingOuter = 14.0;
	}

	FSunEstimate FindSun(const FLatLongImage& Image)
	{
		FSunEstimate Sun;
		if (Image.Width < 16 || Image.Height < 8 || Image.Pixels.Num() != Image.Width * Image.Height)
		{
			return Sun;
		}

		// Where the most light is: the brightest cell of a coarse grid (a clipped disc a pixel wide still adds up there),
		// then the brightest pixel in that cell. Above the horizon, a little below allowed for a tilted image.
		const int32 Cell = FMath::Max(1, Image.Width / 256);
		double BestCell = -1.0;
		int32 BestX = 0, BestY = 0;
		const int32 LastRow = FMath::Min(Image.Height, FMath::CeilToInt32(Image.Height * 0.53));
		for (int32 CY = 0; CY + Cell <= LastRow; CY += Cell)
		{
			for (int32 CX = 0; CX + Cell <= Image.Width; CX += Cell)
			{
				double Sum = 0.0;
				for (int32 Y = CY; Y < CY + Cell; ++Y)
				{
					for (int32 X = CX; X < CX + Cell; ++X)
					{
						Sum += Luminance(Image.Pixels[Y * Image.Width + X]);
					}
				}
				if (Sum > BestCell)
				{
					BestCell = Sum;
					BestX = CX;
					BestY = CY;
				}
			}
		}
		float Peak = -1.f;
		int32 PeakX = BestX, PeakY = BestY;
		for (int32 Y = BestY; Y < BestY + Cell; ++Y)
		{
			for (int32 X = BestX; X < BestX + Cell; ++X)
			{
				const float Value = Luminance(Image.Pixels[Y * Image.Width + X]);
				if (Value > Peak)
				{
					Peak = Value;
					PeakX = X;
					PeakY = Y;
				}
			}
		}
		const FVector PeakDirection = LocalFromUV(FVector2D((PeakX + 0.5) / Image.Width, (PeakY + 0.5) / Image.Height));

		// The sky around it (median of a ring, per channel), and the disc: everything near that clearly outshines it.
		TArray<float> RingR, RingG, RingB, RingL;
		ForEachPixelNear(Image, PeakDirection, RingOuter, [&](int32 X, int32 Y, double Angle)
		{
			if (Angle >= RingInner)
			{
				const FLinearColor& C = Image.Pixels[Y * Image.Width + X];
				RingR.Add(C.R);
				RingG.Add(C.G);
				RingB.Add(C.B);
				RingL.Add(Luminance(C));
			}
		});
		auto Median = [](TArray<float>& Values)
		{
			if (Values.IsEmpty())
			{
				return 0.f;
			}
			Values.Sort();
			return Values[Values.Num() / 2];
		};
		Sun.Background = FLinearColor(Median(RingR), Median(RingG), Median(RingB), 1.f);
		const float BackgroundLuminance = FMath::Max(Median(RingL), 1e-6f);
		const float Threshold = FMath::Max(4.f * BackgroundLuminance, 0.05f * Peak);

		double Radius = 0.0;
		FVector Weighted = FVector::ZeroVector;
		ForEachPixelNear(Image, PeakDirection, MaxSunRadius, [&](int32 X, int32 Y, double Angle)
		{
			const float Value = Luminance(Image.Pixels[Y * Image.Width + X]);
			if (Value >= Threshold)
			{
				Radius = FMath::Max(Radius, Angle);
				const FVector Direction = LocalFromUV(FVector2D((X + 0.5) / Image.Width, (Y + 0.5) / Image.Height));
				Weighted += Direction * (double(Value - BackgroundLuminance) * PixelSolidAngle(Image, Y));
			}
		});
		const FVector Centre = Weighted.IsNearlyZero() ? PeakDirection : Weighted.GetSafeNormal();
		// Plus a pixel, so the disc's edge pixels are inside.
		Radius = FMath::Clamp(Radius + 180.0 / Image.Height, 0.5, MaxSunRadius);

		// What the disc adds above the sky behind it.
		FLinearColor Added(0.f, 0.f, 0.f, 0.f);
		ForEachPixelNear(Image, Centre, Radius, [&](int32 X, int32 Y, double)
		{
			const FLinearColor Excess = Image.Pixels[Y * Image.Width + X] - Sun.Background;
			const float Omega = float(PixelSolidAngle(Image, Y));
			Added.R += FMath::Max(Excess.R, 0.f) * Omega;
			Added.G += FMath::Max(Excess.G, 0.f) * Omega;
			Added.B += FMath::Max(Excess.B, 0.f) * Omega;
		});

		// The whole upper sky's light, to tell a sun from a bright patch of an overcast sky.
		double Sky = 0.0;
		for (int32 Y = 0; Y < Image.Height / 2; ++Y)
		{
			const double Omega = PixelSolidAngle(Image, Y);
			for (int32 X = 0; X < Image.Width; ++X)
			{
				Sky += Luminance(Image.Pixels[Y * Image.Width + X]) * Omega;
			}
		}

		const double Illuminance = Luminance(Added);
		Sun.UV = DomeUV(Centre, FMatrix44d::Identity);
		Sun.RadiusDegrees = Radius;
		const float Brightest = FMath::Max3(Added.R, Added.G, Added.B);
		Sun.Color = Brightest > 0.f ? FLinearColor(Added.R / Brightest, Added.G / Brightest, Added.B / Brightest, 1.f) : FLinearColor::White;
		Sun.bFound = Peak >= 4.f * BackgroundLuminance && Illuminance >= 0.08 * Sky && Centre.Y > -0.035;
		Sun.Illuminance = Sun.bFound ? Illuminance : 0.0;
		return Sun;
	}

	void PaintOutSun(FLatLongImage& Image, const FSunEstimate& Sun)
	{
		if (!Sun.bFound || Image.Pixels.Num() != Image.Width * Image.Height)
		{
			return;
		}
		const double Inner = Sun.RadiusDegrees;
		const double Outer = Sun.RadiusDegrees * 1.5;
		ForEachPixelNear(Image, LocalFromUV(Sun.UV), Outer, [&](int32 X, int32 Y, double Angle)
		{
			FLinearColor& Pixel = Image.Pixels[Y * Image.Width + X];
			const float Blend = float(1.0 - FMath::SmoothStep(Inner, Outer, Angle));
			// Never brighter than it was: the sky behind may hold darker detail (a cloud edge) worth keeping.
			const FLinearColor Target(FMath::Min(Pixel.R, Sun.Background.R), FMath::Min(Pixel.G, Sun.Background.G),
				FMath::Min(Pixel.B, Sun.Background.B), Pixel.A);
			Pixel = FMath::Lerp(Pixel, Target, Blend);
		});
	}

	FString MakeHdriSunKey(const FString& File, const FDateTime& FileTime, const FMatrix44d& DomeFromUe, const FLinearColor& Tint)
	{
		FString Key = FString::Printf(TEXT("hdri:%s|%lld"), *FPaths::GetCleanFilename(File), FileTime.GetTicks());
		for (int32 Row = 0; Row < 3; ++Row)
		{
			Key += FString::Printf(TEXT("|%.4f,%.4f,%.4f"), DomeFromUe.M[Row][0], DomeFromUe.M[Row][1], DomeFromUe.M[Row][2]);
		}
		return Key + FString::Printf(TEXT("|%.4f,%.4f,%.4f"), Tint.R, Tint.G, Tint.B);
	}

	FString ReadSunKey(const UE::FUsdStage& Stage, const FString& DomePath, double Time)
	{
#if USE_USD_SDK
		if (!Stage || DomePath.IsEmpty())
		{
			return FString();
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdPrim Prim = ToPxr(Stage)->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath)));
		std::string Key;
		if (Prim)
		{
			if (const pxr::UsdAttribute Attr = Prim.GetAttribute(Token(SunKeyAttr)); Attr && Attr.Get(&Key, pxr::UsdTimeCode(Time)))
			{
				return UsdToUnreal::ConvertString(Key);
			}
		}
#endif
		return FString();
	}

	FString FindRigSun(const UE::FUsdStage& Stage)
	{
		if (!Stage)
		{
			return FString();
		}
		const UE::FUsdPrim World = Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world")));
		if (!World)
		{
			return FString();
		}
		for (const UE::FUsdPrim& Scope : World.GetChildren())
		{
			for (const UE::FUsdPrim& Group : Scope.GetChildren())
			{
				if (Group.GetName() != FName(TEXT("lightrig")))
				{
					continue;
				}
				for (const UE::FUsdPrim& Light : Group.GetChildren())
				{
					if (Light.IsA(FName(TEXT("DistantLight"))))
					{
						return Light.GetPrimPath().GetString();
					}
				}
			}
		}
		return FString();
	}

	bool WriteSun(const UE::FUsdStage& Stage, const FString& SunPath, const FVector& Direction, float Intensity,
		const FLinearColor* Color, const FString& DomePath, const FString& Key)
	{
#if USE_USD_SDK
		if (!Stage || SunPath.IsEmpty() || Direction.IsNearlyZero())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdStageRefPtr PxrStage = ToPxr(Stage);
		pxr::UsdPrim Prim = PxrStage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*SunPath)));
		const pxr::UsdGeomXformable Xformable(Prim);
		const pxr::UsdLuxLightAPI Light(Prim);
		if (!Xformable || !Light)
		{
			return false;
		}
		bool bResetsStack = false;
		const std::vector<pxr::UsdGeomXformOp> Ops = Xformable.GetOrderedXformOps(&bResetsStack);
		if (Ops.size() != 1 || Ops[0].GetOpType() != pxr::UsdGeomXformOp::TypeTransform)
		{
			UE_LOG(LogTheatreSky, Warning, TEXT("Cannot point the sun %s: it needs a single xformOp:transform."), *SunPath);
			return false;
		}

		// A DistantLight shines down its local -Z, so +Z points at the sun. Unreal -> USD world: (x, z, y) on a Y-up
		// stage, (x, -y, z) on a Z-up one.
		const bool bZUp = pxr::UsdGeomGetStageUpAxis(PxrStage) == pxr::UsdGeomTokens->z;
		const FVector D = Direction.GetSafeNormal();
		const pxr::GfVec3d ToSun = bZUp ? pxr::GfVec3d(D.X, -D.Y, D.Z) : pxr::GfVec3d(D.X, D.Z, D.Y);
		const pxr::GfVec3d WorldUp = bZUp ? pxr::GfVec3d(0, 0, 1) : pxr::GfVec3d(0, 1, 0);
		pxr::GfVec3d AxisX = pxr::GfCross(WorldUp, ToSun);
		if (AxisX.GetLength() < 1e-6)
		{
			AxisX = pxr::GfVec3d(1, 0, 0);	  // straight up or down
		}
		AxisX.Normalize();
		const pxr::GfVec3d AxisY = pxr::GfCross(ToSun, AxisX);
		pxr::GfMatrix4d WorldRotation(1.0);
		WorldRotation.SetRow3(0, AxisX);
		WorldRotation.SetRow3(1, AxisY);
		WorldRotation.SetRow3(2, ToSun);

		// Into the parent's space (rotation only), keeping the sun's own position and scale.
		const pxr::UsdTimeCode TimeCode = pxr::UsdTimeCode::Default();
		pxr::GfMatrix4d Local(1.0);
		Xformable.GetLocalTransformation(&Local, &bResetsStack, TimeCode);
		pxr::GfMatrix4d ParentToWorld = bResetsStack ? pxr::GfMatrix4d(1.0) : pxr::UsdGeomImageable(Prim).ComputeParentToWorldTransform(TimeCode);
		ParentToWorld.SetTranslateOnly(pxr::GfVec3d(0.0));
		pxr::GfMatrix4d NewLocal = WorldRotation * ParentToWorld.GetInverse();
		for (int32 Row = 0; Row < 3; ++Row)
		{
			pxr::GfVec3d Axis = NewLocal.GetRow3(Row);
			Axis.Normalize();
			NewLocal.SetRow3(Row, Axis * Local.GetRow3(Row).GetLength());
		}
		NewLocal.SetRow(3, Local.GetRow(3));

		pxr::SdfChangeBlock ChangeBlock;
		Ops[0].Set(NewLocal);
		// intensity x 2^exposure is what lights: keep the exposure the user set.
		float Exposure = 0.f;
		Light.GetExposureAttr().Get(&Exposure);
		Light.CreateIntensityAttr().Set(FMath::Max(Intensity, 0.f) / FMath::Exp2(Exposure));
		if (Color)
		{
			Light.CreateColorAttr().Set(ToVec(*Color));
		}
		if (pxr::UsdPrim Dome = PxrStage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath))))
		{
			Dome.CreateAttribute(Token(SunKeyAttr), pxr::SdfValueTypeNames->String, /*custom*/ false).Set(std::string(TCHAR_TO_UTF8(*Key)));
		}
		return true;
#else
		return false;
#endif
	}
}

namespace TheatreSky
{
	bool ReadSunDirection(const UE::FUsdStage& Stage, const FString& SunPath, double Time, FVector& OutDirection)
	{
#if USE_USD_SDK
		if (!Stage || SunPath.IsEmpty())
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		const pxr::UsdStageRefPtr PxrStage = ToPxr(Stage);
		const pxr::UsdGeomXformable Xformable(PxrStage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*SunPath))));
		if (!Xformable)
		{
			return false;
		}
		// +Z of the light in world, back to Unreal: the inverse of WriteSun's (x, z, y) / (x, -y, z).
		pxr::GfVec3d Z = Xformable.ComputeLocalToWorldTransform(pxr::UsdTimeCode(Time)).GetRow3(2);
		if (Z.GetLength() < 1e-9)
		{
			return false;
		}
		Z.Normalize();
		const bool bZUp = pxr::UsdGeomGetStageUpAxis(PxrStage) == pxr::UsdGeomTokens->z;
		OutDirection = bZUp ? FVector(Z[0], -Z[1], Z[2]) : FVector(Z[0], Z[2], Z[1]);
		return true;
#else
		return false;
#endif
	}

	TConstArrayView<FPlace> GetPlaces()
	{
		using EDst = FPlace::EDaylightSaving;
		static const FPlace Places[] = {
			{TEXT("Beijing"), 39.9042f, 116.4074f, 8.f, EDst::None},
			{TEXT("Cape Town"), -33.9249f, 18.4241f, 2.f, EDst::None},
			{TEXT("Kathmandu"), 27.7172f, 85.3240f, 5.75f, EDst::None},
			{TEXT("Mumbai"), 19.0760f, 72.8777f, 5.5f, EDst::None},
			{TEXT("Moscow"), 55.7558f, 37.6173f, 3.f, EDst::None},
			{TEXT("Tokyo"), 35.6762f, 139.6503f, 9.f, EDst::None},
			{TEXT("New York"), 40.7128f, -74.0060f, -5.f, EDst::UnitedStates},
			{TEXT("London"), 51.5074f, -0.1278f, 0.f, EDst::Europe},
			{TEXT("Paris"), 48.8566f, 2.3522f, 1.f, EDst::Europe},
		};
		return Places;
	}

	int32 FindPlace(float Latitude, float Longitude)
	{
		const TConstArrayView<FPlace> Places = GetPlaces();
		for (int32 Index = 0; Index < Places.Num(); ++Index)
		{
			if (FMath::Abs(Places[Index].Latitude - Latitude) < 0.01f && FMath::Abs(Places[Index].Longitude - Longitude) < 0.01f)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	float PlaceUtcOffset(const FPlace& Place, int32 Year, int32 Month, int32 Day)
	{
		// The day the clocks change counts as changed (they change in the small hours).
		auto NthSunday = [Year](int32 InMonth, int32 N)
		{
			const int32 FirstDay = int32(FDateTime(Year, InMonth, 1).GetDayOfWeek());	   // Monday = 0 .. Sunday = 6
			return 1 + (6 - FirstDay + 7) % 7 + 7 * (N - 1);
		};
		auto LastSunday = [Year](int32 InMonth)
		{
			const int32 Last = FDateTime::DaysInMonth(Year, InMonth);
			return Last - (int32(FDateTime(Year, InMonth, Last).GetDayOfWeek()) - 6 + 7) % 7;
		};
		auto OnOrAfter = [Month, Day](int32 M, int32 D) { return Month > M || (Month == M && Day >= D); };
		if (!FDateTime::Validate(Year, Month, Day, 0, 0, 0, 0))
		{
			return Place.StandardOffset;
		}
		bool bSummer = false;
		switch (Place.DaylightSaving)
		{
			case FPlace::EDaylightSaving::UnitedStates:	// second Sunday of March .. first Sunday of November
				bSummer = OnOrAfter(3, NthSunday(3, 2)) && !OnOrAfter(11, NthSunday(11, 1));
				break;
			case FPlace::EDaylightSaving::Europe:	// last Sunday of March .. last Sunday of October
				bSummer = OnOrAfter(3, LastSunday(3)) && !OnOrAfter(10, LastSunday(10));
				break;
			default:
				break;
		}
		return Place.StandardOffset + (bSummer ? 1.f : 0.f);
	}
}
