#include "Core/LandscapeLibrary.h"

#include "Core/Assert.h"
#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Scene.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace
{
constexpr std::array<char, 8> LandscapeMagic = {'P', 'P', 'G', 'R', 'O', 'U', 'N', 'D'};
constexpr uint32 LandscapeVersion = 1;
constexpr size_t NumTileSamples = static_cast<size_t>(LandscapeTileSamples) * LandscapeTileSamples;

/** What follows a tile's first byte. */
constexpr uint8 OneHeight = 1;
constexpr uint8 OneLayer = 2;

static_assert(std::endian::native == std::endian::little, "Landscape files have the numbers of little-endian machines");

template <typename T>
void Append(std::vector<uint8>& Out, std::span<const T> Values)
{
	const size_t Start = Out.size();
	Out.resize(Start + Values.size_bytes());
	std::memcpy(Out.data() + Start, Values.data(), Values.size_bytes());
}

/** Reads numbers one after the other, and none once there are too few. */
struct FByteReader
{
	std::span<const uint8> Bytes;
	bool bOk = true;

	template <typename T>
	void Read(std::span<T> Out)
	{
		if (!bOk || Bytes.size() < Out.size_bytes())
		{
			bOk = false;
			return;
		}
		std::memcpy(Out.data(), Bytes.data(), Out.size_bytes());
		Bytes = Bytes.subspan(Out.size_bytes());
	}

	template <typename T>
	T Read()
	{
		T Value{};
		Read(std::span<T>(&Value, 1));
		return Value;
	}
};

template <typename T>
bool AreAllEqual(const std::vector<T>& Values)
{
	return std::all_of(Values.begin(), Values.end(), [&Values](const T& Value) { return Value == Values.front(); });
}
} // namespace

FLandscapeId FLandscapeLibrary::Add(std::shared_ptr<const FLandscape> Landscape)
{
	PP_CHECKF(Landscape != nullptr, "No landscape to add");
	Entries.push_back({Landscape, Landscape});
	return static_cast<FLandscapeId>(Entries.size() - 1);
}

std::shared_ptr<const FLandscape> FLandscapeLibrary::Find(FLandscapeId Id) const
{
	return Id < Entries.size() ? Entries[Id].Current : nullptr;
}

void FLandscapeLibrary::Replace(FLandscapeId Id, std::shared_ptr<const FLandscape> Landscape)
{
	PP_CHECKF(Id < Entries.size() && Landscape != nullptr, "There is no such landscape to replace");
	Entries[Id].Current = std::move(Landscape);
}

FLandscapeSource FLandscapeLibrary::GetSource() const
{
	return [this](FLandscapeId Id) { return Find(Id); };
}

bool FLandscapeLibrary::IsModified(FLandscapeId Id) const
{
	return Id < Entries.size() && Entries[Id].Current != Entries[Id].Saved;
}

void FLandscapeLibrary::MarkSaved(FLandscapeId Id)
{
	PP_CHECKF(Id < Entries.size(), "There is no such landscape");
	Entries[Id].Saved = Entries[Id].Current;
}

std::vector<FLandscapeId> FLandscapeLibrary::GetModified() const
{
	std::vector<FLandscapeId> Ids;
	for (FLandscapeId Id = 0; Id < Entries.size(); ++Id)
	{
		if (IsModified(Id))
		{
			Ids.push_back(Id);
		}
	}
	return Ids;
}

void FLandscapeLibrary::RevertModified()
{
	for (FEntry& Entry : Entries)
	{
		Entry.Current = Entry.Saved;
	}
}

std::vector<uint8> WriteLandscape(const FLandscape& Landscape)
{
	std::vector<uint8> Bytes;
	const FLandscapeSize& Size = Landscape.GetSize();
	Append<char>(Bytes, LandscapeMagic);
	Append<uint32>(Bytes, std::array{LandscapeVersion, Size.TilesX, Size.TilesZ});
	Append<float>(Bytes, std::array{Size.Spacing});
	for (uint32 Z = 0; Z < Size.TilesZ; ++Z)
	{
		for (uint32 X = 0; X < Size.TilesX; ++X)
		{
			const FLandscapeTile& Tile = *Landscape.GetTile(X, Z);
			const bool bOneHeight = AreAllEqual(Tile.Heights);
			const bool bOneLayer = AreAllEqual(Tile.Layers);
			Bytes.push_back(static_cast<uint8>((bOneHeight ? OneHeight : 0) | (bOneLayer ? OneLayer : 0)));
			Append(Bytes, std::span<const float>(Tile.Heights).first(bOneHeight ? 1 : NumTileSamples));
			Append(Bytes, std::span<const glm::u8vec4>(Tile.Layers).first(bOneLayer ? 1 : NumTileSamples));
		}
	}
	return Bytes;
}

