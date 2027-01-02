#include "../Graphics/GraphicsTestUtils.h"
#include "../AnimatedFbx.h"
#include "../LogCapture.h"

#include "Core/EngineTypes.h"
#include "Core/ImageIO.h"
#include "Editor/MaterialCompiler.h"
#include "Editor/Thumbnails.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace
{
constexpr const char* CrateDocument = R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
	{ "Id": 0, "Name": "Crate", "Components": {
		"MeshRenderer": { "Mesh": "builtin:Cube", "BaseColor": [0.9, 0.05, 0.05, 1] } } } ] })";

/** A project folder and the pictures of its files. */
struct FThumbnailFixture
{
	std::unique_ptr<FRenderDevice> Device;
	FTypeRegistry Types;
	std::unique_ptr<FThumbnails> Thumbnails;
	std::filesystem::path Project = std::filesystem::temp_directory_path() / "pp_editor_thumbnails";
	FMaterialCompiler Materials{Project, PP_SHADER_COMPILER};

	bool Init(nvrhi::Format Format = nvrhi::Format::RGBA8_UNORM)
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		std::filesystem::remove_all(Project);
		std::filesystem::create_directories(Project);
		RegisterEngineTypes(Types);
		Thumbnails = std::make_unique<FThumbnails>(
			*Device,
			Types,
			Project,
			Format,
			[this](std::string_view Reference, const FJson& Document, std::string& OutError)
			{ return Materials.Load(Reference, Document, OutError); });
		return true;
	}

	~FThumbnailFixture()
	{
		Thumbnails.reset();
		std::error_code Error;
		std::filesystem::remove_all(Project, Error);
	}

	FThumbnailFixture() = default;
	FThumbnailFixture(const FThumbnailFixture&) = delete;
	FThumbnailFixture& operator=(const FThumbnailFixture&) = delete;

	void Write(const char* Name, const std::string& Text) const
	{
		std::ofstream(Project / Name, std::ios::binary | std::ios::trunc) << Text;
	}

	void WriteImage(const char* Name, const FImageData& Image) const
	{
		REQUIRE(SavePng((Project / Name).string(), Image));
	}

	/** Makes the file look as if it had been written that many seconds later than it was. */
	void Touch(const char* Name, int32 Seconds) const
	{
		const std::filesystem::path File = Project / Name;
		std::filesystem::last_write_time(File, std::filesystem::last_write_time(File) + std::chrono::seconds(Seconds));
	}

	nvrhi::ITexture* Get(const char* Name) const
	{
		return Thumbnails->Get(Name, std::filesystem::last_write_time(Project / Name));
	}

	void Update(bool bMayDraw = true) const
	{
		Thumbnails->Update(bMayDraw);
		Device->EndOffscreenFrame();
	}

	/** Asks for a picture until it is another one than Old, for up to 20 seconds. */
	nvrhi::ITexture* WaitFor(const char* Name, const nvrhi::ITexture* Old = nullptr) const
	{
		const auto End = std::chrono::steady_clock::now() + std::chrono::seconds(20);
		nvrhi::ITexture* Picture = Get(Name);
		while (Picture == Old && std::chrono::steady_clock::now() < End)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			Update();
			Picture = Get(Name);
		}
		return Picture == Old ? nullptr : Picture;
	}

	FPixel ReadPixel(nvrhi::ITexture* Picture, uint32 X, uint32 Y) const
	{
		REQUIRE(Picture != nullptr);
		REQUIRE(Picture->getDesc().width == FThumbnails::Size);
		REQUIRE(Picture->getDesc().height == FThumbnails::Size);
		std::vector<uint8> Pixels;
		REQUIRE(Device->ReadbackTexture(Picture, Pixels));
		return GetPixel(Pixels, FThumbnails::Size, X, Y);
	}
};

#define REQUIRE_THUMBNAIL_FIXTURE(Name, ...)                                                                           \
	FThumbnailFixture Name;                                                                                            \
	if (!Name.Init(__VA_ARGS__))                                                                                       \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}

