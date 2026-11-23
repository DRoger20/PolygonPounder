add_executable(Showcase Showcase/main.cpp)
target_link_libraries(Showcase PRIVATE PolygonPounder::Graphics)
PP_ApplyCompileOptions(Showcase)