std::shared_ptr<const FLandscape> ReadLandscape(std::span<const uint8> Bytes, std::string& OutError)
{
	FByteReader Reader{Bytes};
	std::array<char, LandscapeMagic.size()> Magic{};
	Reader.Read(std::span<char>(Magic));
	if (!Reader.bOk || Magic != LandscapeMagic)
	{
		OutError = "it is no landscape file";
		return nullptr;
	}
	if (const uint32 Version = Reader.Read<uint32>(); Version != LandscapeVersion)
	{
		OutError = "it has the version " + std::to_string(Version) + ", which this engine does not know";
		return nullptr;
	}
	FLandscapeSize Size;
	Size.TilesX = Reader.Read<uint32>();
	Size.TilesZ = Reader.Read<uint32>();
	Size.Spacing = Reader.Read<float>();
	if (!Reader.bOk || !Size.IsValid())
	{
		OutError = "it has a size that no landscape has";
		return nullptr;
	}
	const std::shared_ptr<const FLandscape> Flat = FLandscape::MakeFlat(Size);
	const glm::ivec2 NumSamples = Flat->GetNumSamples();
	FLandscapePatch Patch;
	Patch.Count = NumSamples;
	Patch.Heights.resize(static_cast<size_t>(NumSamples.x) * static_cast<size_t>(NumSamples.y));
	Patch.Layers.resize(Patch.Heights.size());
	std::vector<float> Heights(NumTileSamples);
	std::vector<glm::u8vec4> Layers(NumTileSamples);
	for (uint32 TileZ = 0; TileZ < Size.TilesZ; ++TileZ)
	{
		for (uint32 TileX = 0; TileX < Size.TilesX; ++TileX)
		{
			const uint8 Flags = Reader.Read<uint8>();
			if ((Flags & OneHeight) != 0)
			{
				Heights.assign(NumTileSamples, Reader.Read<float>());
			}
			else
			{
				Reader.Read(std::span<float>(Heights));
			}
			if ((Flags & OneLayer) != 0)
			{
				Layers.assign(NumTileSamples, Reader.Read<glm::u8vec4>());
			}
			else
			{
				Reader.Read(std::span<glm::u8vec4>(Layers));
			}
			if (!Reader.bOk)
			{
				OutError = "it ends too early";
				return nullptr;
			}
			if (!std::all_of(Heights.begin(), Heights.end(), [](float Height) { return std::isfinite(Height); }))
			{
				OutError = "it has heights that are no numbers";
				return nullptr;
			}
			for (uint32 Z = 0; Z < LandscapeTileSamples; ++Z)
			{
				const size_t From = static_cast<size_t>(Z) * LandscapeTileSamples;
				const size_t To = Patch.GetIndex(static_cast<int32>(TileX * LandscapeTileQuads),
												 static_cast<int32>(TileZ * LandscapeTileQuads + Z));
				std::copy_n(Heights.begin() + static_cast<std::ptrdiff_t>(From),
							LandscapeTileSamples,
							Patch.Heights.begin() + static_cast<std::ptrdiff_t>(To));
				std::copy_n(Layers.begin() + static_cast<std::ptrdiff_t>(From),
							LandscapeTileSamples,
							Patch.Layers.begin() + static_cast<std::ptrdiff_t>(To));
			}
		}
	}
	return Flat->With(Patch);
}

bool SaveLandscapeToFile(const FLandscape& Landscape, const std::filesystem::path& File)
{
	std::error_code Error;
	std::filesystem::create_directories(File.parent_path(), Error);
	std::filesystem::path Beside = File;
	Beside += ".new";
	{
		const std::vector<uint8> Bytes = WriteLandscape(Landscape);
		std::ofstream Stream(Beside, std::ios::binary);
		Stream.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
		if (!Stream.flush())
		{
			Stream.close();
			std::filesystem::remove(Beside, Error);
			return false;
		}
	}
	std::filesystem::rename(Beside, File, Error);
	if (Error)
	{
		std::filesystem::remove(Beside, Error);
		return false;
	}
	return true;
}

void RegisterLandscapeAssets(FAssetManager& Assets, FLandscapeLibrary& Library)
{
	Assets.SetReader(
		EAssetType::Landscape,
		[&Library](const std::filesystem::path& File) -> FAssetFinisher
		{
			std::ifstream Stream(File, std::ios::binary);
			const std::vector<char> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
			std::string Error = "it cannot be opened";
			std::shared_ptr<const FLandscape> Landscape =
				Stream ? ReadLandscape(std::span(reinterpret_cast<const uint8*>(Bytes.data()), Bytes.size()), Error)
					   : nullptr;
			if (Landscape == nullptr)
			{
				PP_LOG(Assets, Error, "Cannot read the landscape %s: %s", PathToUtf8(File).c_str(), Error.c_str());
				return {};
			}
			return [&Library, Landscape = std::move(Landscape)]() { return Library.Add(Landscape); };
		});
	Assets.Register(EAssetType::Landscape, "builtin:Landscape", Library.Add(FLandscape::MakeFlat(FLandscapeSize{})));
}

std::optional<float>
FindLandscapeHeight(const FScene& Scene, const FLandscapeLibrary& Library, const glm::vec3& Location)
{
	std::optional<float> Highest;
	Scene.GetRegistry().ForEach<FLandscapeComponent>(
		[&](FEntity Entity, const FLandscapeComponent& Component)
		{
			const std::shared_ptr<const FLandscape> Landscape = Library.Find(Component.LandscapeId);
			const glm::mat4 World = Scene.GetWorldMatrix(Entity);
			const glm::vec3 Up(World[1]);
			constexpr float Slack = 1e-4f;
			if (Landscape == nullptr || !(Up.y > 0.0f) || std::abs(Up.x) > Slack * Up.y ||
				std::abs(Up.z) > Slack * Up.y || std::abs(World[0].y) > Slack || std::abs(World[2].y) > Slack)
			{
				return;
			}
			const glm::vec3 Local(glm::inverse(World) * glm::vec4(Location, 1.0f));
			const std::optional<float> Height = Landscape->GetHeight(glm::vec2(Local.x, Local.z));
			if (Height && std::isfinite(*Height))
			{
				const float InWorld = World[3].y + Up.y * *Height;
				Highest = Highest ? std::max(*Highest, InWorld) : InWorld;
			}
		});
	return Highest;
}
