// Copyright Epic Games, Inc. All Rights Reserved.
//
// Ported verbatim from the spike (TheatreRenderSpikeExrConvention.cpp), BUILT and VERIFIED 2026-10-01 on cor sc_01 shot 843-963.

#include "Child/TheatreRenderExrConvention.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#include <algorithm>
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
}

bool TheatreRender::Child::RewriteExrToTheatreConvention(const FString& InPath, FString& OutError)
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
