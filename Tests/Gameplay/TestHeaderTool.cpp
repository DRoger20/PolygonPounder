#include "HeaderTool/CodeGenerator.h"
#include "HeaderTool/HeaderParser.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
/** A header with one class, whose body starts at line 9. */
std::string MakeHeader(const std::string& Body)
{
	return "#pragma once\n\n#include \"Gameplay/Actor.h\"\n\n#include \"Door.generated.h\"\n\nUCLASS()\n"
		   "class ADoor : public AActor\n{\n\tGENERATED_BODY()\n" +
		   Body + "};\n";
}

/** The only problem of a header, or what else it has. */
std::string GetError(const std::string& Text, int32* OutLine = nullptr)
{
	const FParsedHeader Header = ParseHeader(Text, "Door.h");
	if (Header.Errors.size() != 1)
	{
		std::string All = std::to_string(Header.Errors.size()) + " errors:";
		for (const FHeaderError& Error : Header.Errors)
		{
			All += " " + Error.Message + ";";
		}
		return All;
	}
	if (OutLine != nullptr)
	{
		*OutLine = Header.Errors.front().Line;
	}
	return Header.Errors.front().Message;
}

bool Contains(std::string_view Text, std::string_view Part)
{
	return Text.find(Part) != std::string_view::npos;
}

std::string ReadText(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
}

/** A module's sources and generated files in a temporary folder. */
struct FToolFixture
{
	std::filesystem::path Root = std::filesystem::temp_directory_path() / "PolygonPounderHeaderToolTest";
	FHeaderToolOptions Options;

	FToolFixture()
	{
		std::filesystem::remove_all(Root);
		Options.ModuleName = "Game";
		Options.SourceDir = Root / "Source";
		Options.OutputDir = Root / "Generated";
		Options.bGameModule = true;
		std::filesystem::create_directories(Options.SourceDir);
	}
	~FToolFixture()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}
	FToolFixture(const FToolFixture&) = delete;
	FToolFixture& operator=(const FToolFixture&) = delete;

	void Write(const std::string& Path, const std::string& Text) const
	{
		const std::filesystem::path File = Options.SourceDir / Path;
		std::filesystem::create_directories(File.parent_path());
		std::ofstream(File, std::ios::binary) << Text;
	}

	std::string Read(const char* Name) const { return ReadText(Options.OutputDir / Name); }

	bool Has(const char* Name) const { return std::filesystem::exists(Options.OutputDir / Name); }
};
} // namespace

TEST_CASE("The header tool reads classes, their properties and their comments")
{
	const FParsedHeader Header = ParseHeader(R"(#pragma once

#include "Gameplay/Actor.h"

#include "Doors/Door.generated.h"

class AOther;
enum class EState { Open, Closed };

/**
 * Opens when something
 * comes near.
 *
 * Not part of the description.
 */
UCLASS(Blueprintable, meta = (DisplayName = "The Door"))
class GAME_API ADoor final : public AActor, public IListener
{
	GENERATED_BODY()

public:
	ADoor() : Angle(90.0f) { Open = { 1 }; }

	// How far it opens,
	// in degrees.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Door", meta = (ClampMin = "0", ClampMax = "180"))
	float Angle = 90.0f;

	/** Whether it is open. */ UPROPERTY(VisibleAnywhere) bool bOpen{false};

	// Far away, so about something else.

	UPROPERTY()
	TObjectPtr<AOther> Neighbour = nullptr;

	UPROPERTY(EditDefaultsOnly)
	TSubclassOf<class AOther> Spawned;

	UPROPERTY(EditInstanceOnly)
	const AOther* Watched = Find("UPROPERTY() int Text; }", '}', 1'000);

	// UPROPERTY() in a comment is none, and neither is one in a string.
	const char* Text = R"x(UPROPERTY() int32 Raw; " )x";

	UFUNCTION(BlueprintCallable)
	void Toggle();

	struct FInner { int32 Value; };
	bool brave = false;
};

UCLASS(Abstract)
class UBase : public UActorComponent
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere)
	bool brave = false;
};
)",
											 "Door.h");
	for (const FHeaderError& Error : Header.Errors)
	{
		FAIL_CHECK(Error.Line << ": " << Error.Message);
	}
	REQUIRE(Header.Classes.size() == 2);
	const FParsedClass& Door = Header.Classes[0];
	CHECK(Door.CppName == "ADoor");
	CHECK(Door.Name == "Door");
	CHECK(Door.BaseName == "AActor");
	CHECK(Door.Description == "Opens when something comes near.");
	CHECK(Door.Line == 17);
	CHECK(Door.BodyLine == 19);
	CHECK_FALSE(Door.bAbstract);
	REQUIRE(Door.Properties.size() == 5);

	CHECK(Door.Properties[0].Member == "Angle");
	CHECK(Door.Properties[0].Name == "Angle");
	CHECK(Door.Properties[0].Description == "How far it opens, in degrees.");
	CHECK(Door.Properties[0].Line == 27);
	CHECK(Door.Properties[0].bEditable);
	CHECK(Door.Properties[0].bVisible);

	CHECK(Door.Properties[1].Member == "bOpen");
	CHECK(Door.Properties[1].Name == "Open");
	CHECK(Door.Properties[1].Description == "Whether it is open.");
	CHECK_FALSE(Door.Properties[1].bEditable);
	CHECK(Door.Properties[1].bVisible);

	CHECK(Door.Properties[2].Member == "Neighbour");
	CHECK(Door.Properties[2].Description.empty());
	CHECK_FALSE(Door.Properties[2].bVisible);
	CHECK(Door.Properties[3].Member == "Spawned");
	CHECK(Door.Properties[3].bEditable);
	CHECK(Door.Properties[4].Member == "Watched");

	const FParsedClass& Base = Header.Classes[1];
	CHECK(Base.CppName == "UBase");
	CHECK(Base.BaseName == "UActorComponent");
	CHECK(Base.bAbstract);
	REQUIRE(Base.Properties.size() == 1);
	// Only a b before a capital letter marks a bool.
	CHECK(Base.Properties[0].Name == "brave");
}