bool IsDark(const FPixel& Pixel)
{
	return Pixel.R < 60 && Pixel.G < 60 && Pixel.B < 60;
}
} // namespace

TEST_CASE("Images, models and prefabs have pictures, whatever the case of their names")
{
	for (const char* Name :
		 {"A.png", "A.JPG", "a.jpeg", "a.bmp", "a.Tga", "Ship.fbx", "Ship.OBJ", "Crate.prefab.json", "Brick.material"})
	{
		CAPTURE(Name);
		CHECK(FThumbnails::HasPicture(Name));
	}
	for (const char* Name : {"", "png", "Level.scene.json", "Project.json", "Notes.txt", "Jump.wav", "A.png.txt"})
	{
		CAPTURE(Name);
		CHECK_FALSE(FThumbnails::HasPicture(Name));
	}
}

TEST_CASE("The picture of an image has its colours, with nothing beside one that is not square")
{
	for (const nvrhi::Format Format : {nvrhi::Format::RGBA8_UNORM, nvrhi::Format::SBGRA8_UNORM})
	{
		REQUIRE_THUMBNAIL_FIXTURE(Fixture, Format);
		Fixture.WriteImage("Wide.png", FImageData::CreateSolid(300, 100, FColor8{200, 100, 50, 255}));
		CHECK(Fixture.Get("Wide.png") == nullptr);
		nvrhi::ITexture* const Picture = Fixture.WaitFor("Wide.png");
		CHECK(PixelNear(Fixture.ReadPixel(Picture, 64, 64), 200, 100, 50, 1));
		CHECK(Fixture.ReadPixel(Picture, 64, 64).A == 255);
		CHECK(Fixture.ReadPixel(Picture, 64, 10).A == 0);
		CHECK(Fixture.Device->GetErrorCount() == 0);
	}
}

