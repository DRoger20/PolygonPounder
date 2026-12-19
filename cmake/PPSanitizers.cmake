# What PP_ENABLE_SANITIZERS means for the engine and for games built against it.
#
# GCC and Clang only instrument the engine's and the games' own targets, which PP_ApplyCompileOptions and
# PP_AddGameModule compile with PP_SANITIZER_COMPILE_OPTIONS. On macOS ASan does not forget the instrumented global
# variables of a library that is unloaded, so a game module loaded again is reported as an ODR violation against its
# own earlier copy (the typeinfo names of its classes, registered twice at one address). Every file a module is made
# of, the engine's static libraries included, is therefore compiled without instrumented globals there. Linux still
# checks them.
set(PP_SANITIZER_COMPILE_OPTIONS -fsanitize=address,undefined -fno-omit-frame-pointer)
if (APPLE)
	list(APPEND PP_SANITIZER_COMPILE_OPTIONS "SHELL:-mllvm -asan-globals=0")
endif()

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
