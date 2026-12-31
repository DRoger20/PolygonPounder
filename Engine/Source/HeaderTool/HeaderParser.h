#pragma once

#include "Core/CoreTypes.h"

#include <string>
#include <string_view>
#include <vector>

/** A member marked UPROPERTY. */
struct FParsedProperty
{
	/** As C++ calls it: "bOpen". */
	std::string Member;
	/** As scenes and the editor call it: "Open" for a bool called bOpen. */
	std::string Name;
	std::string Description;
	int32 Line = 0;
	bool bEditable = false;
	bool bVisible = false;
	bool bTransient = false;
};

/** A class marked UCLASS. */
struct FParsedClass
{
	/** As C++ calls it: "ADoor". */
	std::string CppName;
	/** Without its A or U: "Door". */
	std::string Name;
	std::string BaseName;
	std::string Description;
	int32 Line = 0;
	/** Where its GENERATED_BODY is. */
	int32 BodyLine = 0;
	bool bAbstract = false;
	/** UCLASS(Placeable) or UCLASS(NotPlaceable); neither leaves it as its base class is. */
	bool bPlaceable = false;
	bool bNotPlaceable = false;
	std::vector<FParsedProperty> Properties;
};

struct FHeaderError
{
	int32 Line = 0;
	std::string Message;
};

struct FParsedHeader
{
	std::vector<FParsedClass> Classes;
	/** Any makes the header unusable. */
	std::vector<FHeaderError> Errors;
};

/**
 * Reads the classes marked UCLASS, and their members marked UPROPERTY, in a C++ header (see Gameplay/ObjectMacros.h).
 * It is no C++ compiler: it follows brackets, comments and strings, skips what is not marked, and leaves it to the
 * compiler to judge the rest. FileName, such as "Door.h", names the generated header that Text has to include last.
 *
 * The first paragraph of the comment directly before a mark becomes the description, without its decoration.
 */
FParsedHeader ParseHeader(std::string_view Text, const std::string& FileName);
