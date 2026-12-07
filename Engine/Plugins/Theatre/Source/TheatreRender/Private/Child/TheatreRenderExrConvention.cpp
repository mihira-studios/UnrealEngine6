// Copyright Epic Games, Inc. All Rights Reserved.
//
// Ported verbatim from the spike (TheatreRenderSpikeExrConvention.cpp), BUILT and VERIFIED 2026-10-01 on cor sc_01 shot 843-963.

#include "Child/TheatreRenderExrConvention.h"

#include "Child/TheatreRenderTags.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>
#include <vector>

THIRD_PARTY_INCLUDES_START
#include "OpenEXR/ImfChannelList.h"
#include "OpenEXR/ImfFrameBuffer.h"
#include "OpenEXR/ImfHeader.h"
#include "OpenEXR/ImfInputPart.h"
#include "OpenEXR/ImfMultiPartInputFile.h"
#include "OpenEXR/ImfMultiPartOutputFile.h"
#include "OpenEXR/ImfOutputPart.h"
#include "OpenEXR/ImfStringAttribute.h"
#include "Imath/half.h"
THIRD_PARTY_INCLUDES_END

namespace TheatreRender::Child::Private
{
	static size_t PixelTypeSize(Imf::PixelType InType)
	{
		return InType == Imf::HALF ? 2 : 4; // UINT and FLOAT are 4 bytes
	}

	/** One channel of one part, fully read into memory. */
	struct FChannelData
	{
		std::string Name;
		Imf::Channel Channel;
		std::vector<char> Pixels;
	};

	struct FPartData
	{
		Imf::Header Header;
		std::vector<FChannelData> Channels;
	};

	static Imf::Slice MakeSlice(FChannelData& InChannel, const Imath::Box2i& InWindow)
	{
		const size_t Width = static_cast<size_t>(InWindow.max.x - InWindow.min.x + 1);
		const size_t Size = PixelTypeSize(InChannel.Channel.type);
		// OpenEXR addresses slices by absolute pixel coordinates; offset the base so (min.x, min.y) lands at element 0.
		char* Base = InChannel.Pixels.data()
			- (static_cast<ptrdiff_t>(InWindow.min.x) + static_cast<ptrdiff_t>(InWindow.min.y) * static_cast<ptrdiff_t>(Width)) * static_cast<ptrdiff_t>(Size);
		return Imf::Slice(InChannel.Channel.type, Base, Size, Size * Width, InChannel.Channel.xSampling, InChannel.Channel.ySampling);
	}

	static const FChannelData* FindChannel(const FPartData& InPart, const std::string& InName)
	{
		for (const FChannelData& Channel : InPart.Channels)
		{
			if (Channel.Name == InName)
			{
				return &Channel;
			}
		}
		return nullptr;
	}

	/** The Cryptomatte typename MRQ wrote ("beauty_ObjectID"), from the "cryptomatte/<key>/name" metadata; empty if none. */
	static std::string FindCryptomatteTypename(const std::vector<FPartData>& InParts, std::string* OutManifest)
	{
		if (InParts.empty())
		{
			return std::string();
		}
		const Imf::Header& Header0 = InParts[0].Header;
		for (Imf::Header::ConstIterator It = Header0.begin(); It != Header0.end(); ++It)
		{
			const std::string AttrName = It.name();
			if (AttrName.rfind("cryptomatte/", 0) != 0 || AttrName.size() < 5 || AttrName.compare(AttrName.size() - 5, 5, "/name") != 0)
			{
				continue;
			}
			const std::string Base = AttrName.substr(0, AttrName.size() - 5);
			const Imf::StringAttribute* Name = Header0.findTypedAttribute<Imf::StringAttribute>(AttrName);
			const Imf::StringAttribute* Manifest = Header0.findTypedAttribute<Imf::StringAttribute>(Base + "/manifest");
			if (Name && Manifest)
			{
				if (OutManifest)
				{
					*OutManifest = Manifest->value();
				}
				return Name->value();
			}
		}
		return std::string();
	}