TEST_CASE("Models and prefabs are drawn as they look in a scene, in the middle of their picture")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	Fixture.Write("Crate.prefab.json", CrateDocument);
	// 200 m away from its origin.
	Fixture.Write("Wall.obj", "v 199 0 0\nv 201 0 0\nv 201 2 0\nv 199 2 0\nf 1 2 3 4\n");
	nvrhi::ITexture* const Crate = Fixture.WaitFor("Crate.prefab.json");
	const FPixel Red = Fixture.ReadPixel(Crate, 64, 64);
	CHECK(Red.R > 100);
	CHECK(Red.G < Red.R / 2);
	CHECK(IsDark(Fixture.ReadPixel(Crate, 2, 2)));
	CHECK(IsDark(Fixture.ReadPixel(Crate, 125, 125)));

	nvrhi::ITexture* const Wall = Fixture.WaitFor("Wall.obj");
	CHECK_FALSE(IsDark(Fixture.ReadPixel(Wall, 64, 64)));
	CHECK_FALSE(IsDark(Fixture.ReadPixel(Wall, 64, 25)));
	CHECK(IsDark(Fixture.ReadPixel(Wall, 2, 64)));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Materials are on a ball, with their textures, and on what has them")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	Fixture.WriteImage("Green.png", FImageData::CreateSolid(8, 8, FColor8{0, 255, 0, 255}));
	Fixture.Write("Glow.material", R"({ "Format": "PolygonPounderMaterial", "Version": 1, "Shading": "Unlit",
		"Material": { "Inputs": { "EmissiveColor": "1.RGB" } },
		"Nodes": [ { "Id": 1, "Type": "TextureSample", "Texture": "Green.png" } ] })");
	Fixture.Write("Sign.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Sign", "Components": {
			"MeshRenderer": { "Mesh": "builtin:Cube", "Material": "Glow.material" } } } ] })");
	nvrhi::ITexture* const Ball = Fixture.WaitFor("Glow.material");
	FPixel Pixel = Fixture.ReadPixel(Ball, 64, 64);
	CHECK(Pixel.G > 150);
	CHECK(Pixel.R < Pixel.G / 2);
	CHECK(Fixture.ReadPixel(Ball, 64, 30).G > 150);
	CHECK(IsDark(Fixture.ReadPixel(Ball, 12, 12)));
	Pixel = Fixture.ReadPixel(Fixture.WaitFor("Sign.prefab.json"), 64, 64);
	CHECK(Pixel.G > 150);
	CHECK(Pixel.R < Pixel.G / 2);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Effects have a picture of their particles, and user interfaces one of the screen")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	// One that waits for the game to play it.
	Fixture.Write("Fire.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Fire", "Components": { "ParticleSystem": { "Playing": false, "SpawnRate": 200,
			"Lifetime": [2, 2], "Speed": [0, 0], "Shape": "Point", "Size": [1, 1], "EndColor": [1, 1, 1, 1] } } } ] })");
	Fixture.Write("Menu.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Panel", "Components": { "Widget": { "AnchorMin": [0, 0], "AnchorMax": [1, 0.5],
			"Position": [0, 0], "Size": [0, 0], "Alignment": [0, 0] }, "Image": { "Color": [0, 1, 0, 1] } } } ] })");
	CHECK(Fixture.ReadPixel(Fixture.WaitFor("Fire.prefab.json"), 64, 64).G > 150);
	nvrhi::ITexture* const Menu = Fixture.WaitFor("Menu.prefab.json");
	CHECK(PixelNear(Fixture.ReadPixel(Menu, 64, 32), 0, 255, 0));
	CHECK(IsDark(Fixture.ReadPixel(Menu, 64, 96)));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Files that cannot be read, or have nothing to be seen, have no picture")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	Fixture.Write("Broken.png", "This is no image");
	Fixture.Write("Broken.prefab.json", "{");
	Fixture.Write("Broken.obj", "f 1 2 3");
	Fixture.Write("Rules.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2,
		"Entities": [ { "Id": 0, "Name": "Rules", "Components": { "Transform": {} } } ] })");
	Fixture.Write("Notes.txt", "Nothing");
	Fixture.WriteImage("Good.png", FImageData::CreateSolid(2, 2, FColor8{255, 255, 255, 255}));
	const char* const Names[] = {"Broken.png", "Broken.prefab.json", "Broken.obj", "Rules.prefab.json", "Notes.txt"};
	const FScopedLogCapture Capture;
	for (const char* Name : Names)
	{
		CHECK(Fixture.Get(Name) == nullptr);
	}
	// Four files at a time: the last one is not read before one of the others is done with.
	CHECK(Fixture.WaitFor("Good.png") != nullptr);
	for (int32 Index = 0; Index < 50; ++Index)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		Fixture.Update();
		for (const char* Name : Names)
		{
			CAPTURE(Name);
			CHECK(Fixture.Get(Name) == nullptr);
		}
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A picture is made again when its file has changed, and the old one is shown until then")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	Fixture.WriteImage("Color.png", FImageData::CreateSolid(4, 4, FColor8{255, 0, 0, 255}));
	nvrhi::ITexture* const Red = Fixture.WaitFor("Color.png");
	CHECK(PixelNear(Fixture.ReadPixel(Red, 64, 64), 255, 0, 0));
	Fixture.Update();
	CHECK(Fixture.Get("Color.png") == Red);

	Fixture.WriteImage("Color.png", FImageData::CreateSolid(4, 4, FColor8{0, 0, 255, 255}));
	Fixture.Touch("Color.png", 5);
	CHECK(Fixture.Get("Color.png") == Red);
	nvrhi::ITexture* const Blue = Fixture.WaitFor("Color.png", Red);
	CHECK(PixelNear(Fixture.ReadPixel(Blue, 64, 64), 0, 0, 255));
}

