#include "HeaderTool/CodeGenerator.h"

#include "Core/PathUtf8.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <system_error>

namespace
{
constexpr const char* GeneratedNotice = "// Written by PolygonPounderHeaderTool: changes are lost at the next build.\n";

/** A path as part of a macro's name: "Doors/Door.h" is "Doors_Door_h". */
std::string ToIdentifier(std::string Path)
{
	for (char& Character : Path)
	{
		const bool bAllowed = std::isalnum(static_cast<unsigned char>(Character)) != 0;
		Character = bAllowed ? Character : '_';
	}
	return Path;
}

std::string Quote(const std::string& Text)
{
	std::string Quoted = "\"";
	for (const char Character : Text)
	{
		if (Character == '"' || Character == '\\')
		{
			Quoted += '\\';
		}
		Quoted += Character;
	}
	return Quoted + '"';
}

std::string GetGeneratedHeaderName(const std::string& IncludePath)
{
	const size_t Slash = IncludePath.find_last_of('/');
	const std::string FileName = Slash == std::string::npos ? IncludePath : IncludePath.substr(Slash + 1);
	return FileName.substr(0, FileName.find_last_of('.')) + ".generated.h";
}

/** The parameters of a function as its definition has them: "const FVector& Location, float Scale". */
std::string JoinParameters(const FParsedFunction& Function)
{
	std::string Code;
	for (const FParsedParameter& Parameter : Function.Parameters)
	{
		Code += (Code.empty() ? "" : ", ") + Parameter.Type + " " + Parameter.CppName;
	}
	return Code;
}

void AppendFunction(std::string& Code, const std::string& Cpp, const FParsedFunction& Function)
{
	std::string Flags = Function.bCallable ? "EClassFunctionFlags::Callable" : "EClassFunctionFlags::None";
	Flags += Function.bPure ? " | EClassFunctionFlags::Pure" : "";
	Flags += Function.bEvent ? " | EClassFunctionFlags::Event" : "";
	std::string Types;
	std::string Parameters;
	for (const FParsedParameter& Parameter : Function.Parameters)
	{
		Types += (Types.empty() ? "" : ", ") + Parameter.Type;
		Parameters += (Parameters.empty() ? "" : ", ") + ("{" + Quote(Parameter.Name)) +
					  ", PPClassPrivate::MakeParameterDefault<" + Parameter.Type + ">(" + Parameter.Default + ")}";
	}
	// With its type, as there can be others of the name.
	Code += "\t\tFunctions.push_back(MakeClassFunction<static_cast<" + Function.ResultType + " (" + Cpp + "::*)(" +
			Types + ")" + (Function.bConst ? " const" : "") + ">(&" + Cpp + "::" + Function.Name + ")>(" +
			Quote(Function.Name) + ", " + Quote(Function.Description) + ", " + Flags + ", {" + Parameters + "}));\n";
}

void AppendClass(std::string& Code, const FModuleHeader& Header, const FParsedClass& Class)
{
	const std::string& Cpp = Class.CppName;
	const auto AppendLine = [&Code, &Header](int32 Line)
	{ Code += "#line " + std::to_string(Line) + " " + Quote(Header.File) + "\n"; };

	// A struct of static functions, because the class makes it a friend, and friends of single functions need more.
	Code += "\ntemplate <>\nstruct TGeneratedClass<" + Cpp + ">\n{\n";
	Code += "\tstatic std::vector<FClassProperty> GetProperties()\n\t{\n";
	Code += "\t\tstd::vector<FClassProperty> Properties;\n";
	for (const FParsedProperty& Property : Class.Properties)
	{
		std::string Flags = "EClassPropertyFlags::None";
		if (Property.bEditable)
		{
			Flags = "EClassPropertyFlags::Edit | EClassPropertyFlags::Visible";
		}
		else if (Property.bVisible)
		{
			Flags = "EClassPropertyFlags::Visible";
		}
		if (Property.bTransient)
		{
			Flags += " | EClassPropertyFlags::Transient";
		}
		if (Property.bBlueprintRead)
		{
			Flags += " | EClassPropertyFlags::BlueprintRead";
		}
		if (Property.bBlueprintWrite)
		{
			Flags += " | EClassPropertyFlags::BlueprintWrite";
		}
		AppendLine(Property.Line);
		Code += "\t\tPP_CHECK_PROPERTY_TYPE(" + Cpp + ", " + Property.Member + ", " +
				(Property.bVisible ? "true" : "false") + ");\n";
		AppendLine(Property.Line);
		Code += "\t\tProperties.push_back(MakeClassProperty<&" + Cpp + "::" + Property.Member + ">(" +
				Quote(Property.Name) + ", " + Quote(Property.Description) + ", " + Flags + "));\n";
	}
	Code += "\t\treturn Properties;\n\t}\n";
	Code += "\tstatic std::vector<FClassFunction> GetFunctions()\n\t{\n";
	Code += "\t\tstd::vector<FClassFunction> Functions;\n";
	for (const FParsedFunction& Function : Class.Functions)
	{
		AppendLine(Function.Line);
		AppendFunction(Code, Cpp, Function);
	}
	Code += "\t\treturn Functions;\n\t}\n};\n\n";
	for (const FParsedFunction& Function : Class.Functions)
	{
		if (!Function.bEvent)
		{
			continue;
		}
		AppendLine(Function.Line);
		Code += "void " + Cpp + "::" + Function.Name + "(" + JoinParameters(Function) + ")" +
				(Function.bConst ? " const" : "") + "\n{\n";
		AppendLine(Function.Line);
		Code += "\tPPClassPrivate::CallBlueprintEvent(" +
				(Function.bConst ? "const_cast<" + Cpp + "&>(*this)" : std::string("*this")) + ", " +
				Quote(Function.Name);
		for (const FParsedParameter& Parameter : Function.Parameters)
		{
			Code += ", " + Parameter.CppName;
		}
		Code += ");\n}\n";
	}
	AppendLine(Class.Line);
	Code += "const UClass* " + Cpp + "::StaticClass()\n{\n";
	AppendLine(Class.Line);
	Code +=
		"\tstatic const UClass Class(" + Quote(Class.Name) + ", " + Quote(Class.Description) + ", " +
		Quote(Header.IncludePath) + ", Super::StaticClass(), GetCreateFunction<" + Cpp + ", " +
		(Class.bAbstract ? "true" : "false") + ">(), " + (Class.bAbstract ? "true" : "false") +
		", EClassPlacement::" + (Class.bPlaceable ? "Placeable" : (Class.bNotPlaceable ? "NotPlaceable" : "Inherit")) +
		", TGeneratedClass<" + Cpp + ">::GetProperties(), TGeneratedClass<" + Cpp + ">::GetFunctions());\n";
	Code += "\treturn &Class;\n}\n";
}

bool ReadFile(const std::filesystem::path& File, std::string& OutText)
{
	std::ifstream Stream(File, std::ios::binary);
	OutText.assign(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
	return !Stream.bad() && Stream.is_open();
}

/** False if it cannot be written. */
bool WriteIfChanged(const std::filesystem::path& File, const std::string& Text)
{
	std::string Current;
	if (ReadFile(File, Current) && Current == Text)
	{
		return true;
	}
	std::ofstream Stream(File, std::ios::binary | std::ios::trunc);
	Stream.write(Text.data(), static_cast<std::streamsize>(Text.size()));
	Stream.close();
	return !Stream.fail();
}

std::vector<std::filesystem::path> FindHeaders(const std::filesystem::path& Folder, std::error_code& OutError)
{
	std::vector<std::filesystem::path> Files;
	for (auto It = std::filesystem::recursive_directory_iterator(Folder, OutError);
		 !OutError && It != std::filesystem::recursive_directory_iterator();
		 It.increment(OutError))
	{
		if (It->path().extension() == ".h")
		{
			Files.push_back(It->path());
		}
	}
	// The order a folder is read in differs between systems; the generated code should not.
	std::sort(Files.begin(), Files.end());
	return Files;
}

/** Problems a header on its own does not have: names that two classes or headers share. */
void CheckNames(const std::vector<FModuleHeader>& Headers, std::vector<std::string>& OutErrors)
{
	std::map<std::string, std::string> ClassFiles;
	std::map<std::string, std::string> HeaderFiles;
	for (const FModuleHeader& Header : Headers)
	{
		if (Header.Parsed.Classes.empty())
		{
			continue;
		}
		const auto [SameHeader, bNewHeader] =
			HeaderFiles.emplace(GetGeneratedHeaderName(Header.IncludePath), Header.File);
		if (!bNewHeader)
		{
			OutErrors.push_back(Header.File + "(1): error: " + SameHeader->second +
								" has the same file name: headers with a UCLASS need names of their own");
		}
		for (const FParsedClass& Class : Header.Parsed.Classes)
		{
			const auto [SameClass, bNewClass] = ClassFiles.emplace(Class.Name, Header.File);
			if (!bNewClass)
			{
				OutErrors.push_back(Header.File + "(" + std::to_string(Class.Line) + "): error: " + SameClass->second +
									" has a class called " + Class.Name +
									" too: without their first letter, names must still differ");
			}
		}
	}
}
} // namespace

std::string GenerateHeaderCode(const FModuleHeader& Header)
{
	const std::string FileId = ToIdentifier(Header.IncludePath);
	std::string Code = GeneratedNotice;
	// No include guard of its own is needed: it is included once, by its header, as the last of its includes.
	Code += "#undef PP_CURRENT_FILE\n#define PP_CURRENT_FILE " + FileId + "\n";
	for (const FParsedClass& Class : Header.Parsed.Classes)
	{
		Code += "\nclass " + Class.CppName + ";\n";
		Code += "#define " + FileId + "_" + std::to_string(Class.BodyLine) + "_GENERATED_BODY \\\n";
		Code += "public: \\\n";
		Code += "\tusing Super = " + Class.BaseName + "; \\\n";
		Code += "\tusing ThisClass = " + Class.CppName + "; \\\n";
		Code += "\tstatic const UClass* StaticClass(); \\\n";
		Code += "\\\nprivate: \\\n";
		Code += "\tfriend struct TGeneratedClass<" + Class.CppName + ">;\n";
	}
	return Code;
}

std::string
GenerateModuleCode(const std::string& ModuleName, const std::vector<FModuleHeader>& Headers, bool bGameModule)
{
	const std::string ListFunction = "Get" + ModuleName + "Classes";
	std::string Code = GeneratedNotice;
	Code += "#include \"Gameplay/ClassProperties.h\"\n";
	if (bGameModule)
	{
		Code += "#include \"Gameplay/EngineBuildId.h\"\n#include \"Gameplay/GameModuleApi.h\"\n";
	}
	for (const FModuleHeader& Header : Headers)
	{
		if (!Header.Parsed.Classes.empty())
		{
			Code += "#include " + Quote(Header.IncludePath) + "\n";
		}
	}
	std::string List;
	for (const FModuleHeader& Header : Headers)
	{
		for (const FParsedClass& Class : Header.Parsed.Classes)
		{
			AppendClass(Code, Header, Class);
			List += "\tOutClasses.push_back(" + Class.CppName + "::StaticClass());\n";
		}
	}
	// Back to this file's own name and numbering, about right.
	Code += "\n#line " + std::to_string(std::count(Code.begin(), Code.end(), '\n') + 2) + " " +
			Quote(ModuleName + ".gen.cpp") + "\n";
	Code += "void " + ListFunction + "(std::vector<const UClass*>& OutClasses)\n{\n";
	Code += List.empty() ? "\t(void)OutClasses;\n" : List;
	Code += "}\n";
	if (bGameModule)
	{
		Code += "\nPP_IMPLEMENT_GAME_MODULE(" + ListFunction + ")\n";
	}
	return Code;
}

std::vector<std::string> RunHeaderTool(const FHeaderToolOptions& Options)
{
	std::error_code Error;
	const std::filesystem::path SourceDir = std::filesystem::absolute(Options.SourceDir, Error).lexically_normal();
	const std::vector<std::filesystem::path> Files = FindHeaders(SourceDir, Error);
	if (Error)
	{
		return {PathToUtf8(Options.SourceDir) + "(1): error: the folder cannot be read: " + Error.message()};
	}

	std::vector<std::string> Errors;
	std::vector<FModuleHeader> Headers;
	for (const std::filesystem::path& File : Files)
	{
		FModuleHeader Header;
		Header.File = PathToUtf8(File);
		Header.IncludePath = Options.IncludePrefix + PathToUtf8(File.lexically_relative(SourceDir));
		std::string Text;
		if (!ReadFile(File, Text))
		{
			Errors.push_back(Header.File + "(1): error: the file cannot be read");
			continue;
		}
		Header.Parsed = ParseHeader(Text, PathToUtf8(File.filename()));
		for (const FHeaderError& Problem : Header.Parsed.Errors)
		{
			Errors.push_back(Header.File + "(" + std::to_string(Problem.Line) + "): error: " + Problem.Message);
		}
		Headers.push_back(std::move(Header));
	}
	CheckNames(Headers, Errors);
	if (!Errors.empty())
	{
		return Errors;
	}

	std::map<std::string, std::string> Outputs;
	Outputs[Options.ModuleName + ".gen.cpp"] = GenerateModuleCode(Options.ModuleName, Headers, Options.bGameModule);
	for (const FModuleHeader& Header : Headers)
	{
		// Of headers with the same name at most one has classes; that one needs the file.
		std::string& Output = Outputs[GetGeneratedHeaderName(Header.IncludePath)];
		if (Output.empty() || !Header.Parsed.Classes.empty())
		{
			Output = GenerateHeaderCode(Header);
		}
	}

	std::filesystem::create_directories(Options.OutputDir, Error);
	for (const auto& [Name, Text] : Outputs)
	{
		const std::filesystem::path File = Options.OutputDir / PathFromUtf8(Name);
		if (!WriteIfChanged(File, Text))
		{
			Errors.push_back(PathToUtf8(File) + "(1): error: the file cannot be written");
		}
	}
	std::vector<std::filesystem::path> Stale;
	for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(Options.OutputDir, Error))
	{
		const std::string Name = PathToUtf8(Entry.path().filename());
		if (Name.ends_with(".generated.h") && !Outputs.contains(Name))
		{
			Stale.push_back(Entry.path());
		}
	}
	for (const std::filesystem::path& File : Stale)
	{
		std::filesystem::remove(File, Error);
	}
	return Errors;
}
