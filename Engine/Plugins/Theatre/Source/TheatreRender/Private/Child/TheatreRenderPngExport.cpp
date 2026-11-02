// Copyright Epic Games, Inc. All Rights Reserved.

#include "Child/TheatreRenderPngExport.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include <exception>
#include <string>

THIRD_PARTY_INCLUDES_START
#include "OpenEXR/ImfChannelList.h"
#include "OpenEXR/ImfFrameBuffer.h"
#include "OpenEXR/ImfHeader.h"
#include "OpenEXR/ImfInputPart.h"
#include "OpenEXR/ImfMultiPartInputFile.h"
THIRD_PARTY_INCLUDES_END

namespace TheatreRender::Child::PngPrivate
{
	/** One EXR part read as float, channels keyed by their suffix ("R", "Z", ...). */
	struct FPart
	{
		FString Name;
		int32 Width = 0;
		int32 Height = 0;
		TMap<FString, TArray<float>> Channels;

		const float* Find(const TCHAR* InSuffix) const
		{
			const TArray<float>* Found = Channels.Find(InSuffix);
			return Found ? Found->GetData() : nullptr;
		}
	};

	/** Linear [0, 1] -> 8-bit sRGB, through a 64K table (exact to the 8-bit code, also in the steep toe). */
	static uint8 ToSrgb8(float InLinear)
	{
		static const TArray<uint8> Lut = []()
		{
			TArray<uint8> Table;
			Table.SetNumUninitialized(65536);
			for (int32 Index = 0; Index < 65536; ++Index)
			{
				const float Value = Index / 65535.f;
				const float Encoded = Value <= 0.0031308f ? Value * 12.92f : 1.055f * FMath::Pow(Value, 1.f / 2.4f) - 0.055f;
				Table[Index] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Encoded * 255.f), 0, 255));
			}
			return Table;
		}();
		return Lut[static_cast<int32>(FMath::Clamp(InLinear, 0.f, 1.f) * 65535.f + 0.5f)];
	}

	static uint8 ToLinear8(float InValue)
	{
		return static_cast<uint8>(FMath::Clamp(InValue, 0.f, 1.f) * 255.f + 0.5f);
	}

	static bool ReadParts(const FString& InPath, TArray<FPart>& OutParts, FString& OutError)
	{
		try
		{
			Imf::MultiPartInputFile In(TCHAR_TO_ANSI(*InPath));
			for (int PartIndex = 0; PartIndex < In.parts(); ++PartIndex)
			{
				const Imf::Header& Header = In.header(PartIndex);
				const Imath::Box2i Window = Header.dataWindow();
				FPart& Part = OutParts.AddDefaulted_GetRef();
				Part.Name = Header.hasName() ? FString(UTF8_TO_TCHAR(Header.name().c_str())) : FString();
				Part.Width = Window.max.x - Window.min.x + 1;
				Part.Height = Window.max.y - Window.min.y + 1;
				const size_t NumPixels = static_cast<size_t>(Part.Width) * static_cast<size_t>(Part.Height);

				// Every channel is read as FLOAT; OpenEXR converts HALF on the way in.
				Imf::FrameBuffer FrameBuffer;
				for (Imf::ChannelList::ConstIterator It = Header.channels().begin(); It != Header.channels().end(); ++It)
				{
					const FString Name = UTF8_TO_TCHAR(It.name());
					int32 Dot = INDEX_NONE;
					const FString Suffix = Name.FindLastChar(TEXT('.'), Dot) ? Name.Mid(Dot + 1) : Name;
					TArray<float>& Pixels = Part.Channels.Add(Suffix);
					Pixels.SetNumUninitialized(static_cast<int32>(NumPixels));
					char* Base = reinterpret_cast<char*>(Pixels.GetData())
						- (static_cast<ptrdiff_t>(Window.min.x) + static_cast<ptrdiff_t>(Window.min.y) * Part.Width) * static_cast<ptrdiff_t>(sizeof(float));
					FrameBuffer.insert(It.name(), Imf::Slice(Imf::FLOAT, Base, sizeof(float), sizeof(float) * Part.Width));
				}
				Imf::InputPart InputPart(In, PartIndex);
				InputPart.setFrameBuffer(FrameBuffer);
				InputPart.readPixels(Window.min.y, Window.max.y);
			}
		}
		catch (const std::exception& Exception)
		{
			OutError = FString::Printf(TEXT("%s: OpenEXR error: %hs"), *InPath, Exception.what());
			return false;
		}
		return true;
	}

	static bool WritePng(IImageWrapperModule& InWrapper, const FString& InPath, const void* InRaw, int64 InRawSize, int32 InWidth, int32 InHeight,
		ERGBFormat InFormat, int32 InBitDepth, FString& OutError)
	{
		const TSharedPtr<IImageWrapper> Png = InWrapper.CreateImageWrapper(EImageFormat::PNG);
		if (!Png || !Png->SetRaw(InRaw, InRawSize, InWidth, InHeight, InFormat, InBitDepth))
		{
			OutError = FString::Printf(TEXT("%s: could not encode the PNG"), *InPath);
			return false;
		}
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(InPath), /*Tree*/ true);
		if (!FFileHelper::SaveArrayToFile(Png->GetCompressed(), *InPath))
		{
			OutError = FString::Printf(TEXT("%s: could not write the file"), *InPath);
			return false;
		}
		return true;
	}
}

