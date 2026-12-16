# Writes the source file that defines GetEngineBuildId: a hash of the sources game modules share with the programs that
# load them, and of the settings they are compiled with. Run by the engine's build, as
#     cmake -DOUTPUT=<file.cpp> -DSETTINGS=<text> -DSOURCES=<file listing the sources> -P PPEngineBuildId.cmake
# The file is only written when the id changes.
file(STRINGS "${SOURCES}" Files ENCODING UTF-8)
set(Hashes "${SETTINGS}")
foreach (File IN LISTS Files)
	# Without carriage returns, which depend on how the sources were checked out.
	file(READ "${File}" Text)
	string(REPLACE "\r" "" Text "${Text}")
	string(SHA256 Hash "${Text}")
	get_filename_component(Name "${File}" NAME)
	string(APPEND Hashes "\n${Name} ${Hash}")
endforeach()
string(SHA256 Id "${Hashes}")
string(SUBSTRING "${Id}" 0 32 Id)
set(Code "#include \"Gameplay/EngineBuildId.h\"\n\nconst char* GetEngineBuildId()\n{\n\treturn \"${Id}\";\n}\n")
set(Current "")
if (EXISTS "${OUTPUT}")
	file(READ "${OUTPUT}" Current)
endif()
if (NOT Current STREQUAL Code)
	file(WRITE "${OUTPUT}" "${Code}")
endif()