	/**
	 * Removes the Cryptomatte from the delivered file (user ruling 2026-10-13: only tagged mattes ship): the rank parts
	 * "<typename>00".. and every "cryptomatte/*" header attribute. The pass is still rendered; the masks are built from
	 * it before this runs.
	 */
	static void StripCryptomatte(std::vector<FPartData>& InOutParts)
	{
		const std::string Typename = FindCryptomatteTypename(InOutParts, nullptr);
		if (!Typename.empty())
		{
			InOutParts.erase(std::remove_if(InOutParts.begin(), InOutParts.end(), [&Typename](const FPartData& Part)
			{
				if (!Part.Header.hasName())
				{
					return false;
				}
				const std::string& Name = Part.Header.name();
				return Name.size() == Typename.size() + 2 && Name.compare(0, Typename.size(), Typename) == 0
					&& isdigit(static_cast<unsigned char>(Name[Typename.size()])) && isdigit(static_cast<unsigned char>(Name[Typename.size() + 1]));
			}), InOutParts.end());
		}
		for (FPartData& Part : InOutParts)
		{
			std::vector<std::string> Doomed;
			for (Imf::Header::ConstIterator It = Part.Header.begin(); It != Part.Header.end(); ++It)
			{
				if (std::string(It.name()).rfind("cryptomatte/", 0) == 0)
				{
					Doomed.push_back(It.name());
				}
			}
			for (const std::string& Name : Doomed)
			{
				Part.Header.erase(Name);
			}
		}
	}

