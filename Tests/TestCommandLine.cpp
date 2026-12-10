#include "Core/CommandLine.h"
#include "Core/PathUtf8.h"

#include <doctest/doctest.h>

TEST_CASE("Sizes are read as WIDTHxHEIGHT")
{
	uint32 Width = 7;
	uint32 Height = 9;
	CHECK(ParseSize("1280x720", Width, Height));
	CHECK(Width == 1280);
	CHECK(Height == 720);
	CHECK(ParseSize("1x1", Width, Height));
	CHECK(Width == 1);

	// Anything else leaves the outputs as they were.
	for (const char* Bad : {"",
							"x",
							"1280",
							"1280x",
							"x720",
							"0x720",
							"1280x0",
							"-1x720",
							"12a0x720",
							"1280x720x2",
							"1280 x 720",
							"99999999999x1"})
	{
		CAPTURE(Bad);
		CHECK_FALSE(ParseSize(Bad, Width, Height));
		CHECK(Width == 1);
		CHECK(Height == 1);
	}
}

TEST_CASE("Paths become UTF-8 text with forward slashes, and back")
{
	const std::filesystem::path Path = PathFromUtf8("Scenes/Caf\xC3\xA9/M\xC3\xBC"
													"de.scene.json");
	CHECK(Path.filename().u8string() == u8"Müde.scene.json");
	CHECK(PathToUtf8(Path) == "Scenes/Caf\xC3\xA9/M\xC3\xBC"
							  "de.scene.json");
	CHECK(PathToUtf8(std::filesystem::path("A") / "B" / "C.txt") == "A/B/C.txt");
	CHECK(PathToUtf8(std::filesystem::path()).empty());
	CHECK(PathFromUtf8("").empty());
}