TEST_CASE("The header tool reads whether a class is placeable, and refuses both at once")
{
	const FParsedHeader Header = ParseHeader(R"(#include "Manager.generated.h"
UCLASS(NotPlaceable)
class AManager : public AActor
{
	GENERATED_BODY()
};

UCLASS(Placeable, Blueprintable)
class AShown : public AManager
{
	GENERATED_BODY()
};

UCLASS()
class AOther : public AManager
{
	GENERATED_BODY()
};
)",
											 "Manager.h");
	CHECK(Header.Errors.empty());
	REQUIRE(Header.Classes.size() == 3);
	CHECK(Header.Classes[0].bNotPlaceable);
	CHECK_FALSE(Header.Classes[0].bPlaceable);
	CHECK(Header.Classes[1].bPlaceable);
	CHECK_FALSE(Header.Classes[1].bNotPlaceable);
	CHECK_FALSE(Header.Classes[2].bPlaceable);
	CHECK_FALSE(Header.Classes[2].bNotPlaceable);

	const FParsedHeader Both = ParseHeader(R"(#include "Both.generated.h"
UCLASS(Placeable, NotPlaceable)
class ABoth : public AActor
{
	GENERATED_BODY()
};
)",
										   "Both.h");
	REQUIRE(Both.Errors.size() == 1);
	CHECK(Both.Errors[0].Line == 2);
	CHECK(Both.Errors[0].Message == "a class cannot be both Placeable and NotPlaceable");
}

TEST_CASE("The header tool leaves headers without classes alone")
{
	const FParsedHeader Header = ParseHeader("#pragma once\nstruct FData { int32 Value = 0; };\n", "Data.h");
	CHECK(Header.Classes.empty());
	CHECK(Header.Errors.empty());
	CHECK(ParseHeader("", "Empty.h").Errors.empty());
	// Texts that end too early end the reading, not the tool.
	for (const char* Text : {"UCLASS", "UCLASS(", "UCLASS()", "UCLASS() class", "/* no end", "\"no end", "R\"(no end"})
	{
		CAPTURE(Text);
		ParseHeader(Text, "Broken.h");
	}
}