	/**
	 * One matte layer per tag colour in use (ADR 65 as changed 2026-10-13): part "<kind>_<NN>", HALF RGBA. A = summed
	 * Cryptomatte coverage of every slot tagged that colour (anti-aliased edges; slots sharing a colour share a layer),
	 * RGB = the tag colour (scene-linear, like beauty) premultiplied by A, so it composites like any premultiplied layer. Untagged slots, foliage and "default" get nothing. Every layer of the
	 * shot is written in every frame (zero where its slots are off screen), so channels are the same frame to frame.
	 * Returns false with OutReason set (no layers) if the file has no usable Cryptomatte.
	 */
	static bool BuildTagMasks(const std::vector<FPartData>& InParts, const TheatreRender::Child::FShotTags& InTags, std::vector<FPartData>& OutParts, FString& OutReason)
	{
		if (InTags.Layers.IsEmpty())
		{
			return true;	// nothing tagged: no layers, nothing to report
		}
		// The Cryptomatte typename and manifest (MRQ writes the metadata into every part).
		std::string ManifestText;
		const std::string Typename = FindCryptomatteTypename(InParts, &ManifestText);
		if (Typename.empty())
		{
			OutReason = TEXT("no Cryptomatte metadata in the file (is the Object ID node in the graph?)");
			return false;
		}

		// Manifest: matte name -> 8-hex hash. Hash -> colour for the slots that have one.
		TSharedPtr<FJsonObject> Manifest;
		const FString ManifestString = UTF8_TO_TCHAR(ManifestText.c_str());
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestString), Manifest) || !Manifest.IsValid())
		{
			OutReason = TEXT("the Cryptomatte manifest is not valid JSON");
			return false;
		}
		// Cryptomatte id -> index of its layer in InTags.Layers, for tagged slots only.
		TMap<uint32, int32> LayerById;
		for (const auto& Entry : Manifest->Values)
		{
			if (const TheatreRender::Child::FRenderTag* Tag = InTags.Tagged.Find(FString(Entry.Key)))
			{
				LayerById.Add(FParse::HexNumber(*Entry.Value->AsString()), InTags.Layers.IndexOfByKey(Tag->Layer));
			}
		}

		// The rank parts "<typename>00", "01", ...: (id, coverage, id, coverage) in R, G, B, A.
		struct FRank { const float* Id; const float* Coverage; };
		std::vector<FRank> Ranks;
		const FPartData* First = nullptr;
		for (int32 Index = 0; Index < 100; ++Index)
		{
			char Suffix[8];
			snprintf(Suffix, sizeof(Suffix), "%02d", Index);
			const std::string PartName = Typename + Suffix;
			const auto Found = std::find_if(InParts.begin(), InParts.end(),
				[&PartName](const FPartData& Part) { return Part.Header.hasName() && Part.Header.name() == PartName; });
			if (Found == InParts.end())
			{
				break;
			}
			First = First ? First : &*Found;
			const FChannelData* R = FindChannel(*Found, PartName + ".R");
			const FChannelData* G = FindChannel(*Found, PartName + ".G");
			const FChannelData* B = FindChannel(*Found, PartName + ".B");
			const FChannelData* A = FindChannel(*Found, PartName + ".A");
			if (!R || !G || !B || !A || R->Channel.type != Imf::FLOAT || G->Channel.type != Imf::FLOAT
				|| B->Channel.type != Imf::FLOAT || A->Channel.type != Imf::FLOAT || Found->Header.dataWindow() != First->Header.dataWindow())
			{
				OutReason = FString::Printf(TEXT("Cryptomatte part '%hs' is not four float channels over the same data window"), PartName.c_str());
				return false;
			}
			Ranks.push_back({ reinterpret_cast<const float*>(R->Pixels.data()), reinterpret_cast<const float*>(G->Pixels.data()) });
			Ranks.push_back({ reinterpret_cast<const float*>(B->Pixels.data()), reinterpret_cast<const float*>(A->Pixels.data()) });
		}
		if (!First)
		{
			OutReason = FString::Printf(TEXT("no Cryptomatte rank parts named '%hs00'..."), Typename.c_str());
			return false;
		}

		const Imath::Box2i Window = First->Header.dataWindow();
		const size_t NumPixels = static_cast<size_t>(Window.max.x - Window.min.x + 1) * static_cast<size_t>(Window.max.y - Window.min.y + 1);

		// Accumulate coverage per layer in float, then write each layer as premultiplied HALF RGBA in its tag colour.
		const int32 NumLayers = InTags.Layers.Num();
		TArray<FLinearColor> LayerColours;
		LayerColours.Init(FLinearColor::Black, NumLayers);
		for (const TPair<FString, TheatreRender::Child::FRenderTag>& Pair : InTags.Tagged)
		{
			const int32 Index = InTags.Layers.IndexOfByKey(Pair.Value.Layer);
			if (Index != INDEX_NONE)
			{
				LayerColours[Index] = Pair.Value.Linear;	// every slot in a layer has the same key, so the same colour
			}
		}
		std::vector<float> Coverage(static_cast<size_t>(NumLayers) * NumPixels, 0.f);
		for (size_t Pixel = 0; Pixel < NumPixels; ++Pixel)
		{
			for (const FRank& Rank : Ranks)
			{
				const float RankCoverage = Rank.Coverage[Pixel];
				if (RankCoverage <= 0.f)
				{
					continue;
				}
				uint32 Id;
				FMemory::Memcpy(&Id, &Rank.Id[Pixel], sizeof(Id));
				if (const int32* Layer = LayerById.Find(Id))
				{
					Coverage[static_cast<size_t>(*Layer) * NumPixels + Pixel] += RankCoverage;
				}
			}
		}

		for (int32 Layer = 0; Layer < NumLayers; ++Layer)
		{
			const std::string LayerName = TCHAR_TO_UTF8(*InTags.Layers[Layer]);
			FPartData Part;
			Part.Header = First->Header;	// windows and compression; the Cryptomatte metadata is stripped afterwards
			Part.Header.setName(LayerName);
			Imf::ChannelList Channels;
			const char* Components[] = { "R", "G", "B", "A" };
			for (const char* Component : Components)
			{
				FChannelData Channel{ LayerName + "." + Component, Imf::Channel(Imf::HALF), std::vector<char>(NumPixels * sizeof(Imath::half)) };
				Channels.insert(Channel.Name.c_str(), Channel.Channel);
				Part.Channels.push_back(std::move(Channel));
			}
			Part.Header.channels() = Channels;

			const FLinearColor& Colour = LayerColours[Layer];
			Imath::half* Out[4];
			for (int32 Component = 0; Component < 4; ++Component)
			{
				Out[Component] = reinterpret_cast<Imath::half*>(Part.Channels[Component].Pixels.data());
			}
			const float* In = Coverage.data() + static_cast<size_t>(Layer) * NumPixels;
			for (size_t Pixel = 0; Pixel < NumPixels; ++Pixel)
			{
				const float Alpha = FMath::Min(In[Pixel], 1.f);
				Out[0][Pixel] = Imath::half(Colour.R * Alpha);
				Out[1][Pixel] = Imath::half(Colour.G * Alpha);
				Out[2][Pixel] = Imath::half(Colour.B * Alpha);
				Out[3][Pixel] = Imath::half(Alpha);
			}
			OutParts.push_back(std::move(Part));
		}
		return true;
	}
}

