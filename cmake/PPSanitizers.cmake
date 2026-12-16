# What PP_ENABLE_SANITIZERS means for the whole build when the compiler is MSVC, for the engine and for games built
# against it. (GCC and Clang only instrument the engine's and the games' own targets, see PP_ApplyCompileOptions and
# PP_AddGameModule.)
#
# MSVC has AddressSanitizer but no UBSan or LeakSanitizer. Unlike GCC/Clang it is applied to every target, third party
# code included: under ASan the MSVC standard library annotates its containers and the linker refuses to mix objects
# built with and without those annotations. ASan is incompatible with runtime checks (/RTC) and incremental linking,
# which CMake enables for Debug by default.
if (PP_ENABLE_SANITIZERS AND MSVC)
	add_compile_options(/fsanitize=address)
	foreach (Lang C CXX)
		string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_${Lang}_FLAGS_DEBUG "${CMAKE_${Lang}_FLAGS_DEBUG}")
	endforeach()
	foreach (Kind EXE SHARED MODULE)
		string(REGEX REPLACE "/INCREMENTAL(:YES)?" "/INCREMENTAL:NO" CMAKE_${Kind}_LINKER_FLAGS_DEBUG
			"${CMAKE_${Kind}_LINKER_FLAGS_DEBUG}")
	endforeach()
endif()