TEST_CASE("One model or prefab is drawn at a time, and only when that may hold up the frame")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	const char* const Names[] = {"A.prefab.json", "B.prefab.json", "C.prefab.json"};
	const auto CountPictures = [&Fixture, &Names]
	{
		return std::count_if(
			std::begin(Names), std::end(Names), [&Fixture](const char* Name) { return Fixture.Get(Name) != nullptr; });
	};
	for (const char* Name : Names)
	{
		Fixture.Write(Name, CrateDocument);
	}
	// Long enough for them to be read.
	for (int32 Index = 0; Index < 100; ++Index)
	{
		CHECK(CountPictures() == 0);
		Fixture.Update(false);
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	const auto End = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	std::ptrdiff_t NumBefore = 0;
	while (NumBefore < 3 && std::chrono::steady_clock::now() < End)
	{
		Fixture.Update();
		const std::ptrdiff_t Num = CountPictures();
		CHECK(Num <= NumBefore + 1);
		NumBefore = Num;
	}
	CHECK(NumBefore == 3);
}

TEST_CASE("Only files that are still asked for are read, a few at a time")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	std::vector<std::string> Names;
	for (size_t Index = 0; Index < FThumbnails::MaxReads + 2; ++Index)
	{
		Names.push_back("Image" + std::to_string(Index) + ".png");
		Fixture.WriteImage(Names.back().c_str(), FImageData::CreateSolid(1, 1, FColor8{255, 255, 255, 255}));
	}
	for (const std::string& Name : Names)
	{
		Fixture.Get(Name.c_str());
	}
	// Then their folder is closed.
	Fixture.Update();
	CHECK(Fixture.WaitFor(Names[FThumbnails::MaxReads - 1].c_str()) != nullptr);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		Fixture.Update();
	}
	CHECK(Fixture.Get(Names[0].c_str()) != nullptr);
	CHECK(Fixture.Get(Names[FThumbnails::MaxReads].c_str()) == nullptr);
	CHECK(Fixture.Get(Names[FThumbnails::MaxReads + 1].c_str()) == nullptr);
	// Opened again.
	CHECK(Fixture.WaitFor(Names.back().c_str()) != nullptr);
}

TEST_CASE("What is logged while a picture is made can be told from other messages")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	Fixture.Write("Crate.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Crate", "Components": { "MeshRenderer": {
			"Mesh": "builtin:Cube", "Texture": "Missing.png" } } } ] })");
	int32 NumWhileWorking = 0;
	int32 NumOthers = 0;
	// Called by one thread at a time.
	FLog::SetSink([&](ELogVerbosity, const char*, const std::string&)
				  { ++(FThumbnails::IsWorking() ? NumWhileWorking : NumOthers); });
	CHECK(Fixture.WaitFor("Crate.prefab.json") != nullptr);
	CHECK_FALSE(FThumbnails::IsWorking());
	PP_LOG(Test, Log, "Another message");
	FLog::SetSink(nullptr);
	CHECK(NumWhileWorking > 0);
	CHECK(NumOthers == 1);
}

TEST_CASE("Large textures and animated models are in pictures too")
{
	REQUIRE_THUMBNAIL_FIXTURE(Fixture);
	Fixture.WriteImage("Large.png", FImageData::CreateSolid(2048, 1024, FColor8{20, 200, 20, 255}));
	Fixture.Write("Board.prefab.json", R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
		{ "Id": 0, "Name": "Board", "Components": { "MeshRenderer": {
			"Mesh": "builtin:Cube", "Texture": "Large.png" } } } ] })");
	const FPixel Green = Fixture.ReadPixel(Fixture.WaitFor("Board.prefab.json"), 64, 64);
	CHECK(Green.G > 80);
	CHECK(Green.R < Green.G / 2);

	Fixture.Write("Pole.fbx", MakePoleFbx());
	// It stands upright, with a flag at the top right.
	nvrhi::ITexture* const Model = Fixture.WaitFor("Pole.fbx");
	CHECK_FALSE(IsDark(Fixture.ReadPixel(Model, 55, 90)));
	CHECK_FALSE(IsDark(Fixture.ReadPixel(Model, 75, 22)));
	CHECK(IsDark(Fixture.ReadPixel(Model, 75, 90)));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