FString TheatreRender::Child::GetPassForPart(const FString& InPartName)
{
	if (InPartName == TEXT("beauty") || InPartName == TEXT("depth") || InPartName == TEXT("normal"))
	{
		return InPartName;
	}
	return InPartName == TEXT("depth_preview") ? FString(TEXT("depth")) : FString(TEXT("mattes"));
}

bool TheatreRender::Child::RewriteExrToTheatreConvention(const FString& InPath, const FShotTags* InTags, FString& OutError, FString* OutTagColourSkipped,
	const FDepthRange* InShotDepth, const TSet<FString>* InKeepPasses)
{
	using namespace TheatreRender::Child::Private;

	const FString TempPath = InPath + TEXT(".convention.tmp");
	try
	{
		std::vector<FPartData> Parts;
		{
			Imf::MultiPartInputFile In(TCHAR_TO_ANSI(*InPath));
			for (int PartIndex = 0; PartIndex < In.parts(); ++PartIndex)
			{
				FPartData Part{ In.header(PartIndex), {} };
				const Imath::Box2i Window = Part.Header.dataWindow();
				const size_t NumPixels = static_cast<size_t>(Window.max.x - Window.min.x + 1) * static_cast<size_t>(Window.max.y - Window.min.y + 1);

				for (Imf::ChannelList::ConstIterator It = Part.Header.channels().begin(); It != Part.Header.channels().end(); ++It)
				{
					Part.Channels.push_back(FChannelData{ It.name(), It.channel(), std::vector<char>(NumPixels * PixelTypeSize(It.channel().type)) });
				}

				Imf::FrameBuffer FrameBuffer;
				for (FChannelData& Channel : Part.Channels)
				{
					FrameBuffer.insert(Channel.Name.c_str(), MakeSlice(Channel, Window));
				}
				Imf::InputPart InputPart(In, PartIndex);
				InputPart.setFrameBuffer(FrameBuffer);
				InputPart.readPixels(Window.min.y, Window.max.y);
				Parts.push_back(std::move(Part));
			}
		}

		// MRQ prefixes pass parts with the renderer name ("Deferred_depth", "Deferred_normal") as soon as a branch has
		// more than one renderer, which the Object ID node (Cryptomatte) adds. Strip it so the conventions below, and
		// the files, are the same with or without Cryptomatte.
		const std::string DeferredPrefix = "Deferred_";
		for (FPartData& Part : Parts)
		{
			const std::string PartName = Part.Header.hasName() ? Part.Header.name() : std::string();
			if (PartName.rfind(DeferredPrefix, 0) != 0)
			{
				continue;
			}
			Part.Header.setName(PartName.substr(DeferredPrefix.size()));
			Imf::ChannelList Renamed;
			for (FChannelData& Channel : Part.Channels)
			{
				if (Channel.Name.rfind(DeferredPrefix, 0) == 0)
				{
					Channel.Name = Channel.Name.substr(DeferredPrefix.size());
				}
				Renamed.insert(Channel.Name.c_str(), Channel.Channel);
			}
			Part.Header.channels() = Renamed;
		}

		// Apply the conventions to the headers and channel sets.
		bool bSawBeauty = false;
		bool bSawDepth = false;
		for (FPartData& Part : Parts)
		{
			const std::string PartName = Part.Header.hasName() ? Part.Header.name() : std::string();
			if (PartName == "FinalImage")
			{
				bSawBeauty = true;
				Part.Header.setName("beauty");
				Imf::ChannelList Renamed;
				for (FChannelData& Channel : Part.Channels)
				{
					Channel.Name = "beauty." + Channel.Name;
					Renamed.insert(Channel.Name.c_str(), Channel.Channel);
				}
				Part.Header.channels() = Renamed;
			}
			else if (PartName == "depth")
			{
				bSawDepth = true;
				auto Source = std::find_if(Part.Channels.begin(), Part.Channels.end(),
					[](const FChannelData& Channel) { return Channel.Name == "depth.R"; });
				if (Source == Part.Channels.end())
				{
					OutError = FString::Printf(TEXT("%s: depth part has no depth.R channel."), *InPath);
					return false;
				}
				FChannelData Z = std::move(*Source);
				Z.Name = "depth.Z";
				Part.Channels.clear();
				Part.Channels.push_back(std::move(Z));
				Imf::ChannelList Single;
				Single.insert(Part.Channels[0].Name.c_str(), Part.Channels[0].Channel);
				Part.Header.channels() = Single;
			}
		}
		if (!bSawBeauty || !bSawDepth)
		{
			OutError = FString::Printf(TEXT("%s: expected parts 'FinalImage' and 'depth' (found beauty=%d depth=%d)."),
				*InPath, bSawBeauty ? 1 : 0, bSawDepth ? 1 : 0);
			return false;
		}

		// A viewable copy of depth beside the real one (2026-10-14: raw cm reads as all white in any viewer).
		if (InShotDepth && !InShotDepth->IsEmpty())
		{
			const auto DepthPart = std::find_if(Parts.begin(), Parts.end(),
				[](const FPartData& Part) { return Part.Header.hasName() && Part.Header.name() == "depth"; });
			const FChannelData& Z = DepthPart->Channels[0];
			if (Z.Channel.type == Imf::FLOAT)
			{
				const float* Depth = reinterpret_cast<const float*>(Z.Pixels.data());
				const size_t NumPixels = Z.Pixels.size() / sizeof(float);
				FPartData Preview;
				Preview.Header = DepthPart->Header;
				Preview.Header.setName("depth_preview");
				Imf::ChannelList Channels;
				for (const char* Component : { "R", "G", "B" })
				{
					FChannelData Channel{ std::string("depth_preview.") + Component, Imf::Channel(Imf::HALF), std::vector<char>(NumPixels * sizeof(Imath::half)) };
					Channels.insert(Channel.Name.c_str(), Channel.Channel);
					Preview.Channels.push_back(std::move(Channel));
				}
				Preview.Header.channels() = Channels;
				Imath::half* Out[3];
				for (int32 Component = 0; Component < 3; ++Component)
				{
					Out[Component] = reinterpret_cast<Imath::half*>(Preview.Channels[Component].Pixels.data());
				}
				for (size_t Pixel = 0; Pixel < NumPixels; ++Pixel)
				{
					Out[0][Pixel] = Out[1][Pixel] = Out[2][Pixel] = Imath::half(DepthPreview01(Depth[Pixel], *InShotDepth));
				}
				Parts.insert(DepthPart + 1, std::move(Preview));
			}
		}

		// Colour tags (ADR 65): one matte layer per tag colour, built from the Cryptomatte, which is then removed from
		// the delivered file (only tagged mattes ship). The tag map goes on every part as `theatre/tags`.
		std::vector<FPartData> Masks;
		if (InTags && !InTags->IsEmpty())
		{
			FString Reason;
			if (!BuildTagMasks(Parts, *InTags, Masks, Reason) && OutTagColourSkipped)
			{
				*OutTagColourSkipped = Reason;
			}
		}
		for (FPartData& Mask : Masks)
		{
			Parts.push_back(std::move(Mask));
		}
		StripCryptomatte(Parts);	// also strips the cryptomatte/* metadata the masks inherited

		// preset.passes (the render menu's checkboxes): drop the parts of every pass not asked for. Everything above still
		// ran on the full frame, so the mattes and depth_preview are built the same whatever is kept.
		if (InKeepPasses && !InKeepPasses->IsEmpty())
		{
			Parts.erase(std::remove_if(Parts.begin(), Parts.end(), [InKeepPasses](const FPartData& Part)
			{
				const FString Name = Part.Header.hasName() ? FString(UTF8_TO_TCHAR(Part.Header.name().c_str())) : FString();
				return !InKeepPasses->Contains(GetPassForPart(Name));
			}), Parts.end());
			if (Parts.empty())
			{
				OutError = FString::Printf(TEXT("%s: none of the selected passes is in this frame (mattes need colour-tagged characters, props or environments)."), *InPath);
				return false;
			}
		}
		if (InTags && !InTags->IsEmpty())
		{
			const std::string TagsJson = TCHAR_TO_UTF8(*InTags->HeaderJson);
			for (FPartData& Part : Parts)
			{
				Part.Header.insert("theatre/tags", Imf::StringAttribute(TagsJson));
			}
		}

		{
			std::vector<Imf::Header> Headers;
			for (const FPartData& Part : Parts)
			{
				Headers.push_back(Part.Header);
			}
			Imf::MultiPartOutputFile Out(TCHAR_TO_ANSI(*TempPath), Headers.data(), static_cast<int>(Headers.size()));
			for (int PartIndex = 0; PartIndex < static_cast<int>(Parts.size()); ++PartIndex)
			{
				FPartData& Part = Parts[PartIndex];
				const Imath::Box2i Window = Part.Header.dataWindow();
				Imf::FrameBuffer FrameBuffer;
				for (FChannelData& Channel : Part.Channels)
				{
					FrameBuffer.insert(Channel.Name.c_str(), MakeSlice(Channel, Window));
				}
				Imf::OutputPart OutputPart(Out, PartIndex);
				OutputPart.setFrameBuffer(FrameBuffer);
				OutputPart.writePixels(Window.max.y - Window.min.y + 1);
			}
		}
	}
	catch (const std::exception& Exception)
	{
		IFileManager::Get().Delete(*TempPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ true);
		OutError = FString::Printf(TEXT("%s: OpenEXR error: %hs"), *InPath, Exception.what());
		return false;
	}

	if (!IFileManager::Get().Move(*InPath, *TempPath, /*bReplace*/ true, /*bEvenIfReadOnly*/ true))
	{
		IFileManager::Get().Delete(*TempPath, false, true);
		OutError = FString::Printf(TEXT("%s: could not replace the original with the rewritten file."), *InPath);
		return false;
	}
	return true;
}

