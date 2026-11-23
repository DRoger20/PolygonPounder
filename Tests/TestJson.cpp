#include <doctest/doctest.h>

#include "Core/CoreTypes.h"
#include "Core/Json.h"

#include <filesystem>
#include <limits>
#include <string>

TEST_CASE("JSON parses every value type and keeps object keys in insertion order")
{
	const std::optional<FJson> Parsed =
		ParseJson(R"({"Zebra": 1, "Apple": -2, "Mid": 2.5, "Big": 18446744073709551615, "Text": "hi é",
		             "Yes": true, "No": false, "Nothing": null, "List": [1, [2, 3], {}]})");
	REQUIRE(Parsed.has_value());
	const FJson& Json = *Parsed;
	REQUIRE(Json.is_object());

	std::vector<std::string> Keys;
	for (const auto& [Key, Value] : Json.items())
	{
		Keys.push_back(Key);
	}
	CHECK(Keys == std::vector<std::string>{"Zebra", "Apple", "Mid", "Big", "Text", "Yes", "No", "Nothing", "List"});

	CHECK(Json["Zebra"].is_number_unsigned());
	CHECK(Json["Apple"].get<int64>() == -2);
	CHECK(Json["Mid"].is_number_float());
	CHECK(Json["Mid"].get<float>() == 2.5f);
	CHECK(Json["Big"].get<uint64>() == std::numeric_limits<uint64>::max());
	CHECK(Json["Text"].get<std::string>() == "hi \xc3\xa9");
	CHECK(Json["Yes"].get<bool>());
	CHECK_FALSE(Json["No"].get<bool>());
	CHECK(Json["Nothing"].is_null());
	REQUIRE(Json["List"].size() == 3);
	CHECK(Json["List"][1][1].get<int32>() == 3);
	CHECK(Json["List"][2].is_object());
}

TEST_CASE("JSON prints floats in their shortest form and reads them back exactly")
{
	CHECK(WriteJson(FJson(0.1f), false) == "0.1");
	CHECK(WriteJson(FJson(1.5f), false) == "1.5");
	CHECK(WriteJson(FJson(-3.0f), false) == "-3.0");

	const float Values[] = {0.1f, 1.0f / 3.0f, 3.14159274f, 1e-7f, 123456.789f, -0.0f, 3.4e38f, 1.17549435e-38f};
	for (float Value : Values)
	{
		const std::optional<FJson> Back = ParseJson(WriteJson(FJson(Value), false));
		REQUIRE(Back.has_value());
		CHECK(Back->get<float>() == Value);
	}
}

TEST_CASE("JSON writes pretty text with tabs or compact text on one line")
{
	FJson Json = FJson::object();
	Json["A"] = 1;
	Json["B"] = FJson::array({true, nullptr});
	CHECK(WriteJson(Json, false) == R"({"A":1,"B":[true,null]})");
	CHECK(WriteJson(Json) == "{\n\t\"A\": 1,\n\t\"B\": [\n\t\ttrue,\n\t\tnull\n\t]\n}");
}

TEST_CASE("JSON accepts comments and lets the last duplicate key win")
{
	const std::optional<FJson> Parsed = ParseJson("// leading\n{ /* inline */ \"A\": 1, \"A\": 2 }\n");
	REQUIRE(Parsed.has_value());
	CHECK(Parsed->size() == 1);
	CHECK((*Parsed)["A"].get<int32>() == 2);
}

TEST_CASE("JSON parse errors are reported with their line and column instead of throwing")
{
	std::string Error;
	CHECK_FALSE(ParseJson("{\n\t\"A\": 1,\n\t\"B\": }", &Error).has_value());
	CHECK(Error.find("line 3") != std::string::npos);
	CHECK(Error.find("[json.exception") == std::string::npos);

	CHECK_FALSE(ParseJson("", &Error).has_value());
	CHECK_FALSE(Error.empty());
	CHECK_FALSE(ParseJson("{} trailing", &Error).has_value());
	CHECK_FALSE(ParseJson("[1, 2", &Error).has_value());
	CHECK_FALSE(ParseJson("{\"A\" 1}", &Error).has_value());
	CHECK_FALSE(ParseJson("\"unterminated", &Error).has_value());
	CHECK_FALSE(ParseJson("tru", &Error).has_value());

	CHECK_FALSE(ParseJson("[1e999]", &Error).has_value());
	CHECK(Error.find("overflow") != std::string::npos);

	// The error output is optional.
	CHECK_FALSE(ParseJson("nope").has_value());
}

TEST_CASE("JSON handles deeply nested documents without recursion limits")
{
	constexpr int32 Depth = 10000;
	const std::string Text = std::string(Depth, '[') + std::string(Depth, ']');
	const std::optional<FJson> Parsed = ParseJson(Text);
	REQUIRE(Parsed.has_value());
	CHECK(Parsed->is_array());
}

TEST_CASE("JSON writing replaces invalid UTF-8 instead of failing")
{
	const std::string Text = WriteJson(FJson(std::string("bad \xff byte")), false);
	CHECK(Text.find("bad ") != std::string::npos);
	CHECK(ParseJson(Text).has_value());
}

TEST_CASE("JSON files round trip and report missing files")
{
	const std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_test_document.json";
	FJson Json = FJson::object();
	Json["Name"] = "Crate";
	Json["Mass"] = 2.5f;
	REQUIRE(SaveJsonFile(Path, Json));

	std::string Error;
	const std::optional<FJson> Loaded = LoadJsonFile(Path, &Error);
	std::filesystem::remove(Path);
	REQUIRE(Loaded.has_value());
	CHECK(*Loaded == Json);

	CHECK_FALSE(LoadJsonFile(Path, &Error).has_value());
	CHECK(Error == "cannot open file");
	CHECK_FALSE(SaveJsonFile(std::filesystem::temp_directory_path() / "pp_missing_dir" / "x.json", Json));
}