TEST_CASE("The header tool says what is wrong with a property, and where")
{
	int32 Line = 0;
	CHECK(Contains(GetError(MakeHeader("\n\tUPROPERTY(EditAnywere)\n\tfloat A;\n"), &Line),
				   "no specifier called EditAnywere"));
	CHECK(Line == 12);
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n\tvoid Open();\n")), "marks a function"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n\tfloat A[3];\n")), "marks an array"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n\tuint32 A : 1;\n")), "marks a bit field"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n\tfloat A, B;\n")), "marks several members"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n\tstatic float A;\n")), "marks a static member"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n")), "must be directly before a data member"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY\n\tfloat A;\n")), "needs brackets: UPROPERTY()"));
	CHECK(Contains(GetError(MakeHeader("\tUPROPERTY()\n\tbool bA;\n\tUPROPERTY()\n\tint32 A;\n"), &Line),
				   "two properties called A"));
	CHECK(Line == 14);
	// One with a comma inside its template arguments is a single member.
	CHECK(GetError(MakeHeader("\tUPROPERTY()\n\tTMap<int32, float> A;\n")) == "0 errors:");
}

TEST_CASE("The header tool says what is wrong with a class, and where")
{
	const std::string Include = "#include \"Door.generated.h\"\n";
	int32 Line = 0;
	CHECK(Contains(GetError(Include + "UCLASS(Abstrct)\nclass ADoor : public AActor\n{\n\tGENERATED_BODY()\n};\n"),
				   "UCLASS has no specifier called Abstrct"));
	CHECK(Contains(GetError(Include + "UCLASS()\nclass ADoor : public AActor\n{\n};\n", &Line),
				   "ADoor needs GENERATED_BODY()"));
	CHECK(Line == 3);
	CHECK(Contains(GetError(MakeHeader("\tGENERATED_BODY()\n")), "GENERATED_BODY() twice"));
	CHECK(Contains(GetError(Include + "UCLASS()\nclass Door : public AActor\n{\n\tGENERATED_BODY()\n};\n"),
				   "the class Door must be called ADoor"));
	CHECK(Contains(GetError(Include + "UCLASS()\nclass UDoor : public AActor\n{\n\tGENERATED_BODY()\n};\n"),
				   "the class UDoor must be called ADoor"));
	CHECK(Contains(GetError(Include + "UCLASS()\nclass AHealth : public UActorComponent\n{\n\tGENERATED_BODY()\n};\n"),
				   "the class AHealth must be called UHealth"));
	CHECK(
		Contains(GetError(Include + "UCLASS()\nclass UDoor\n{\n\tGENERATED_BODY()\n};\n"), "must derive from AActor"));
	CHECK(Contains(GetError(Include + "UCLASS()\nclass UDoor : UActorComponent\n{\n\tGENERATED_BODY()\n};\n"),
				   "must derive from AActor"));
	CHECK(Contains(GetError(Include + "UCLASS()\nint32 Door = 0;\n"), "must be directly before a class"));
	CHECK(Contains(GetError(Include + "UCLASS()\nclass ADoor;\n"), "marks the declaration of ADoor"));
	CHECK(Contains(GetError(Include + "namespace Game\n{\nUCLASS()\nclass ADoor : public AActor\n{\n"
									  "\tGENERATED_BODY()\n};\n}\n"),
				   "cannot be in a namespace"));
	CHECK(Contains(GetError("class FPlain\n{\n\tUPROPERTY()\n\tint32 A;\n};\n", &Line),
				   "only for classes marked UCLASS"));
	CHECK(Line == 3);
}

TEST_CASE("The header tool reads the functions that Blueprints have to do with")
{
	const FParsedHeader Header = ParseHeader(MakeHeader(R"(
	/** Opens it. */
	UFUNCTION(BlueprintCallable, Category = "Door")
	virtual bool Open(float Degrees = 90.0f, bool bLoud = true, const FVector& Push = FVector(0.0f, 0.0f, -1.0f)) { return true; }
	UFUNCTION(BlueprintPure)
	[[nodiscard]] const TArray<FString>& GetNames(const AActor* Other) const override;
	UFUNCTION(BlueprintImplementableEvent)
	void OnOpened(AActor* By);
	UFUNCTION()
	void Close();
	void Lock();
)"),
											 "Door.h");
	REQUIRE(Header.Errors.empty());
	const std::vector<FParsedFunction>& Functions = Header.Classes.front().Functions;
	REQUIRE(Functions.size() == 3);
	const FParsedFunction& Open = Functions[0];
	CHECK(Open.Name == "Open");
	CHECK(Open.Description == "Opens it.");
	CHECK(Open.ResultType == "bool");
	CHECK(Open.Line == 14);
	CHECK(Open.bCallable);
	CHECK_FALSE(Open.bPure);
	CHECK_FALSE(Open.bEvent);
	REQUIRE(Open.Parameters.size() == 3);
	CHECK(Open.Parameters[0].Type == "float");
	CHECK(Open.Parameters[0].Default == "90.0f");
	CHECK(Open.Parameters[1].Name == "Loud");
	CHECK(Open.Parameters[1].CppName == "bLoud");
	CHECK(Open.Parameters[1].Default == "true");
	CHECK(Open.Parameters[2].Type == "const FVector&");
	CHECK(Open.Parameters[2].Default == "FVector(0.0f,0.0f,-1.0f)");
	const FParsedFunction& GetNames = Functions[1];
	CHECK(GetNames.Name == "GetNames");
	CHECK(GetNames.ResultType == "const TArray<FString>&");
	CHECK(GetNames.bPure);
	CHECK(GetNames.bConst);
	REQUIRE(GetNames.Parameters.size() == 1);
	CHECK(GetNames.Parameters[0].Type == "const AActor*");
	CHECK(Functions[2].bEvent);
	CHECK_FALSE(Functions[2].bCallable);
}