bool TheatreRender::Child::ScanExrDepthRange(const FString& InPath, FDepthRange& InOutRange, FString& OutError)
{
	try
	{
		Imf::MultiPartInputFile In(TCHAR_TO_ANSI(*InPath));
		for (int PartIndex = 0; PartIndex < In.parts(); ++PartIndex)
		{
			const Imf::Header& Header = In.header(PartIndex);
			const std::string Name = Header.hasName() ? Header.name() : std::string();
			if (Name != "depth" && Name != "Deferred_depth")
			{
				continue;
			}
			// MRQ writes the distance in R ("Deferred_depth.R"); the Theatre convention renames it "depth.Z".
			const Imf::Channel* Found = nullptr;
			std::string Channel;
			for (const char* Candidate : { ".R", ".Z" })
			{
				Channel = Name + Candidate;
				if ((Found = Header.channels().findChannel(Channel)) != nullptr)
				{
					break;
				}
			}
			if (!Found)
			{
				OutError = FString::Printf(TEXT("%s: the depth part has no R or Z channel"), *InPath);
				return false;
			}
			const Imath::Box2i Window = Header.dataWindow();
			const int32 Width = Window.max.x - Window.min.x + 1;
			std::vector<float> Depth(static_cast<size_t>(Width) * static_cast<size_t>(Window.max.y - Window.min.y + 1));
			char* Base = reinterpret_cast<char*>(Depth.data())
				- (static_cast<ptrdiff_t>(Window.min.x) + static_cast<ptrdiff_t>(Window.min.y) * Width) * static_cast<ptrdiff_t>(sizeof(float));
			Imf::FrameBuffer FrameBuffer;
			FrameBuffer.insert(Channel.c_str(), Imf::Slice(Imf::FLOAT, Base, sizeof(float), sizeof(float) * Width));
			Imf::InputPart Part(In, PartIndex);
			Part.setFrameBuffer(FrameBuffer);
			Part.readPixels(Window.min.y, Window.max.y);
			for (const float Value : Depth)
			{
				if (Value < DepthSkyCm)
				{
					InOutRange.Near = FMath::Min(InOutRange.Near, Value);
					InOutRange.Far = FMath::Max(InOutRange.Far, Value);
				}
			}
			return true;
		}
	}
	catch (const std::exception& Exception)
	{
		OutError = FString::Printf(TEXT("%s: OpenEXR error: %hs"), *InPath, Exception.what());
		return false;
	}
	OutError = FString::Printf(TEXT("%s: no depth part"), *InPath);
	return false;
}