bool TheatreRender::Child::ExportExrLayersToPng(const FString& InExrPath, const FString& InPngDir, const FDepthRange& InDepth,
	const TMap<FString, FColor>& InLayerColours, TArray<FString>& OutFiles, FString& OutError)
{
	using namespace TheatreRender::Child::PngPrivate;

	// "{stem}.{frame}.exr" -> "{stem}", "{frame}" (the frame keeps its padding).
	const FString Base = FPaths::GetBaseFilename(InExrPath);
	int32 Dot = INDEX_NONE;
	if (!Base.FindLastChar(TEXT('.'), Dot))
	{
		OutError = FString::Printf(TEXT("%s: not a {stem}.{frame}.exr name"), *InExrPath);
		return false;
	}
	const FString Stem = Base.Left(Dot);
	const FString Frame = Base.Mid(Dot + 1);

	TArray<FPart> Parts;
	if (!ReadParts(InExrPath, Parts, OutError))
	{
		return false;
	}

	// Loaded on the game thread by the runner before the parallel export; this only looks it up.
	IImageWrapperModule& Wrapper = FModuleManager::GetModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	for (const FPart& Part : Parts)
	{
		if (Part.Name == TEXT("depth_preview"))
		{
			continue;	// png/depth already is the viewable depth (same scale)
		}
		const FString Path = InPngDir / Part.Name / FString::Printf(TEXT("%s_%s.%s.png"), *Stem, *Part.Name, *Frame);
		const int64 NumPixels = int64(Part.Width) * Part.Height;

		if (Part.Name == TEXT("depth"))
		{
			const float* Z = Part.Find(TEXT("Z"));
			if (!Z)
			{
				OutError = FString::Printf(TEXT("%s: the depth part has no Z channel"), *InExrPath);
				return false;
			}
			TArray64<uint16> Grey;
			Grey.SetNumUninitialized(NumPixels);
			for (int64 Pixel = 0; Pixel < NumPixels; ++Pixel)
			{
				if (InDepth.IsEmpty() || !(Z[Pixel] < DepthSkyCm))
				{
					Grey[Pixel] = 0;	// sky (or no geometry anywhere in the shot)
					continue;
				}
				Grey[Pixel] = static_cast<uint16>(1 + FMath::RoundToInt(DepthPreview01(Z[Pixel], InDepth) * 65534.f));	// same scale as depth_preview
			}
			if (!WritePng(Wrapper, Path, Grey.GetData(), Grey.Num() * sizeof(uint16), Part.Width, Part.Height, ERGBFormat::Gray, 16, OutError))
			{
				return false;
			}
			OutFiles.Add(Path);
			continue;
		}

		const float* R = Part.Find(TEXT("R"));
		const float* G = Part.Find(TEXT("G"));
		const float* B = Part.Find(TEXT("B"));
		const float* A = Part.Find(TEXT("A"));
		if (!R || !G || !B)
		{
			OutError = FString::Printf(TEXT("%s: part '%s' has no R, G, B channels"), *InExrPath, *Part.Name);
			return false;
		}

		TArray64<uint8> Rgba;
		Rgba.SetNumUninitialized(NumPixels * 4);
		uint8* Out = Rgba.GetData();
		if (Part.Name == TEXT("beauty"))
		{
			for (int64 Pixel = 0; Pixel < NumPixels; ++Pixel, Out += 4)
			{
				Out[0] = ToSrgb8(R[Pixel]);
				Out[1] = ToSrgb8(G[Pixel]);
				Out[2] = ToSrgb8(B[Pixel]);
				Out[3] = 255;
			}
		}
		else if (Part.Name == TEXT("normal"))
		{
			for (int64 Pixel = 0; Pixel < NumPixels; ++Pixel, Out += 4)
			{
				Out[0] = ToLinear8(R[Pixel]);
				Out[1] = ToLinear8(G[Pixel]);
				Out[2] = ToLinear8(B[Pixel]);
				Out[3] = 255;
			}
		}
		else
		{
			// A tag matte layer: premultiplied tag colour x coverage in the EXR; straight alpha in the PNG.
			if (!A)
			{
				OutError = FString::Printf(TEXT("%s: matte layer '%s' has no A channel"), *InExrPath, *Part.Name);
				return false;
			}
			const FColor* Colour = InLayerColours.Find(Part.Name);
			for (int64 Pixel = 0; Pixel < NumPixels; ++Pixel, Out += 4)
			{
				const float Alpha = FMath::Clamp(A[Pixel], 0.f, 1.f);
				if (Colour)
				{
					Out[0] = Colour->R;
					Out[1] = Colour->G;
					Out[2] = Colour->B;
				}
				else
				{
					const float Inverse = Alpha > 0.f ? 1.f / Alpha : 0.f;
					Out[0] = ToSrgb8(R[Pixel] * Inverse);
					Out[1] = ToSrgb8(G[Pixel] * Inverse);
					Out[2] = ToSrgb8(B[Pixel] * Inverse);
				}
				Out[3] = ToLinear8(Alpha);
			}
		}
		if (!WritePng(Wrapper, Path, Rgba.GetData(), Rgba.Num(), Part.Width, Part.Height, ERGBFormat::RGBA, 8, OutError))
		{
			return false;
		}
		OutFiles.Add(Path);
	}
	return true;
}

bool TheatreRender::Child::WritePngDepthRange(const FString& InPngDir, const FDepthRange& InDepth, FString& OutError)
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	if (InDepth.IsEmpty())
	{
		Root->SetField(TEXT("nearCm"), MakeShared<FJsonValueNull>());
		Root->SetField(TEXT("farCm"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Root->SetNumberField(TEXT("nearCm"), InDepth.Near);
		Root->SetNumberField(TEXT("farCm"), InDepth.Far);
	}
	Root->SetStringField(TEXT("encoding"), TEXT("16-bit grey, linear in INVERSE depth over the shot: 65535 = nearCm, 1 = farCm, 0 = sky. "
		"depthCm = 1 / (1/farCm + (value - 1) / 65534 * (1/nearCm - 1/farCm))."));

	FString Text;
	FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
	const FString Path = InPngDir / TEXT("depth") / TEXT("depth_range.json");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree*/ true);
	if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("could not write '%s'"), *Path);
		return false;
	}
	return true;
}