TEST_CASE("The header tool says what is wrong with a function, and where")
{
	const auto Check = [](const char* Function, const char* Expected)
	{
		int32 Line = 0;
		const std::string Error = GetError(MakeHeader(std::string("\t") + Function + "\n"), &Line);
		INFO(Function);
		INFO(Error);
		CHECK(Contains(Error, Expected));
		CHECK(Line == 11);
	};
	Check("UFUNCTION(Server) void Open();", "UFUNCTION has no specifier called Server");
	Check("UFUNCTION(BlueprintCallable) float Width = 1.0f;", "must be directly before a function");
	Check("UFUNCTION(BlueprintCallable) static void Open();", "marks a static function");
	Check("UFUNCTION(BlueprintCallable) void Open(float);", "a parameter without a name");
	Check("UFUNCTION(BlueprintCallable) void Open(float A = Pi);", "parameter A is Pi by default");
	Check("UFUNCTION(BlueprintImplementableEvent) bool OnOpened();", "an event that returns something");
	Check("UFUNCTION(BlueprintImplementableEvent) void OnOpened() {}", "an event with a body");
	Check("UFUNCTION(BlueprintPure) int32 A(); UFUNCTION(BlueprintPure) int32 A(int32 B);",
		  "a second function called A");
	CHECK(Contains(GetError("#pragma once\nstruct FPlain\n{\n\tUFUNCTION()\n\tvoid Open();\n};\n"),
				   "UFUNCTION is only for classes marked UCLASS()"));
}

TEST_CASE("A class needs its generated header, included last")
{
	const std::string Class = "UCLASS()\nclass ADoor : public AActor\n{\n\tGENERATED_BODY()\n};\n";
	CHECK(Contains(GetError("#include \"Gameplay/Actor.h\"\n" + Class), "must include \"Door.generated.h\""));
	CHECK(Contains(GetError("#include \"Window.generated.h\"\n" + Class), "must include \"Door.generated.h\""));
	int32 Line = 0;
	CHECK(Contains(GetError("#include \"Door.generated.h\"\n#include \"Gameplay/Actor.h\"\n" + Class, &Line),
				   "must be the last include"));
	CHECK(Line == 1);
	CHECK(GetError("#include \"Gameplay/Actor.h\"\n#  include <Door.generated.h>\n" + Class) == "0 errors:");
}

TEST_CASE("The header tool writes the code of a module")
{
	const FToolFixture Fixture;
	Fixture.Write("Door.h",
				  MakeHeader("\n\t/** Says \"hello\\\" */\n\tUPROPERTY(EditAnywhere)\n\tfloat Angle;\n"
							 "\tUPROPERTY(Transient)\n\tTArray<int32> Steps;\n"));
	Fixture.Write("Data/Types.h", "#pragma once\nstruct FData {};\n");
	CHECK(RunHeaderTool(Fixture.Options).empty());

	const std::string Header = Fixture.Read("Door.generated.h");
	CHECK(Contains(Header, "#define PP_CURRENT_FILE Door_h"));
	CHECK(Contains(Header, "#define Door_h_10_GENERATED_BODY"));
	CHECK(Contains(Header, "using Super = AActor;"));
	CHECK(Contains(Header, "using ThisClass = ADoor;"));
	CHECK(Contains(Header, "friend struct TGeneratedClass<ADoor>;"));
	// Headers without classes get a file too, which build systems can count on.
	CHECK(Contains(Fixture.Read("Types.generated.h"), "#define PP_CURRENT_FILE Data_Types_h"));

	const std::string Code = Fixture.Read("Game.gen.cpp");
	CHECK(Contains(Code, "#include \"Door.h\""));
	CHECK_FALSE(Contains(Code, "Types.h"));
	CHECK(Contains(Code,
				   "MakeClassProperty<&ADoor::Angle>(\"Angle\", \"Says \\\"hello\\\\\\\"\", "
				   "EClassPropertyFlags::Edit | EClassPropertyFlags::Visible)"));
	CHECK(Contains(Code, "PP_CHECK_PROPERTY_TYPE(ADoor, Angle, true);"));
	CHECK(Contains(Code, "PP_CHECK_PROPERTY_TYPE(ADoor, Steps, false);"));
	CHECK(Contains(Code,
				   "MakeClassProperty<&ADoor::Steps>(\"Steps\", \"\", "
				   "EClassPropertyFlags::None | EClassPropertyFlags::Transient)"));
	// Errors in a class point to its header.
	CHECK(Contains(Code, "#line 14 \""));
	CHECK(Contains(Code, "/Source/Door.h\""));
	CHECK(Contains(Code, "GetCreateFunction<ADoor, false>(), false, EClassPlacement::Inherit"));
	CHECK(Contains(Code, "OutClasses.push_back(ADoor::StaticClass());"));
	CHECK(Contains(Code, "PP_IMPLEMENT_GAME_MODULE(GetGameClasses)"));
}

TEST_CASE("The header tool writes only what changes, and removes what is left over")
{
	const FToolFixture Fixture;
	Fixture.Write("Door.h", MakeHeader(""));
	Fixture.Write("Old.h", "#pragma once\n");
	CHECK(RunHeaderTool(Fixture.Options).empty());
	CHECK(Fixture.Has("Old.generated.h"));

	const std::filesystem::path Generated = Fixture.Options.OutputDir / "Door.generated.h";
	const auto Before = std::filesystem::last_write_time(Generated) - std::chrono::hours(1);
	std::filesystem::last_write_time(Generated, Before);
	std::filesystem::remove(Fixture.Options.SourceDir / "Old.h");
	CHECK(RunHeaderTool(Fixture.Options).empty());
	CHECK(std::filesystem::last_write_time(Generated) == Before);
	CHECK_FALSE(Fixture.Has("Old.generated.h"));

	Fixture.Write("Door.h", MakeHeader("\n"));
	Fixture.Write("Door.h", "\n" + MakeHeader(""));
	CHECK(RunHeaderTool(Fixture.Options).empty());
	CHECK(std::filesystem::last_write_time(Generated) != Before);
}

TEST_CASE("The header tool changes nothing when a header has errors, and reports them as compilers do")
{
	const FToolFixture Fixture;
	Fixture.Write("Door.h", MakeHeader("\tUPROPERTY(Wrong)\n\tfloat A;\n"));
	const std::vector<std::string> Errors = RunHeaderTool(Fixture.Options);
	REQUIRE(Errors.size() == 1);
	CHECK(Contains(Errors.front(), "/Source/Door.h(11): error: UPROPERTY has no specifier called Wrong"));
	CHECK_FALSE(Fixture.Has("Game.gen.cpp"));
}

TEST_CASE("Classes and headers of a module need names of their own")
{
	const FToolFixture Fixture;
	Fixture.Write("A/Door.h", MakeHeader(""));
	Fixture.Write("B/Door.h", MakeHeader(""));
	const std::vector<std::string> Errors = RunHeaderTool(Fixture.Options);
	REQUIRE(Errors.size() == 2);
	CHECK(Contains(Errors[0], "/B/Door.h(1): error: "));
	CHECK(Contains(Errors[0], "has the same file name"));
	CHECK(Contains(Errors[1], "/B/Door.h(8): error: "));
	CHECK(Contains(Errors[1], "has a class called Door too"));
}

TEST_CASE("The header tool needs a folder to read")
{
	FToolFixture Fixture;
	Fixture.Options.SourceDir = Fixture.Root / "Missing";
	const std::vector<std::string> Errors = RunHeaderTool(Fixture.Options);
	REQUIRE(Errors.size() == 1);
	CHECK(Contains(Errors.front(), "the folder cannot be read"));
}
