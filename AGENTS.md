# Polygon Pounder - Agent Guidelines

Polygon Pounder is a production-grade, simple and straightforward 3D game engine for Windows, macOS and
Linux (Ubuntu 24+). It is built almost entirely by AI agents, so these rules are the contract that keeps the
codebase consistent from one session to the next. No hacks, no shortcuts.

## Hard rules

1. **Stay inside the working directory.** Never read or reference code elsewhere on the machine.
2. **Work autonomously.** Ask the user only when it is truly necessary.
3. **Test everything.** Every behaviour change ships with unit tests. Run the full suite before every commit.
4. **Review before committing.** Do the review checklist below, then commit. Never commit failing tests, warnings
   or unformatted code.
5. **Match Unreal Engine C++ style** (see `.agents/skills/polygon-code-style/SKILL.md`).
6. **Update `docs/ROADMAP.md`** whenever a phase item is started or finished, so a later session can resume.

## Layout

| Path | Purpose |
| --- | --- |
| `Engine/Source/Core` | Static library `PolygonPounderCore`: types, logging, asserts, ECS, scene, timing, JSON (`FJson`), reflection (`FTypeRegistry`, `RegisterEngineTypes`), the run-time ids of C++ types that game modules share (`FTypeIds`), prefabs added while a game plays (`FPrefabSpawner`), scene/prefab serialisation (`FSceneSerializer`), asset references (`FAssetManager`), model files read into meshes (`ImportMeshFromMemory`, ufbx: FBX and OBJ) or into nodes, parts and materials (`ImportModelFromMemory`), prefab documents from prefab and model files (`LoadPrefabDocument`, `MakeModelPrefab`), instances that are linked to their prefab (`FPrefabLibrary`, `FPrefabLinksComponent`; see Scenes and prefabs), skeletons and animations (`FSkeleton`, `ImportAnimationsFromMemory`, `FAnimationLibrary`, `FAnimationSystem`, `LoadAnimationEvents`; see Animation), particle systems and trails (`UpdateParticles`, `UpdateTrails`, `FParticleUpdateSystem`; see Particles), project files (`FProject`, `Project.json`) and the new project template (`CreateProjectFromTemplate`, C++ or C#; `AddGameModuleToProject`), game export (`ExportGame`) and the picture that stands for a game (`LoadProjectIcon`, `MakeIconImages`), changing the scene that plays (`Core/ProjectScene.h`), reading scenes in the background and streaming them (`FLevelLoader`, `FLevelStreamingSystem`, `TFileCache`; see Changing scenes and saving), simpler versions of meshes (`AddSimplerLevels`), ground with hills (`FLandscape`, `ApplyLandscapeBrush`, `FLandscapeLibrary`; see Landscapes), materials as games have them (`LoadMaterial`, `FCompiledMaterial`, `FMaterialInstance`; see Materials), files of numbers (`Core/ByteStream.h`), what is hidden behind something else (`FOcclusionBuffer`), saved games (`FSaveGameStore`), file change polling (`FFileWatcher`), the physics, audio and navigation interfaces (`IPhysicsWorld`, `IAudioEngine`, `INavigationSystem`), fonts and the layout of text and user interfaces and the mouse on their buttons (`FFont`, `LayoutText`, `LayoutWidgets`, `FWidgetInput`; see User interface), paths as UTF-8 text (`PathToUtf8`, `PathFromUtf8`: use these, never `path::string()`, for logs and documents), command line sizes (`ParseSize`) |
| `Engine/Source/Platform` | Static library `PolygonPounderPlatform`: GLFW window (fullscreen too), the state of keyboard, mouse and gamepads (`FInputState`, see Input), application main loop, the executable's path, child processes with collected output (`FProcess`), attaching the terminal a windowed program was started from (`AttachParentConsole`), where the system keeps programs' files (`GetUserDataFolder`), putting an icon into an executable (`SetExecutableIcon`), the Vulkan driver a program brings along (`UseOwnVulkanDriver`) |
| `Engine/Source/Graphics` | Static library `PolygonPounderGraphics`: Vulkan context, NVRHI device, swapchain (`FRenderDevice`), the scene renderer (`FRenderer`) and what it owns: the bending of skinned meshes (`FMeshSkinner`), point and spot lights with their shadows (`FLocalLighting`) and the renderers of games' user interfaces (`FWidgetRenderer`), of particles and trails (`FParticleRenderer`), of landscapes (`FLandscapeRenderer`), the materials from the Material Editor (`FMaterialLibrary`) and the renderer of the surface that tools show in the scene (`FOverlayRenderer`) |
| `Engine/Source/Ui` | Static library `PolygonPounderUi` (behind `PP_WITH_EDITOR`): Dear ImGui with the engine's NVRHI renderer (`FImGuiRenderer`) and GLFW input, owned by `FUiContext`; for the editor and in-game debug UI; the system's open, save and folder dialogs (`ShowOpenFileDialog`, `ShowSaveFileDialog`, `ShowPickFolderDialog`) |
| `Engine/Source/Physics` | Static library `PolygonPounderPhysics`: Jolt Physics rigid bodies, colliders, joints, raycasts, collision events (`FPhysicsWorld`, `FPhysicsSystem`) |
| `Engine/Source/Navigation` | Static library `PolygonPounderNavigation` (behind `PP_WITH_NAVIGATION`): nav meshes made from a scene's colliders with Recast, and ways over them with Detour (`FNavigationSystem`; see Navigation) |
| `Engine/Source/Audio` | Static library `PolygonPounderAudio`: miniaudio sound loading, mixing, 3D spatialisation (`FAudioEngine`, `FAudioSystem`) |
| `Engine/Source/Gameplay` | Static library `PolygonPounderGameplay`: C++ gameplay like Unreal's (see C++ gameplay): `UObject`/`UClass`, `AActor`, `UActorComponent`, `UWorld`, events (`TMulticastDelegate`), the game framework (`AGameModeBase`, `APlayerController`, `AAIController`, `APawn`, `ADefaultPawn`, `ACharacter`, `APlayerStart`, `USpringArmComponent`, `UCharacterAnimationComponent`, input mappings and `UInputComponent`, `FTimerManager`, `FMath`), what lasts between levels and is saved (`UGameInstance`, `USaveGame`), the class registry, classes made of nodes (`FBlueprint`, `FBlueprintClass`, `FBlueprintInstance`; see Blueprints), game modules (`FGameModule`, `PP_IMPLEMENT_GAME_MODULE`), `FGameplayHost` and `FGameplaySessionSystem`, the class template (`CreateGameplayClass`) |
| `Engine/Source/HeaderTool`, `Engine/Tools/HeaderTool` | `PolygonPounderHeaderTool`: reads UCLASS, UPROPERTY and UFUNCTION from headers and writes the code behind them (`<Header>.generated.h`, `<Module>.gen.cpp`), for the engine's classes and for games' |
| `Engine/Source/Scripting` | Static library `PolygonPounderScripting`: .NET host (`FScriptHost`, `FScriptSystem`), native API for C#, binding generator |
| `Engine/Managed` | C# engine API `PolygonPounder.Scripting` (Entity, Scene, Script, Input, Time, Assets, Log, Physics, Audio, Navigation, Application, SaveGame); component classes are generated |
| `Engine/Source/Editor` | Static library `PolygonPounderEditor` (behind `PP_WITH_EDITOR`): the scene editor (`FEditor`), its document (`FEditorSession`), camera, log and panels, the Content Browser (`FContentBrowser`) with pictures of files (`FThumbnails`), the project's settings and their window (`FProjectSettings`, `FProjectSettingsPanel`), the windows that edit one file of the project each (`FAssetEditor`: the Material Editor, `FMaterialEditor`, and the Blueprint Editor, `FBlueprintEditor`) with their canvas for graphs (`FNodeGraphCanvas`), material graphs and their compiler (`FMaterialGraph`, `FMaterialCompiler`; see Materials), the game's C++ code and Blueprints as the editor uses them (`FEditorGameplay`), compiling it (`FGameBuildSettings`, `FCodeBuild`), and the JSON agent API (`FAgentApi`) |
| `Engine/Source/Runtime` | Static library `PolygonPounderRuntime` (behind `PP_WITH_GRAPHICS`): `FGame`, a project's game as exported games run it (start scene, physics, navigation, audio, C++ code, scripts, renderer), and `AddGameSessionSystems`, the play session systems the editor's play mode shares with it, the input (`FGameInputSystem`) among them |
| `Engine/Tools/Player` | The `Player` app, in a folder of its own (`build/Engine/Player`, with its libraries and the Managed folder): `Player [--project DIR] [--size WxH] [--windowed] [--frames N] [--screenshot out.png]` plays a project's game; without `--project`, the one in its own folder (an exported game). Its window is Project.json's `Window`; it ends when the window closes or the game quits (`FGame::IsQuitRequested`), and captures the mouse while the game asks for it (`FGame::WantsMouseCapture`, `FWindow::SetCursorCaptured`). On Windows it is a windowed application (no console window) that attaches the terminal it is started from |
| `Engine/Source/EditorHost` | Static library `PolygonPounderEditorHost` (behind `PP_WITH_EDITOR`): `FEditorInstance`, the editor with the optional modules it and its play mode use (physics, navigation, audio, the script host for projects with scripts), as the Editor app runs it and the end to end tests use it |
| `Engine/Tools/Editor` | The `Editor` app: `Editor [--project DIR [--new-project NAME [--csharp]]] [--scene FILE] [--select NAME]... [--play]`; `--screenshot out.png [--size WxH] [--frames N]` renders editor frames offscreen; `--mcp` (an MCP server), `--agent` and `--agent-commands FILE [--agent-output OUT]` serve the agent API without a window; `--export OUT` compiles the code and exports the game without a window. It reads the project's `Project.json` (start scene, C++ module, script assemblies), compiles C++ code that is not compiled for it when it opens a window, and gives play mode the physics, audio and scripting modules the build has; `GameBuild.json` and `PolygonPounder.cmake` next to it say how games compile against this build |
| `Engine/Tools/BindGen` | `PolygonPounderBindGen`: writes the C# component bindings from `RegisterEngineTypes` at build time (a game's own generator does the same for its types, see Scripting) |
| `Engine/ThirdParty` | Engine-owned build glue for third party code (the miniaudio implementation file), and licences of what no source of ours has with it (`Licenses`) |
| `Engine/Content` | Files the engine carries, with their licences: its font, Roboto Medium, embedded in Core (`GetDefaultFontData`) |
| `Engine/Shaders` | GLSL shaders, compiled to embedded SPIR-V at build time |
| `Samples` | Runnable samples (`Showcase --screenshot out.ppm` renders headless); `Samples/FallingBlocks` is a game project made entirely through the editor's agent API (open it with `Editor --project Samples/FallingBlocks`) |
| `cmake` | CMake helpers (`PPShaders.cmake`: GLSL to embedded SPIR-V headers; `PPGameModule.cmake`: `PP_GenerateClasses` and `PP_AddGameModule`, for the engine and for games; `PPGameBuild.cmake`: writes `GameBuild.json` and `PolygonPounder.cmake`; `PPEngineBuildId.cmake`; `PPSanitizers.cmake`; `PPEmbedFile.cmake`: a file's bytes as a C++ array; `PPLicenses.cmake`: the licences of all that games contain, in one file; `PPMacVulkan.cmake`: the Vulkan loader and MoltenVK for games on macOS) |
| `Tests` | doctest unit tests, one `Test<Area>.cpp` per area; `PolygonPounderTests --pp-child CODE WORDS...` runs as a stand-in child program (`TestChildProcess.h`, for process and build tests); `EmbeddedFbx.h` writes FBX files with textures inside them; `Tests/Scripting` + `Tests/Scripts` (C#) form the separate scripting test executable, and `Tests/Scripting/Editor` adds games made end to end through the agent API in the editor the app runs; `Tests/ReloadScripts/V1` and `V2` are two versions of one assembly for the hot reload tests; `Tests/Gameplay` tests the C++ gameplay classes (`Tests/Gameplay/Classes` are classes the header tool reads at build time), and `Tests/GameModules` builds two versions of a game module (`CounterV1`, `CounterV2`) and libraries that are no game modules; `Tests/BindGen` is the test game's binding generator |
| `docs/ROADMAP.md` | Phase plan and current status |
| `.agents/skills` | Task specific playbooks for agents |

Includes are rooted at `Engine/Source`, e.g. `#include "Core/Registry.h"`.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPP_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Those are the builds to develop the engine with. Games are made with a Release build, which is also what CMake makes when
no build type is given:

```
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
ctest --test-dir build-release --output-on-failure
```

A build's games are compiled as it is: the editor's `GameBuild.json` and the player it exports with are of its own
configuration (and C# scripts are optimised if the engine is, `-p:Configuration`). So an export from a Debug build is
slow and, on Windows, needs Microsoft's debug libraries, which only come with Visual Studio; the export warns of that
(`bIsDebugBuild`, `Core/BuildConfiguration.h`). `PP_CHECK` checks in every build. Compilers warn of other things when
they optimise, and code that is undefined may only then go wrong, so CI tests Release on every system: run it before
committing what changes the build, exports or numeric code.

On machines without a windowing system (CI containers, this sandbox) add `-DPP_HEADLESS_PLATFORM=ON`, which
builds GLFW with only its Null platform so window and application tests still run.

### Graphics prerequisites

The graphics module needs a Vulkan 1.3 device with timeline semaphores, synchronization2 and dynamic rendering
(NVRHI requirements), the Vulkan loader, and `glslangValidator` at build time. On Ubuntu 24:

```
sudo apt install libvulkan-dev glslang-tools vulkan-validationlayers
sudo apt install mesa-vulkan-drivers xvfb libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
```

Editor builds (`PP_WITH_EDITOR`) also need `sudo apt install pkg-config libdbus-1-dev`: the file dialogs go through
xdg-desktop-portal over D-Bus. Where no portal runs (CI, containers) the editor falls back to typed paths.

`mesa-vulkan-drivers` provides lavapipe, a software Vulkan driver, so the graphics tests run without a GPU.
Graphics tests always run with Vulkan validation enabled and assert that zero validation errors occurred. Only
messages of the validation type count (`IsVulkanValidationError`): loader errors about the machine's setup, such as
a stale overlay layer manifest on a gaming PC, are logged but not counted.
Disable the whole module with `-DPP_WITH_GRAPHICS=OFF`. Swapchain tests need a window system: run them under
`xvfb-run` on a build configured with `-DGLFW_BUILD_WAYLAND=OFF` (and without `PP_HEADLESS_PLATFORM`); in
headless builds they skip themselves.

### Scripting prerequisites

C# scripting needs the .NET 10 SDK (`sudo apt install dotnet-sdk-10.0` on Ubuntu 24.04; the Microsoft installer on
Windows and macOS). CMake finds `dotnet` and its `nethost` library and builds the managed projects with
`dotnet build`; it stops with instructions if the SDK is missing. Disable scripting with `-DPP_WITH_SCRIPTING=OFF`.
The managed projects reference no NuGet packages, so the build works offline.

### Windows

Configure from an x64 Visual Studio 2022 developer prompt (MSVC, plus the CMake and Ninja that ship with Visual
Studio) with the Vulkan SDK and the .NET 10 SDK installed: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug`.
MSVC has no UBSan, so `-DPP_ENABLE_SANITIZERS=ON` enables AddressSanitizer only, on every target including third
party code, without `/RTC` or incremental linking; use a separate build directory (e.g. `build-asan`) and run the
tests from the developer prompt, which puts the ASan runtime DLL on `PATH`. Engine targets are compiled with `NOMINMAX` and `WIN32_LEAN_AND_MEAN`
because Vulkan pulls in `<windows.h>`. Scripting links `nethost.dll` (the static `libnethost.lib` needs the static
CRT), so every executable that links `PolygonPounder::Scripting` must call `PP_CopyRuntimeDlls`. Graphics tests need a
Vulkan driver (an installed GPU driver with Vulkan support); without one they skip, so check that they actually ran.
The Player's folder gets the C++ runtime of MSVC in Release builds (`PP_CopyCompilerRuntime`: `msvcp140.dll` and its
sisters, which Microsoft lets programs carry), so that exported games start on machines without Visual Studio.
CI (`.github/workflows/windows.yml`) builds Debug, Debug + ASan and Release with MSVC on every push to main and every
pull request; its runners have no GPU, so graphics tests skip there. `.github/workflows/linux.yml` builds with GCC and
Clang (Debug + ASan/UBSan) and with GCC in Release, and runs the graphics tests on lavapipe; Clang warns about things
GCC does not (for example unused constants), so check with both before relying on one.

### macOS

`brew install ninja vulkan-headers vulkan-loader molten-vk glslang vulkan-validationlayers` plus the .NET 10 SDK;
Apple Clang builds with `PP_ENABLE_SANITIZERS=ON` (ASan/UBSan). Vulkan runs on Metal through MoltenVK. Homebrew's
validation layer manifest and GLFW load their dylibs by bare name, so run the tests with
`DYLD_FALLBACK_LIBRARY_PATH="$(brew --prefix)/lib:/usr/local/lib:/usr/lib"`, exported in the shell (macOS strips
`DYLD_*` variables when it starts system binaries). Without it the validated test device and the swapchain tests skip,
and the skip message says why. ASan on macOS does not forget the instrumented globals of a library that unloads, so a
game module loaded again is reported as an ODR violation against its earlier copy: sanitizer builds compile without
instrumented globals there (`PP_SANITIZER_COMPILE_OPTIONS`, `cmake/PPSanitizers.cmake`; tried without, December 2026).
Games bring Vulkan with them, since macOS has none (`cmake/PPMacVulkan.cmake`): the build links with a copy of Homebrew's
loader that programs find by their rpath, and puts that and MoltenVK into the Player's folder, where
`UseOwnVulkanDriver` tells the loader of it. Both are as Homebrew built them, for the macOS of the machine and newer ones.
CI (`.github/workflows/macos.yml`, Debug + ASan/UBSan and Release) runs weekly and on demand only. There and on Linux the
Release job also exports FallingBlocks and runs it with the engine's build, .NET and Homebrew's Vulkan out of reach.

Warnings are errors. Debug builds should always be run with sanitizers before committing. Run both test executables
(`ctest` does): `PolygonPounderTests` and `PolygonPounderScriptingTests`. Every program that creates a render device or
starts .NET and runs under the sanitizers (the tests, and programs they start, such as the Player) calls
`PP_AddSanitizerDefaults`: LeakSanitizer suppressions for the Vulkan driver and the .NET runtime only
(`Engine/Tools/SanitizerDefaults.cpp`), so engine leaks are still reported. On Linux they also override `dlclose` to
keep the Vulkan loader's drivers and layers mapped, so leaks can be matched by name; the program's own calls reach the
override too, so it closes every other library (game modules must unload). Both are exported despite the engine's
hidden symbols, or GCC's shared sanitizer runtime does not see them. MSVC builds have no LeakSanitizer, so a
leak only shows on Linux CI: give a new program the defaults before its tests reach CI.

## Conventions worth knowing

- World space is right-handed, +Y up, cameras look down local -Z. `FCameraComponent::GetProjectionMatrix` must NOT
  flip Y: NVRHI already flips the Vulkan viewport (a double flip rendered the scene upside down).
- Because of that viewport flip, any screen or texture space UV derived from clip space has v = 0.5 - 0.5 * y
  (see the shadow lookup in `Mesh.frag` and `Fullscreen.vert`). Texture rows are stored top row first.
- Mirrored draws (a world matrix with a negative determinant, from an odd number of negative scales) turn their
  triangles clockwise on screen, so their pipelines take clockwise faces as the front.
  `FRenderer::GetMeshPipelineKey(Pass, Material, bMirrored)` and `GetMeshPipeline` are the only places that know how
  passes, mirroring and materials differ.
- How meshes are drawn: every pass that draws the scene's meshes (colour, depth pre-pass, shadow, pick, outline mask)
  goes the same way. `GatherDraws` lists them once per image (`Draws`) and sorts them so that those that can be drawn
  together are next to each other (`DrawOrder`); the pass picks out what it needs, with an `FFrustum` (`Core/Frustum.h`)
  of what it sees; `AddBatches` puts copies of a mesh with the same pipeline and textures into one `FMeshBatch`; and
  `DrawBatches` records one instanced call for each. What shaders read of a mesh (matrix, colours, values, flags) is one
  entry of a storage buffer, `FObjectData` in C++ and `FObject` in `Object.glsl`, found through a vertex attribute per
  instance (`InObject`), so that meshes that differ only in those are still copies. Blended ones keep their order. Bounds
  decide what is left out: a mesh drawn outside its bounds vanishes at the edges of the image. `GetStats` counts meshes,
  calls and triangles, which is how tests see what was left out or drawn together (`Tests/Graphics/TestLargeScenes.cpp`).
- Simpler meshes: a loaded model has several levels, each with about half the triangles of the one before (`FMeshData::Levels`, made by
  `AddSimplerLevels` with meshoptimizer), which are more indices into the same vertices. `GatherDraws` takes the
  simplest one whose error is smaller than a pixel would show, so a mesh's size in the image decides, not its distance.
  All passes of a view draw the same one, or the pre-pass and the colour pass would not agree. Whoever changes a
  mesh's vertices clears its levels (`ComputeTangents` does).
- What is hidden behind something else is not drawn (`FRenderer::SetOcclusionCulling`, on by default): `GatherDraws`
  draws the largest solid meshes into an `FOcclusionBuffer` on the CPU, a coarse picture of distances, and asks it for the
  bounds of the others, of lights, particles and trails. It costs no frame of delay as asking the GPU would. What is
  hidden still casts shadows. Nothing that shows may be called hidden: `TestOcclusionCulling.cpp`, and the comparison of
  pictures with and without it in `TestLargeScenes.cpp`, which whoever changes it keeps exact.
- Fog (`FFogComponent`, `Fog.glsl`): every shader that gives a surface its final colour calls `GetFog` last, blended
  surfaces, particles and ribbons too; additive ones fade instead of taking its colour. The sky has it at an endless
  distance. It is not in reflections or in the environment's light.
- Shaders share code through includes in `Engine/Shaders` (`View.glsl`, `Object.glsl`, `Alpha.glsl` and so on), listed under
  `INCLUDES` of `PP_CompileShaders` so that a change compiles every shader again.
- Quads are two triangles (`GetQuadCorner` in `Quad.glsl`), never a strip: Metal cannot turn off primitive restart, so
  MoltenVK logs an error for each pipeline of strips. Drivers' messages are no validation errors and are not in
  `GetErrorCount`: tests see them with an `FScopedLogCapture`, and those about Metal only on macOS CI.
- Every draw that uses a binding layout containing push constants must call `setPushConstants` after
  `setGraphicsState`, even if the shader ignores them (NVRHI validation reports it otherwise).
- Alpha (`EAlphaMode`): alpha is `BaseColor`'s times the base colour texture's. Cutout surfaces are absent below
  `AlphaCutoff` in every pass; passes that write only depth use `AlphaTest.frag` for them and no pixel shader for solid
  ones. Blended ones are drawn last, sorted by how far in front of the camera their bounds' middle is, without writing
  depth; they are not in the pre-pass, so SSAO neither sees nor darkens them, and cast shadows where alpha reaches the
  cutoff. Where alpha passes the cutoff within a pixel, a cutout surface covers a part of its samples (`Coverage.glsl`,
  through `gl_SampleMask`), so the edges of holes are smooth too; the pre-pass and the colour pass must agree about them,
  or what is between shows through. Clicks and outlines skip invisible parts
  (`GetVisibleCutoff` in `Alpha.glsl`). `bDoubleSided` turns culling off and flips the normal, bumps included, on back faces.
- Binding slots: the mesh colour pass has two binding sets, each in its own descriptor set
  (`setRegisterSpaceAndDescriptorSet`), because NVRHI rejects slots repeated across a pipeline's layouts. Set 0 is the
  view: constants 0, environment 1, shadow map 2, ambient occlusion 3 (GLSL bindings 17/18/19 for textures, 33/34 for
  samplers), the objects 4 (binding 20), and what `FLocalLighting` has: the point and spot lights 5, the clusters 6, the
  clusters' lights 7 and the shadow atlas 8 (bindings 21 to 24). Set 1 is the material: base colour, normal, metallic,
  roughness, occlusion and emissive textures 0-5 (bindings 16-21) with one sampler 0 (binding 32), cached per combination of texture ids.
  The other mesh passes that read alpha bind the same set 1; shadows, picking and the outline mask (`Silhouette.vert`)
  have the objects in set 0, in the same place, and the matrix they are seen with in push constants. Particles have the
  view's set 0 too, and a set 1 of their own: the scene's depth 0, their texture 1 and a sampler.
- Materials (`FMeshRendererComponent`): each map multiplies its value (`Metallic`, `Roughness`, `EmissiveColor` times
  `EmissiveIntensity`; the emissive map is a colour); occlusion multiplies SSAO. Metallic, roughness and occlusion are
  each read from one channel (`MetallicChannel` and so on, `ETextureChannel`), red by default, so one packed image can
  hold all three: glTF and ORM textures have occlusion in red, roughness in green, metalness in blue. The model
  importer sets those channels when a material uses one image for several of them, `Blend` for opacity below 1 and
  `Cutout` when the opacity map is the base colour's image (files do not say which is meant). Missing maps are white,
  so a material without them renders as before; a missing normal map is skipped. Textures are typeless: base colour
  and emissive maps are read in their own format, the others through an RGBA8_UNORM view, so an sRGB file is still
  read as data. Normal maps are tangent space with green up the texture (OpenGL).
- Tangents (`FVertex::Tangent`): xyz points where U grows, and w is the sign that makes cross(Normal, xyz) * w point
  up the texture. Primitives write them; `FMeshData::ComputeTangents` computes them for imported meshes, splitting
  vertices where mirrored UVs meet. The vertex shader negates w for mirrored draws.
- Shadows: up to four cascades, the layers of one depth texture array. `FitShadowCascades` (`Graphics/ShadowCascades.h`,
  maths only) cuts the way in front of the camera up to the light's `ShadowDistance` into pieces, each three times as long as
  the one before, and gives each a square of light space, with the meshes that cast shadows into it. Squares keep
  their size and move by whole texels, or edges would crawl. A small scene has a single map around all of it, at any
  distance. `ComputeShadow` in `Mesh.frag` does everything in light space and in metres (depths too), takes the first
  cascade that has room for its kernels around the point and blends into the next one, and filters with PCSS and a
  receiver plane depth bias. Its blocker search counts only what is within the light source's cone and has most of its
  taps near the middle; with evenly spread ones, contact shadows get holes as soon as a map is deep.
- Point and spot lights (`FPointLightComponent`, `FSpotLightComponent`): `Intensity` is the brightness at 1 m, where a
  directional light of that intensity is as bright, and falls with the square of the distance, down to nothing at
  `AttenuationRadius`. The entity's scale means nothing. `GatherLocalLights` finds those that shine on something in the
  image, and `MakeLightClusters` lists for each cell of a grid through the view which ones reach it (`LocalLights.h`,
  maths only); `Mesh.frag` looks at the lights of its pixel's cell only (`LocalLights.glsl`), so a light costs as much as
  it covers of the image. That works for blended surfaces too, and there is no most number of lights to an object.
- Their shadows share one atlas (`FitLightShadows`, `LightShadows.h`, maths only), twice `ShadowMapSize` wide and 8192
  at most: a square for a spot light and one for each side of a point light that the image needs, the larger the more of
  the image the light shines on. When they do not fit, the largest are halved, and lights get none only when all are as
  small as can be. A light without `bCastShadows` has no square and costs a fraction. The squares have a margin of 2 texels
  and are filtered with taps that each find their own side, or the edges between a point light's sides would show. Bias
  and penumbra are in metres, and a blocker is only what is nearer to the light than the point itself: with a large
  `SourceRadius` the wall behind it would shadow it otherwise. An entity's own mesh is in the way of its light too, but
  for what is within `SourceRadius`: a lamp's bulb needs `bCastShadows` off.
- Anti-aliasing is MSAA (`FRenderer::SetAntiAliasing`, 4 samples by default): only `HdrTexture` and `DepthTexture`, which
  the pre-pass, the sky and the colour pass draw to, have several samples per pixel. `TonemapResolve.frag` tone maps each
  sample before it takes their mean, or edges next to bright things would stay jagged. What reads the scene's depth (SSAO,
  widgets in the world) reads `SceneDepth`, which `ResolveDepth` fills with one depth per pixel, once a frame, when all
  that writes depth is drawn. Shadow maps, picking, the outline mask and the UI have one sample. A pixel's middle can be
  beside the triangle that covers a part of it, so texture coordinates and the place in the world are `centroid`, or they
  would wrap around to the other side of the texture there, and be in the shadow behind the next wall. Tests that look at
  a pixel at an edge see a mixture; look one farther.
- `Project.json`'s `Rendering` (`FProjectRendering`: `AntiAliasing`, `ShadowMapSize`) is for games on slow computers;
  `ApplyRenderingSettings` gives it to the renderer of the game and, again at each play, of the editor.
- Skinned meshes (`FMeshSkinner`): `Skinning.comp` writes the vertices of every posed mesh into one buffer at the
  start of a frame (and of `Pick` and `GetWorldBounds`, which needs no GPU), and `DrawBatches` draws from that, so no
  pass and no shader but that one knows of bones. A mesh without a pose, such as one without an AnimationPlayer above
  it, is drawn from its own buffer as it is in its file. Mesh and skeleton find each other by the names of bones.
  Bounds are the boxes of what each bone moves, so they can be larger than the mesh, never smaller. Vertex buffers of
  skinned meshes allow raw views: `FVertex`'s layout is written down in the shader too.
- Frame order in `FRenderer::Render`: skinning, shadow maps (the directional light's, then the others' atlas),
  depth pre-pass (same vertex shader as the colour pass so depths are bit identical; the colour pass uses LessOrEqual), depth resolve, SSAO + two blur passes, HDR colour (sky, solid,
  blended meshes and particles, the farthest first), tonemap and resolve, the overlay, outlines, the user interface. SSAO reconstructs normals from depth and its result only scales ambient and image based light, never direct
  light.
- Editor and debug UI: `FImGuiRenderer` serves ImGui's texture requests (`ImGuiBackendFlags_RendererHasTextures`, so the font atlas
  is created on the first frame) and shows engine textures through `GetTextureId`. ImGui colours are authored for
  direct display: the shader linearises them for sRGB targets. UI draws over the target without clearing it.
  Without a window ImGui keeps its clipboard in memory (`IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS`), so tests
  never touch the system clipboard; the GLFW backend installs the real one for windows. On macOS ImGui reads Cmd as
  Ctrl (`ConfigMacOSXBehaviors`), so tests that press Ctrl shortcuts press `ImGuiMod_Super` there.
  `FRenderer::Render` takes an optional `FRenderView` to draw from a camera that is not in the scene (the editor's).
- Picking (`FRenderer::Pick`) renders entity ids into a 1x1 `R32_UINT` target: `MakePickMatrix` blows the picked pixel
  up to the whole clip square, so only that pixel is rasterised, with the colour pass's culling and depth test. A widget
  in the world is picked unless a mesh nearer than it is there: the depth buffer is cleared to the widget's depth to
  ask. It waits for the GPU, so it is for clicks only.
- `FRenderer::Raycast` finds where a line meets the surface of the scene's meshes, on the CPU, for tools: from the front
  only unless a mesh is double sided, skinned ones as they are in their file, blended and cutout ones as if solid.
- Outlines (`FRenderView::Outlined`) come after the tonemap: the listed entities' meshes are drawn into an R8 mask
  (culled, not depth tested, so hidden parts are outlined too), and a fullscreen pass blends the outline colour over
  pixels outside the mask that have a masked pixel within `OutlineWidth`. The colour is authored for display and
  linearised for sRGB targets, like UI colours.
- The overlay (`FRenderView::Overlay`, `FOverlayRenderer`) is triangles in world space that tools show over the scene
  in one transparent colour, such as the nav mesh. It is no part of the scene: it casts no shadow, is not lit, picked or
  outlined, and is tested against `SceneDepth` rather than drawn into it. Surfaces that lie on another need a lift.
- Icons (`FRenderView::Icons`, `LayoutIcons` in `Core/WidgetLayout.h`) are images at places in the world for what cannot
  be seen itself, such as the editor's lights. `FWidgetRenderer` draws them, below the widgets, hidden by what is in front
  of them; `Pick` finds them, and outlined ones have the outline's colour.
- Frames rendered offscreen (tests, screenshots) end with `FRenderDevice::EndOffscreenFrame`, as swapchain frames
  end with `Present`: it limits frames in flight and runs NVRHI's garbage collection. Without it, more than 16
  frames in a row exhaust the versions of volatile constant buffers (the renderer's view constants).
- Clear textures with `ClearColorTexture` and `ClearDepthTexture` (`Graphics/ClearTexture.h`): NVRHI does not keep a
  texture alive that is only cleared, so one that is replaced in the next frame would be destroyed too early.
- Commit early and often. A sandbox reset loses uncommitted work; only committed, packaged state survives.

## Review checklist (before every commit)

- [ ] Builds with zero warnings on GCC/Clang (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`), and nothing
      is written that MSVC `/W4` would reject
- [ ] All tests pass, with ASan/UBSan enabled
- [ ] New behaviour has tests, including failure and edge cases
- [ ] Style matches the code style skill (tabs, Allman braces, `F`/`E`/`I`/`T` prefixes, `PascalCase`)
- [ ] No platform specific code outside a clearly named platform layer; no hard-coded paths
- [ ] Public headers are documented with `/** */` comments for non-obvious contracts
- [ ] No dead code, stray debugging output, or TODOs without a roadmap entry
- [ ] `docs/ROADMAP.md` is current

## Dependencies

Fetched with CMake `FetchContent`, pinned to exact tags. Current: glm 1.0.1, GLFW 3.4, doctest 2.4.11, nlohmann/json 3.12.0, NVRHI (pinned to commit `bf0bbd9`, no release tags exist; it fetches
Vulkan-Headers 1.4.352 itself), Jolt Physics 5.3.0 (physics only, behind `PP_WITH_PHYSICS`), miniaudio 0.11.26 (audio only, behind `PP_WITH_AUDIO`),
Recast Navigation v1.6.0 (Recast and Detour only, behind `PP_WITH_NAVIGATION`), meshoptimizer v1.3 (`Core/MeshSimplifier.cpp` only),
Dear ImGui v1.93.1-docking (UI and editor only, behind `PP_WITH_EDITOR`), ImGuizmo (editor only, pinned to commit
`5b473bc`; no recent release tags exist), nativefiledialog-extended v1.4.1 (editor only; xdg-desktop-portal on Linux,
with X11 parent windows).
The .NET 10 SDK is a system dependency of scripting (behind `PP_WITH_SCRIPTING`). ufbx v0.24.0 (FBX and OBJ import of meshes, materials and animations, compiled as C in `PolygonPounderUfbx`).
Fonts are read with stb_truetype (`Core/Font.cpp` only). The engine's font, also the editor's, is Roboto Medium
(Apache License 2.0), in `Engine/Content/Fonts` with its licence.

Most licences ask for their text to go wherever the library goes, so what is linked into the Player or lies next to it
has a line in `cmake/PPLicenses.cmake`, which writes `ThirdPartyLicenses.txt` for the Player's folder and so for every
exported game. Whoever adds a library or updates one looks after its line; the configuration stops when a licence file
is not where it was. Libraries of the editor, the tests and the build are not in games.

## Reflection and JSON

- `FJson` (Core/Json.h) is nlohmann/json with insertion ordered keys and float numbers. Never let it throw: parse
  and print only with `ParseJson`/`WriteJson`/`LoadJsonFile`/`SaveJsonFile`, check `is_*()` before `get<T>()`, and use
  `find()`/`contains()` rather than `at()`.
- `FTypeRegistry` is an instance, not a global: whoever needs reflection (serialiser, editor, scripting) is handed
  one. `RegisterEngineTypes` fills it with every engine component; games register theirs afterwards.
- Every engine component must be registered in `Core/EngineTypes.cpp` (the reflection test lists them), using
  `Property<&FFoo::Bar>("Bar")` or `AssetProperty<...>` for uint32 asset ids. Reflected names drop C++ prefixes:
  `bCastShadows` is "CastShadows", `SoundId` is "Sound". They are a file format: never rename one without migration.
- Name and hierarchy are not reflected components; scene files store them structurally.

## Scenes and prefabs

- `FSceneSerializer` (Core/SceneSerializer.h documents the format) saves whole scenes (`SaveScene`) or subtrees as
  prefabs (`SaveEntities`), and `Load` adds a document's entities to a scene, optionally under a parent. Spawning a
  prefab is loading its document again. `LoadPrefabDocument` (`Core/Prefab.h`) is how instantiating gets the
  document, from a prefab or scene file, or from a model file in the project (`MakeModelPrefab`): a root named after
  the file, an entity per node with its transform, and a MeshRenderer per part with its material's values and
  textures. A texture is the file where the model names it, else the image inside the model, else a file of that name
  beside the model. A model with a skin or animations (`FModelData::IsAnimated`) has its bones in the AnimationPlayer
  of its root instead, and an entity per part below that (see Animation). The editor's hierarchy, the agent API's `InstantiatePrefab` and C#
  `Scene.Instantiate` all use it, so a model instantiates alike in each.
- Linked prefabs (`Core/PrefabLibrary.h`): an entity of a document with a `Prefab` is an instance of that file. The
  document has what the instance changes only: components and properties, script fields, parts that are removed, moved
  elsewhere or added. What is not written comes from the prefab at each load, so a changed prefab is changed in every
  scene. Parts are known by the ids of their entities in the prefab's document, never by name or order, which is why a
  file that is written again has to keep its ids (`FSaveOptions::ChooseId`, `FDocumentIdComponent`, the document's
  `NextId`: an id that was deleted is never given again). A prefab can have instances of others, and an instance inside
  an instance has a list of links, outermost first. A prefab that contains itself is loaded without the inner one, with
  a warning.
- At run time an instance is plain entities with an `FPrefabLinksComponent` each, which games ignore. What changes is
  found when it is saved, by comparing with the prefab as it loads (`FPrefabBaseline`, kept in the `FPrefabLibrary` of
  the `FAssetManager`), so nothing that edits a component has to know of prefabs. A value that is the prefab's is no
  change, also if somebody typed it. A prefab that cannot be read keeps what the scene had of it (`Kept`) and is written
  back as it was.
- Documents are written by hand and by AI agents too, so loading only fails for structural problems (wrong format or
  version, malformed entity list, duplicate ids) and creates nothing in that case. Everything else (unknown
  components or properties, bad values, missing assets, parent cycles) becomes a warning that names the entity and
  property, and the value keeps its default. Keep it that way: an agent fixes its documents from those warnings.
- Asset ids are runtime handles. Through an `IAssetResolver` they are saved as stable references (paths); without
  one they are saved as raw ids, which is only valid within one run (copy/paste, runtime prefabs).
- Bump `FSceneSerializer::FormatVersion` and add a migration for any change that old documents would misread. Version 2
  made the Script component a list of scripts; `MigrateScriptsFromVersion1` converts version 1 documents on load.
- `FAssetManager` (Core) is the resolver to use: references are project relative paths with forward slashes, or
  code registered names with a `builtin:` prefix. It refuses anything that could leave the project (absolute paths,
  drive letters, colons, escaping `..`). Each module installs its own loaders (`RegisterRendererAssets`,
  `RegisterAudioAssets`) so Core never depends on graphics or audio. Model files (.fbx, .obj) load as meshes: all of a
  file's meshes merged, in metres with +Y up, never opening files the model refers to. A reference may name a part of
  its file after a `#` (`SetPartLoader`): `Models/Ship.fbx#Hull` is one part of a model, the faces of one node with
  one material, in that node's space; parts are named after their node, `Node/<slot>` when a node has several
  materials, with ` (2)` added to repeated names. As a texture, `Models/Ship.fbx#Wood.png` is an image inside the model
  (FBX embedded media, `FModelData::Textures`), named after the file it was made from; equal images are one texture.
  As an animation, `Models/Hero.fbx#Walk` is one of the file's, and the file alone its first. `ListParts` gives the
  references to all the parts of a file, for the Details panel's lists. The renderer keeps the last model it read for the next mesh or texture in it, and reads it again once the file
  changes. Built-in meshes: `builtin:Cube` (1 m),
  `builtin:Sphere` (0.5 m radius), `builtin:Plane` (1 m), sized to match the default collider.

## Changing scenes and saving

- Scenes are read in the background by `FLevelLoader` (`Core/LevelLoader.h`), which whoever drives the loop owns
  (`FGame`, `FEditor`), longer than a session. Loading an asset has two halves: a reader, which any thread may call, gives
  a finisher, which the main thread calls (`FAssetManager::SetReader`, `SetPartReader`). Write loaders in that way, and
  keep what a file has for its next part in a `TFileCache`; a loader in one piece (`SetLoader`) still works, and holds up
  the frame it is called in. What a scene needs is found by loading it into a scratch scene, so a new kind of reference
  needs no code here. The finishers run a few milliseconds per frame, more while the loading scene plays.
- A loading scene (`Project.json`'s `LoadingScene`) is a scene like any other, but for the game mode, which it has only
  if its World Settings name one. `FLevelLoader::Update(Loop)` decides what plays next in place of
  `TakeRequestedScene`. Agents' frames (`FEditor::RunPlayFrames`) take no time, so they wait for all that is being read
  (`Finish`), or the same commands would show something else each time.
- Streamed scenes (`FLevelStreamingComponent`, `FLevelStreamingSystem`) are loaded below the entity that names them, at
  the start of a frame, one at most per frame. A prefab can be streamed too. They go 1.2 times as far away as they come.
  Everything that follows the scene (physics, navigation, actors, scripts) sees plain entities come and go. Assets stay
  loaded for good.
- The scene changes between two frames, never within one. Game code asks for it (`RequestProjectScene`,
  `RequestSceneRestart`, which check what can be checked at once), the loop remembers it (`FEngineLoop::RequestScene`),
  and whoever drives the loop takes the request before the next `Tick` (`TakeRequestedScene`): `FGame::Update` and
  `FEditor::TickPlay`. The next scene is loaded first (`LoadProjectScene`); one that cannot be leaves the one that
  plays. Then `EndScene` destroys the systems, newest first as at the end of a game, with `IsChangingScene` true so that
  EndPlay knows why, and the systems are made again for the new scene.
- What lasts longer than a scene is not a system: the renderer, the audio engine, loaded assets, the script host and the
  game module stay. A new scene's registry takes `FRegistry::InvalidateHandlesOf` its predecessor, so that a handle
  kept from the last scene is not valid by chance in the next. Whatever keeps entities between frames outside the
  systems has to let go of them. The first two frames of a scene are short (`NumShortFrames`), since loading took time
  that did not pass in it.
- Saved games (`FSaveGameStore`) are one JSON file per slot, written beside the old one and then put in its place, so
  that a crash loses nothing. They are in `<user data>/<project name>/Saved/SaveGames` for games
  (`GetUserDataFolder`: `%LOCALAPPDATA%`, `~/Library/Application Support`, `$XDG_DATA_HOME`), and in the project's
  `Saved` folder in the editor, which exports and the template's .gitignore leave out. Tests always give a folder of
  their own (`FGameDesc::SaveFolder`). Both languages write the same format, C++ with values as scene files have them
  (`SaveValue`, `LoadValue`); what a file has that does not fit a member any more is skipped with a warning.
- Tests: `TestLevelLoader.cpp` (a gate holds up the files, so that a test decides what is there when),
  `TestProjectScene.cpp`, `TestSaveGameStore.cpp`, `TestUserFolders.cpp`, `Gameplay/TestLevels.cpp`,
  `Gameplay/TestSaveGame.cpp`, and whole games in `Scripting/Runtime/TestGame.cpp` (C#) and `TestCppGame.cpp` (C++).

## Animation

- Bones are no entities, as in Unreal: `FSkeleton` has one per node of a model file, by name, and the AnimationPlayer
  component (`FAnimationPlayerComponent`) on the model's root entity holds the pose (`FSkeletonPose`: each bone's
  transform and its matrix in the space of that entity). Skinned meshes on that entity or below it follow it; a
  MeshRenderer's own Transform still places it. `FBoneAttachmentComponent` ("BoneAttachment") puts any other entity on
  a bone of the closest player above it: its Transform is then relative to the bone. So never take a parent's world
  matrix to turn a world place into a Transform: `FScene::GetParentMatrix` is what an entity's Transform is relative
  to.
- `FAnimationLibrary` keeps skeletons and animations as the renderer keeps meshes, and poses all players of a scene:
  `Update` in games (`FAnimationSystem`, the last system of a session, so that bones are where the game's code of the
  same frame wants them; physics sees them in the next step), `UpdatePoses` in the editor, which shows `Position`
  without playing (`FEditor::UpdatePoses`, before the viewport is drawn and before each agent command).
- A player plays one animation (`AnimationId`, `bLoop`, `PlayRate`, `Position`). Changing it blends over in
  `BlendTime`; changing it again meanwhile blends from all that still shows. `Play` starts an animation anew, also the
  one that plays. `Duration` and `bFinished` are the engine's to write. Animations fit any skeleton with bones of the
  same names, whichever file they are from; what an animation does not move stays as in the skeleton.
- `FAnimationLayerComponent` ("AnimationLayer"), on the model's entity or below it, plays an animation of its own over the
  player's, from `Bone` on up the limb (empty: all of it), for reloading while running. It is an `FAnimationPlayback` as
  the player is, so it blends and finishes alike; several are put on in the Outliner's order, `Weight` and `BlendTime`
  fade them, and `bAdditive` ones add what moves from their first frame on. A layer that is over lets go of its bones.
- Events (`FAnimationClip::Events`) are names at times of an animation, as Unreal's notifies. They are in a file beside
  the model, `Hero.fbx.events.json` (`Core/AnimationEvents.h`), since exporters overwrite the model. `PlayOn` finds
  those on a player's way, in order, also backwards and over loops, and leaves their names in `Events` until the next
  update. Whoever runs the game's code passes them on in its next update: `UWorld` as `NotifyAnimationEvent` and the
  script host as `OnAnimationEvent`, to the model's entity and to all above it, with the model's.
- Import (`Core/AnimationImport.h`): every way FBX moves nodes is turned into position, rotation and scale keys by
  ufbx and those that a straight line gives anyway are left out. Meshes and animations of a file are read separately
  but must agree about its nodes, so both use `Core/ModelScene.h`, the only header that shows ufbx. Animations that
  hold every node still are left out of models without bones: exporters write them for anything.
- Physics knows no skins: a collider made from a skinned mesh has the shape in its file. Characters collide as a capsule,
  and what has to be hit on a limb gets colliders on its bones (see Physics), without bodies.
- `UCharacterAnimationComponent` shows how a character moves with `Idle`, `Walk`, `Run`, `Jump` and `Fall`, as a
  simple animation blueprint would, and `PlayAnimation` puts an attack over that, from a bone on with a layer.
- Tests: `Tests/AnimatedFbx.h` writes FBX files with bones, skins and animations (`MakePoleFbx`); `TestAnimation.cpp`,
  `TestAnimationImport.cpp`, `Gameplay/TestCharacterAnimation.cpp`, and `Graphics/TestSkinnedMeshes.cpp`, which looks
  at pixels, shadows, clicks and outlines of the bent pole.

## Particles

- A particle system is a component, `FParticleSystemComponent` ("ParticleSystem"), with everything about it: how many
  particles it makes, from which shape, how they move, and how they look. An effect such as a fire is an entity with
  one, and others below it for its smoke, its embers and its light. There are no particle assets: effects are prefabs.
- `Core/Particles.h` plays them, on the CPU, in closed form: a particle is where it would be after any number of short
  steps, those that a frame owes begin within it, and `WarmupTime` or an hour in the background cost no more than what is
  still there. Whatever is added has to keep to that, or effects look different at 10 frames per second
  (`TestParticles.cpp`). Each system has random numbers of its own, the same ones in each run.
- Particles with a `Collision` are the exception: they go in steps of at most 1/30 s, each with rays through
  `IPhysicsWorld`. They are balls that bounce, slide with friction and come to rest (`FParticle::Ground`), or end where
  they hit. They push nothing, meet no triggers, each costs a ray per step, and those in the entity's space do not
  collide. The editor's preview has a physics world of its own for them (`FEditorDesc::PreviewPhysics`), which only
  follows the scene (`IPhysicsWorld::Follow`) and is made once a scene has such particles.
- Particles with a `Mesh` are drawn as meshes, not pictures: `FRenderer::GatherDraws` adds a draw for each, with
  `MakeParticleMatrix`, a material per system and a colour per particle, so they have all that meshes have (shadows,
  SSAO, clicks, outlines, one call for all copies) and no transparency. `EndScale` 0 with a `ScaleDelay` lets debris go.
- Trails are ribbons (`Core/Trails.h`), of two kinds: behind each particle (`TrailTime`; points at whole multiples of a
  twelfth of it, whatever the frame rate) and behind an entity (`FTrailComponent`, "Trail": `ETrailFacing::Camera` for
  smoke behind a rocket, `Entity` for a blade, whose Y axis is the ribbon's width). Both make `FRibbonPoint`s, newest
  first, which `FParticleRenderer` turns into one instance per piece between two (`Ribbon.vert`).
- Particles are in the world, or with `bLocalSpace` in the entity's space. They, `Time`, `NumParticles` and `bFinished`
  are never saved. Setting `Time` to 0 begins anew, which is all that `Play` does in C++ and C#.
- `FParticleUpdateSystem` is the last system of a session, after the animations, so that particles come from where the
  hand with the torch is shown. It destroys the entities of effects with `bDestroyWhenFinished` when all below them is
  over too. Nothing moves in paused frames.
- `FParticleRenderer` draws each system with one instanced call, among the blended meshes by the distance of its middle;
  the particles of a translucent one are sorted, those of an additive one need not be. There is no depth test: the pixel
  shader reads the scene's depth, leaves out the samples (`gl_SampleMask`) that are behind something, and fades
  particles over their radius where they go into it. A texture with several samples needs another shader, hence
  `ParticleMultisampled.frag`. Pictures and ribbons write no depth, cast no shadow, and are not picked, outlined or in
  SSAO.
- `bLit` particles get their light at the corners of their picture (`ParticleLight.glsl`), as a ball that light goes through,
  with the shadows of all lights but without soft edges. `ShadowMap.glsl` and `LocalLights.glsl` are shared with meshes.
- Pictures: a texture cut into `ImageColumns` x `ImageRows`, one of them at random or all of them over a particle's life.
  `builtin:Smoke` has 2 x 2 puffs (`Core/ParticleImages.h`), which make smoke, dust and, additive, fire; without a
  texture it is a soft dot.
- Cost, on the development machine: 10,000 particles take 1 ms of a frame in Release, 100,000 6 to 13 ms, most of it for
  sorting and copying them.
- Tests: `TestParticles.cpp` (trails too), `Physics/TestParticleCollisions.cpp`, `Graphics/TestParticleRendering.cpp`
  (pixels), `Editor/TestParticlePreview.cpp`, `Scripting/Editor/TestEditorInstance.cpp` (the preview with physics), and a
  whole game in `Scripting/Runtime/TestGame.cpp`.

## Landscapes

- Ground is a grid of heights and of how much there is of each of four layers (`Core/Landscape.h`), in tiles of 64 x 64
  squares, in a `.landscape` file of its own that `FLandscapeComponent` ("Landscape") names. The component has what the
  layers look like, so that one file can be grass in one scene and snow in another.
- An `FLandscape` never changes. Each edit makes another one that shares the tiles that are as before, and
  `FLandscapeLibrary::Replace` puts it in the place of the old one under the same id. Whoever makes something of the
  ground (buffers, shapes, a nav mesh) keeps the pointer that it was made of and compares: that is how they find out
  what has changed, tile by tile, and why undo costs little. Never make a tile that is not new.
- All ask the same triangles for the height (`GetLandscapeTileIndices`, `GetHeight`, `Raycast`, Jolt's height field,
  the nav mesh's tiles), or feet would sink in or float. Each square is cut from its corner at -X, -Z to the one at +X,
  +Z.
- Drawing (`FLandscapeRenderer`): a tile is a mesh like any other for `GatherDraws`, with levels of every second, fourth
  and so on sample, chosen by how far they are from the real ground, and a skirt around it that hides the gaps to its
  neighbours. Its pipelines have `GroundKey`, its set 1 is the look of all layers and its set 2 the tile's shares of them.
  `Landscape.frag` mixes the layers and gives an `FSurface` to `LightSurface` (`Lighting.glsl`), which is what every lit
  surface goes through. Texture coordinates come from the place along X and Z, so textures stretch on cliffs.
- Solid is ground with a Collider of the shape Mesh that names no mesh (`GetColliderLandscape`), for static bodies. Jolt
  makes the shape of the whole landscape again after an edit, so the editor does that once per stroke.
- Brushes (`Core/LandscapeTools.h`) work along a way of places, in the landscape's space. `Editor/LandscapeEditing.h` turns
  them from the world's, for the mouse (`FLandscapeSculptor`), the Landscape panel and the agents. Changes go through
  `FEditorSession::ChangeLandscape`, which undo knows, and are written when the scene is saved. `builtin:Landscape` is
  never changed: who edits it gets a file in `Landscapes`.
- Tests: `TestLandscape.cpp`, `Graphics/TestLandscapeRendering.cpp`, `Physics/TestLandscapeColliders.cpp`,
  `Navigation/TestLandscapeNavigation.cpp`, `Editor/TestLandscapeEditing.cpp`, and a whole game in
  `Scripting/Runtime/TestGame.cpp`.

## C++ gameplay

Games are written in C++ the way Unreal's are; C# scripts (see Scripting) remain an option. The playbook is the
`polygon-gameplay` skill.

- Classes: `UCLASS()` classes derive from `AActor` (an entity's behaviour) or `UActorComponent` (a reusable part of one),
  with `GENERATED_BODY()` first in the body and `#include "<Header>.generated.h"` as the header's last include.
  `UPROPERTY(EditAnywhere)` members are edited in the inspector and saved in scenes, `UPROPERTY(VisibleAnywhere)` ones
  are read live (`UWorld::GetLiveClasses`, the agent API's `RunningClasses`), and `UPROPERTY()` pointers to actors and
  components, and those in a `TArray`, become null when their object goes. Property types are `ObjectMacros.h`'s list; anything else is a compile
  error on the member's own line (`PP_CHECK_PROPERTY_TYPE` in the generated code). Unreal's names (`FVector`, `FRotator`,
  `FString`, `TSubclassOf`, `TObjectPtr`, `Cast`, `IsValid`) are in `Gameplay/GameTypes.h` and `Object.h`, in metres
  with +Y up. `UCLASS(NotPlaceable)` classes, and those deriving from them unless they say `UCLASS(Placeable)`, are not
  offered for entities (`UClass::IsPlaceable`): the game mode, the controllers and the input component are made by
  the game itself.
- The header tool (`HeaderTool/`) reads the headers of a module and writes `<Header>.generated.h` (what
  `GENERATED_BODY` stands for) and `<Module>.gen.cpp` (each `StaticClass()`, its properties through
  `TGeneratedClass<T>`, and with `--game` the module's entry points). Its errors look like a compiler's and name the
  header and line; generated code carries `#line` so compile errors do too. It writes only files that change.
  `PP_GenerateClasses` (cmake/PPGameModule.cmake) runs it; the engine's own classes go through it as well.
- Scenes: an entity's Actor component (`FActorClassComponent`, reflected as "Actor") lists its classes, without A or U,
  with saved property values, in the format of the Script component's scripts (`EPropertyFlags::Native` tells the
  inspector and the agent API which kind a list holds). `UWorld` makes one actor per entity (a plain `AActor` without
  a class) and the components, gives them their saved values, and runs BeginPlay (all objects exist and have their
  values first), Tick/TickComponent, FixedTick, collision and trigger events, and EndPlay. It follows the scene:
  entities that appear, go or change classes are handled at the next update. The mouse on a button calls its actor's
  `OnClicked`, `OnPressed`, `OnReleased`, `OnHovered` and `OnUnhovered` before the player's input is processed. They are
  `TMulticastDelegate`s (`Delegate.h`: `AddDynamic`, `AddWeakLambda`), whose bindings end with the object they were added
  for. `SpawnActor`, `SpawnPrefab` (`FPrefabSpawner`), traces, overlaps, sounds, assets, input and `QuitGame` go through
  `FWorldDesc`.
- Game framework, after Unreal's: `Project.json`'s `GameMode` names an `AGameModeBase` class, which the world makes in
  its first update, after the scene's objects have their values and before any begins to play. It makes the player's
  controller (`PlayerControllerClass`) and `PostLogin` gives it a pawn: a scene pawn with `bAutoPossessPlayer`, else one
  of `DefaultPawnClass` (`ADefaultPawn`, which flies and is a camera) at the first `APlayerStart`, facing its yaw. Without
  a `GameMode` nothing is made for the player, so scenes without one play as before. `Possess` gives a player
  controller's pawn a `UInputComponent` and calls `SetupPlayerInputComponent`. Every frame before the actors tick,
  `APlayerController::TickPlayerInput` calls the pawn's bindings (not after `APawn::DisableInput`, which menus use) and
  then its own, turns the control rotation with
  Unreal's signs (positive yaw input turns right, positive pitch input looks down; pitch stays within 89 degrees), turns
  the pawn (`bUseControllerRotationYaw` and its sisters), and makes the camera of its view target (the pawn, or the first
  entity below it with a Camera) the scene's active camera (`FScene::SetActiveCamera`), turned with the control rotation
  when `bCameraUsesControlRotation` (not one on a spring arm: `USpringArmComponent`, on an entity between the pawn and
  the camera, turns with the controller and puts the camera `TargetArmLength` behind it, nearer when a trace from it
  hits something). The renderer and the audio listener look through `FScene::FindViewCamera`. After the controllers,
  the world asks for the mouse (`FWorldDesc::CaptureMouse`) unless the player's controller has `bShowMouseCursor`, and
  `FGameplayHost` passes that to the loop (`FEngineLoop::SetWantsMouseCapture`), which the Player and the editor read.
  `Project.json`'s `Input` (`Actions` and `Axes` of key names that `FKey::FromName` knows; axes have a `Scale`, and the
  mouse's are pixels per frame) is the world's `FPlayerInput`; the editor reads it and `GameMode` again at each play.
  `ACharacter`'s `UCharacterMovementComponent` turns movement input into its Character component's `Move` and jumps from
  the ground. `FTimerManager` (`GetWorld()->GetTimerManager()`) calls what is due after the ticks, and `SetLifeSpan` uses
  it; `FMath` and `FRandomStream` are Unreal's math helpers.
- Levels: `UWorld::OpenLevel` and `RestartLevel` play another scene, or this one anew, from the next frame on (see
  Changing scenes and saving), and EndPlay says `EEndPlayReason::LevelTransition`. Each scene has a `UWorld` of its own;
  only the `UGameInstance` stays, which `Project.json`'s `GameInstance` names. `FGameplayHost` keeps it and the first
  `UWorld` calls its `Init`; it goes when the game ends (when play stops, in the editor), always before the module is
  unloaded. A world clears the instance's `UPROPERTY` pointers to its objects when it ends. A scene's World Settings
  (`FWorldSettingsComponent`, on any entity) name a game mode in place of the project's, or `None` for a menu, which
  needs no player.
- Save games: `UWorld::SaveGameToSlot` saves every `UPROPERTY` of a `USaveGame` that is not `Transient`, lists too
  (`TArray`, in a `UPROPERTY()` without a specifier that shows it, since the inspector has no lists), and
  `LoadGameFromSlot<T>` makes one again. Entities and pointers are not saved.
- Pausing: `UWorld::SetGamePaused` and C#'s `Application.IsPaused` set one flag, `FEngineLoop::SetPaused`, which counts
  from the next frame on. A paused frame has `OnBeginFrame` and `OnPausedUpdate` of every system and nothing else, so a
  system that does not know of pausing (physics) waits by itself. `UWorld` follows the scene, delivers button events and
  processes input in both kinds of frames (`RunFrame`); while paused only ticks with `bTickEvenWhenPaused` and bindings
  with `bExecuteWhenPaused` are called, and timers, `GetTimeSeconds` and the control rotation stand still. A key that
  comes up in a frame its binding skips (paused, or `DisableInput`) is owed: its `IE_Released` is called once input is
  processed again. The editor's pause is another thing: it does not tick the loop at all.
- Game modules: a game's code is a library of its own (`PP_AddGameModule`, `Binaries/<Name>.dll`/`.so`/`.dylib`,
  `GetGameModulePath`) with its own copy of the engine's static libraries; the program exports nothing, and the module
  only its two entry points (an exported symbol list on macOS, a version script on Linux: otherwise macOS shares the
  weak symbols of the engine's code between the two and never unloads the module). The module gets
  what a process has one of from the program (`FGameModuleHost`: the type id table, the log, the assert handler), so
  never add other process-wide state to Core or Gameplay without passing it the same way. C++ types are known by
  `FTypeIds`, one table per process, so components match across images; classes are compared by name, never by address
  or RTTI, since each image has its own copy of the engine's `UClass`es. Nothing a module made may outlive it:
  `FGameplayHost` ends the world and removes the module's component pools (`FRegistry::RemoveForeignComponents`)
  before unloading. A module records the engine build id (`EngineBuildId.h`, a hash of the shared sources and
  compile settings) and a program with another one refuses it.
- Hosts and sessions: `FGameplayHost` holds the loaded module and the class registry and outlives play sessions; the
  editor's loads copies (so the next build can write the file) and the Player loads in place. `FGameplaySessionSystem`
  runs one session's `UWorld`; `AddGameSessionSystems` adds it after physics and audio and before C# scripts. C++ is
  never replaced while it runs: code compiled while playing is loaded when play stops (`FEditorGameplay`).
- Compiling: the engine's build writes `GameBuild.json` (the CMake program, the generator: on MSVC the Visual Studio
  generator of the toolset, since the editor runs without a developer prompt) and `PolygonPounder.cmake` (which a game's
  CMakeLists.txt includes as `PP_ENGINE`) next to the Editor. `MakeGameBuildCommands` configures
  `Intermediate/<Debug-hash>` and builds it; `FCodeBuild` runs the commands one after the other with the C# build last.
  MSBuild ignores header changes under AppData (the system's temporary folder too), so `PP_AddGameModule` warns there
  and the end to end tests keep their projects in the build folder (`PP_TEST_GAMES_DIR`). Paths in `GameBuild.json`
  are this machine's: a packaged engine install is on the roadmap.
- Projects: `Project.json`'s `GameModule` names the module, and the template (`EProjectLanguage::Cpp`, the default)
  writes `CMakeLists.txt`, `Source/<Name>GameModeBase.h/.cpp` (the game mode Project.json names, whose default pawn
  flies from the scene's Player Start), `Source/Spinner.h/.cpp` and a cube that runs it. New classes come from `CreateGameplayClass`
  (Tools > New C++ Class..., the agent API's `CreateClass`), which first prepares a project without C++ code
  (`AddGameModuleToProject`). Exports copy the module, not `Source`, `Intermediate`, `Binaries` or the CMakeLists.txt,
  and a game without `ScriptAssemblies` gets and needs no .NET.
- Tests: `Tests/Gameplay` (classes in `Tests/Gameplay/Classes`, `WorldFixture.h`; `TestGameFramework.cpp` for game
  modes, controllers, pawns and characters), `Tests/GameModules` (loading,
  replacing and refusing modules), `Tests/Editor/TestEditorGameplay.cpp`, and the end to end
  `Tests/Scripting/Editor/TestCppGame.cpp`, which compiles a template project with the real compiler, plays it, changes
  it while it plays, and runs the exported game.

## Blueprints

- A class can also be made of nodes, after Unreal's Blueprints: a `.blueprint` file (`Gameplay/Blueprint.h` has the format)
  that names its parent, other defaults for the parent's properties, variables, and a graph of what happens when. Its
  class is named after the file, so no two files of a project may share a name, nor a file and a C++ class. It is a
  `UClass` like any other (`FBlueprintClass`): in the Actor component, as a game mode or pawn, for `SpawnActor` and in the
  editor nothing needs to know the difference. It derives from an actor, a component, the game instance or another
  Blueprint (`CanBlueprintsDeriveFrom`); C++ cannot derive from it.
- Graphs are compiled to indices when they are loaded (`FBlueprintClass::Compile`, `FCompiledNode`) and then interpreted
  (`FBlueprintInstance`), so a project of Blueprints alone needs no compiler, and its exports carry the files as they are.
  `UObject` has an `IBlueprintInstance`, and each native event calls it after the C++ of its own. A child's event takes
  the place of its parent's, whom a Call Parent node asks; variables and what nodes remember are per class (`FLayer`).
- Nodes are in `BlueprintNodes.cpp`: a new one is one entry with its pins, settings, tooltip and a function. The Blueprint
  Editor, its menu, the agents' `ListBlueprintNodes` and the compiler have it from there. Pure ones run when their
  outputs are asked for, once per step; those that take time call `Continue` and are updated each frame.
- What is wrong with a node, such as a variable that is gone, is no reason not to load: the node and all after it do nothing,
  and the problem is logged, shown at the node, and a warning to agents. A loop without an end is ended
  (`MaxSteps`), so that a graph can neither hang nor crash the editor. Keep it that way: graphs are data.
- C++ gives Blueprints what it marks: `UFUNCTION(BlueprintCallable)` and `BlueprintPure` become nodes,
  `BlueprintImplementableEvent` ones are written by the header tool and run the Blueprint's event, and
  `UPROPERTY(BlueprintReadOnly)` or `BlueprintReadWrite` (also `VisibleAnywhere`, `EditAnywhere`) ones are variables.
  Parameters are those of `ValueType.h` (`FValueType`), which also says what converts to what.
- Loading: `FGameplayHost::LoadBlueprints` after the game's module, parents before children. The classes go and come again
  as a whole, so nobody keeps a `UClass` of theirs (`FEditorGameplay::GetClassesVersion` says when), and never while a
  game plays: what is saved meanwhile is loaded when it stops, as with C++.
- Saving: Save Variables and Load Variables keep the Blueprint's own variables in a slot (`SaveBlueprintToSlot`).
- The editor: `Editor/BlueprintDocument.h` is all that is done to a Blueprint, without a window, and `FBlueprintEditor` the
  window over it. Names are changed in all that uses them (`RenameBlueprintVariable`).
- Tests: `Gameplay/TestBlueprint.cpp` (files and classes), `TestBlueprintNodes.cpp`, `TestBlueprintEvents.cpp` (with a C++
  parent, `Classes/TestBlueprints.h`; `BlueprintFixture.h`), `Editor/TestBlueprintDocument.cpp`, `TestBlueprintEditor.cpp`,
  `TestEditorGameplay.cpp`, `TestAgentApi.cpp`, and a whole game, exported, in `Scripting/Editor/TestEditorInstance.cpp`.

## User interface

- A game's interface is made of entities, after Unreal's UMG: `FWidgetComponent` (a canvas panel's slot: anchors,
  position, size, alignment) gives an entity a rectangle, and `FImageComponent`, `FProgressBarComponent` and
  `FTextBlockComponent` fill it, each over the one before. The Transform means nothing to them. Rectangles are laid out
  against the closest widget above, or the screen, in widget units: pixels where the screen's shortest side has 1080,
  scaled with it elsewhere (`GetWidgetScale`). Y points down. `LayoutWidgets` (`Core/WidgetLayout.h`) gives them in the
  order they are drawn, which is the scene file's and the Outliner's, parents before children; `FindWidgetAt` is the
  widget at a point. Everything that asks where a widget is uses these two, so what is drawn and what is clicked agree.
- Widgets in the world: `EWidgetSpace::World` makes the point of the screen where the widget's entity is take the place
  of the rectangle above it, for a name or a health bar over a character. They keep their size, whatever the distance,
  up to `MaxDrawDistance`. `LayoutWidgets` needs the view for them (`FCameraView`, by default `FScene::GetCameraView`,
  so clicks and drawing must be given the same one) and puts them first, the farthest before the others, under all that
  is on the screen. `FWidgetRect::Depth` is their entity's depth: `FWidgetRenderer` tests every quad against the scene's
  depth buffer, with 0 for what nothing hides (`bHideBehindObjects` off, widgets on the screen). Games' clicks know no
  depth buffer, so a button in the world takes the mouse behind a wall too; `FRenderer::Pick` does hide them.
- Progress bars: `FProgressBarComponent` is the filled part of one (`Percent` from 0 to 1, Unreal's fill types, a
  border), and the entity's Image what it fills. `GetProgressBarFill` says where it is and which part of its texture shows
  there: the texture covers the whole bar and is uncovered, not stretched, as Unreal's masked fill. The border is in
  whole pixels, so it is as wide on every side.
- Buttons: `FButtonComponent` makes a widget one, with a colour for its Image in each state, as Unreal's button styles.
  `FWidgetInput` (`Core/WidgetInput.h`) turns the mouse into events once per frame (hovered, unhovered, pressed, released,
  clicked: down and up on the same button) and keeps `State`. The button under the cursor is the widget `FindWidgetAt`
  finds, or the closest one above it with a Button, so what covers a button keeps the mouse from it; a disabled button
  takes the mouse and has no events. `FGameInputSystem` (see Input) runs it at the start of a frame
  (`FSystem::OnBeginFrame`, before the fixed updates), without a cursor while the game has the mouse captured, and gives
  the game's code an input without the left button from a press on a button until it is let go of, so that a click is no
  shot too. `UWorld` and `FScriptHost` deliver the events in their next update, once per `GetUpdateCount`.
- Buttons without a mouse: while a button with `bDefaultFocus` can be seen on the screen, that is an open menu, and the
  directional pad, the left stick, the arrow keys, the bottom face button, Enter and Space are its, not the game's. One of
  its buttons is chosen at a time (`Focused`), beginning there, and what happens to it is what would under the mouse, with
  the same events and state. It has to be asked for, or any button on a game's screen would take the arrow keys from the
  game. `FindNext` is where a direction leads. Buttons that something covers in their middle are left out, so a dialog
  with an image over the menu keeps the keys to itself. The mouse has the buttons from when it moves 8 pixels or presses
  until a key does something. Without a screen size there are no menus: agents call `SetInput` first.
- Cursor positions need a screen: `FInputState::GetScreenSize` is the window's, and in the editor the viewport's image
  (`FEditor::UpdateGameInput`, `CropScreen`), or what the agent API's `SetInput` says.
- `FFont` (`Core/Font.h`) reads TTF and OTF files and makes a signed distance field per glyph on first use, in one
  1024 x 1024 atlas per font, so one image is sharp at every size; a full atlas leaves further glyphs out, with a
  warning. `LayoutText` (`Core/TextLayout.h`) takes UTF-8 and does lines, wrapping, justification and kerning, left to
  right only: no shaping for scripts that need it. `InvalidFontId` is the engine's font.
- `FWidgetRenderer` draws all of them as instanced rectangles in batches per texture, after the tonemap: colours and image
  files look as authored on sRGB and UNORM targets alike (textures are read through an RGBA8_UNORM view, and the shader
  linearises for sRGB targets). `GetAtlasVersion` tells it when to copy an atlas again. `FRenderer::Render` draws it in
  every view, also without a camera (a menu scene needs none, `HasScreenWidgets`), unless `FRenderView::bDrawWidgets` is
  false.
- Tests: `TestFont.cpp`, `TestTextLayout.cpp`, `TestWidgetLayout.cpp`, `TestWidgetInput.cpp` (no GPU),
  `Graphics/TestWidgetRenderer.cpp`, which checks pixels on a 270 pixel target, where a pixel is four units, and menus
  that are clicked in whole games in `TestGame.cpp` (C#) and `TestCppGame.cpp` (C++).

## Scripting

- `FScriptHost` starts .NET once per process through hostfxr (the runtime can never be unloaded) and allows one host
  at a time. The engine assembly loads into the default load context; game script assemblies load into a collectible
  `ScriptLoadContext` that resolves the engine assembly from the default context. Script assemblies are read into
  memory (with their .pdb), so their files stay free to be rebuilt while the game runs.
- Hot reload: `FScriptHost::ReloadAssemblies(Scene)` syncs the scripts, captures every instance's script field values,
  frees the instances without OnDestroy, unloads the context and loads the same paths again, then recreates each
  instance (saved entry values for fields the old class lacked, then the captured values) and calls `OnReloaded`
  instead of OnStart. Private fields start from their initializers. Everything that can hold a script type must let
  go before the unload (`UnloadScriptAssemblies` in `Bridge.cs`: instances, the type table, the field cache);
  `GetNumUnloadingScriptContexts` reports old contexts something still keeps alive, and the tests require 0.
- `FScriptHost::GetLiveScripts(Scene, Entity)` reads what an entity's running scripts hold now (each live instance's
  class and current field values, through `CaptureScriptFields`), for tools that watch a game play.
- Native and managed code meet only through two function tables: `FScriptNativeApi`/`FScriptManagedApi`
  (`Scripting/ScriptNativeApi.h`) and their C# twins `NativeApi` and `ManagedApi`. They must match field for field;
  change both sides and bump both `CurrentVersion`s together. Strings cross as UTF-8 plus length. Entities cross as
  64-bit handles with the index offset by one, so 0 (and C#'s `default(Entity)`) is the null entity.
- Every `[UnmanagedCallersOnly]` entry point in `Bridge.cs` catches all exceptions: an exception escaping into native
  code kills the process. Script exceptions are logged with class, entity and event, and the script keeps running.
- C# component classes are generated by `PolygonPounderBindGen` from the reflected types, never written by hand, so
  reflecting a component is all it takes to script it. They are sealed classes, not structs, because C# rejects
  `entity.Transform.Position = x` through a struct returned by value (CS1612). `Entity` stays a readonly struct;
  `Script.Entity` returns it by `ref readonly` so `Entity.Name = "x"` works inside scripts.
- Games get C# classes for their own components the same way: a small generator executable registers the engine's
  types and the game's, then returns `RunScriptBindingTool(Types, argc, argv)`; `PP_AddScriptBindings` (cmake/PPDotNet.cmake)
  runs it with `--namespace <Game>` and the game's script project compiles the output. Only types the engine does not
  register are written, matched by C++ type (`ComponentTypeId`, `FEnumInfo::TypeId`), so a game type reusing an engine
  C# name is an error. Generated code uses the public `PolygonPounder.Bindings.ComponentAccess` and
  `ComponentType.Find`/`FindProperty`. The test game (`Tests/Scripting/TestGameTypes.h`, generator `Tests/BindGen`)
  covers this, and its `TestPlayer` component is how `ApiCoverage` reaches string properties.
- An entity runs several scripts: `FScriptComponent::Scripts` lists `FScriptEntry`s (class name plus saved fields), one
  instance each, and they receive every event in list order. Lifecycle per instance: OnStart (in the first update or
  fixed update after it is created; all of an entity's new instances exist before any starts), OnFixedUpdate, OnUpdate,
  and OnDestroy at the start of the update after the entity, the component or its entry goes away. When the list
  changes, each entry keeps the first unclaimed instance of its class, so removing or reordering scripts does not
  restart the others. Unknown or unusable classes are reported once and retried after `LoadAssembly`. C# edits the list
  with `Entity.AddScript`/`RemoveScript`, reads it with `ScriptClasses`, and finds running scripts with `GetScript<T>`
  (the bridge tracks each entity's live scripts).
- Script fields: public non-readonly fields and public get/set properties of a script class whose type is bool, int,
  uint, float, Vector2/3/4, Quaternion, string, Entity or Asset (`Internal/ScriptFields.cs` finds them). Their saved
  values live in `FScriptEntry::Fields` (`FScriptField`: a name plus an `FDynamicValue`, a variant whose
  alternative is its type) and are copied into each new instance before OnStart; a value whose field is missing or
  retyped is skipped with a warning. `FScriptHost::DescribeScript` lists a class's fields with defaults (for an
  editor). Scene files store them with explicit types (see `SceneSerializer.h`), so entity fields are remapped and
  asset fields saved as paths like any property. The C# binding generator skips `Scripts` properties (the script list).
- Physics from scripts: the C# `Physics` class (Raycast and OverlapSphere, both with a layer mask, AddForce/AddImpulse/
  AddTorque/AddAngularImpulse, Gravity) works through the host's `IPhysicsWorld` (`FScriptHostDesc::Physics`, `SetPhysics`).
  `FScriptHost::FixedUpdate` delivers each new physics step's collision events once, after starting new scripts and
  before OnFixedUpdate: OnCollisionEnter/Exit (with a `Collision` that says where and how hard, or only the other
  entity), or OnTriggerEnter/Exit when either entity is a trigger, and OnJointBroken, on the scripts of
  both entities. Add the script system after the physics system so events arrive in the same fixed update.
- Buttons: `FScriptHost::Update` passes the events of `SetWidgetInput`'s buttons, after starting new scripts and before
  OnUpdate, to the scripts of the button's entity and then of every entity above it (OnButtonClicked, OnButtonPressed,
  OnButtonReleased, OnButtonHovered, OnButtonUnhovered, with the button's entity), so a menu's script hears of all its
  buttons. Events about another entity, these and the collisions, go through `CallScriptWithEntity`.
- Animation events go the same way, as OnAnimationEvent with the event's name and the model's entity
  (`CallScriptWithText`).
- A host outlives play sessions (the runtime starts once): `FScriptSessionSystem` runs one session's scripts, connects
  the host to what the session has (`FScriptSessionDesc`: physics, audio, input, buttons), and when destroyed runs every
  OnDestroy and disconnects it. Add it after the systems of those so `FEngineLoop` destroys it first. Given the loop it
  runs in, it also makes C#'s
  `Application.Quit` call `FEngineLoop::RequestQuit` (`FScriptHost::SetLoop`); whoever drives the loop checks
  `IsQuitRequested` after each tick: `FGame` reports it to the Player, which exits, and the editor stops playing (`Step`
  then answers with `Quit`). Without a loop Quit returns false and logs a warning.
- Components have what scripts do with them besides setting properties as extension methods, such as
  `AnimationPlayerExtensions.Play`, since their classes are generated.
- Programs that ship scripting call `PP_CopyEngineAssembly` (cmake/PPDotNet.cmake): it copies the engine's managed
  assembly into a `Managed` folder next to the executable, found at run time through `GetExecutablePath()`
  (Platform/ExecutablePath.h), never through a build path. Only tests use `PP_MANAGED_DIR`.
- Scenes from scripts: `Scene.Load`, `Scene.Restart` and `Scene.Path` (see Changing scenes and saving). Scripts get
  OnDestroy when their scene ends. The host and its assemblies stay, so static members are what a C# game keeps between
  scenes; the editor loads the assemblies anew for the next play (`IEditorScripting::OnPlayStarting`), so that each
  game starts with fresh ones.
- Saving from scripts: the C# `SaveGame` class saves an object of a class of the game's (`Internal/SaveData.cs` says
  what it may hold and throws for the rest). It must not cache anything about those types, in the engine or in
  `System.Text.Json`, or the script assemblies could not be unloaded: it uses only the JSON reader and writer.
- Pausing from scripts: in a paused frame the host runs `UpdatePaused`, the same as `Update` with `OnPausedUpdate` in place
  of `OnUpdate`; `Time.TotalTime` stands still and `Time.UnpausedTime` does not (see Pausing under C++ gameplay).
- Audio from scripts: the C# `Audio` class (Play/Stop/Pause/Resume an entity's AudioSource, IsPlaying, IsPaused,
  GetPlaybackPosition, PlayOneShot/PlayOneShotAt, GetDuration, MasterVolume) works through the host's `IAudioEngine`
  (`FScriptHostDesc::Audio`, `SetAudio`). Sounds are `Asset`s of type Sound, loaded with `Assets.Load`.
- Scripting tests run in their own executable (`PolygonPounderScriptingTests`) because the runtime outlives every
  test; the LeakSanitizer suppressions (`PP_AddSanitizerDefaults`) cover only the runtime's and the Vulkan driver's own
  modules. `TestScripts.ApiCoverage` exercises the
  whole C# API: extend it whenever the API grows.
- The managed projects must never reference NuGet packages (offline builds).

## Materials

- A mesh has either the values and maps of its MeshRenderer (`Mesh.frag`), or with `Material` a `.material` file made in
  the Material Editor, after Unreal's: a graph of nodes, or a child of another material with other values for its
  parameters. `Core/Material.h` has what games know of them and the format of children, `Editor/MaterialGraph.h` graphs
  and theirs. `CustomData` are four numbers per mesh that a graph can ask for, as it can for `BaseColor` (Object Color):
  meshes that differ in those only are still drawn together.
- The editor compiles graphs, games never do. `MakeMaterialSource` (`Editor/MaterialShader.h`) writes GLSL around the
  engine's own shader code, which is embedded in the program (`GetMaterialIncludes`), and `FMaterialCompiler` runs
  glslangValidator on it, whose path is `GameBuild.json`'s `ShaderCompiler`. The result is in the project's
  `Intermediate/Materials`, which exports take along and games load (`MakeCompiledMaterialSource`). It is used only while
  the graph's code (`SourceId`) and the engine's shaders (`GetMaterialInterfaceId`) are what it was compiled with.
- Numbers and textures of a graph are in a buffer and bindings, not in its code, unless a property is `bCompiledIn`: so
  changing them takes no compiling, and a material and all its children share one program (`FMaterialLibrary`), whose
  number is the upper part of a pipeline's key (`ProgramKeyShift`).
- A new node is one entry in `MaterialGraph.cpp`: inputs, outputs with their code, properties. The Material Editor, its
  menu, the agents' `ListMaterialNodes` and the compile test, which compiles each node once, have it from there.
- Shaders: `Mesh.frag` and `MaterialColor.glsl` must do the same with a surface, and so must `AlphaTest.frag`,
  `Pick.frag` and `OutlineMask.frag` with `MaterialAlpha.glsl`. Solid materials need no shader in passes that write only
  depth. Others are drawn there with `Surface.vert`, which has all that a graph may ask for. Set 1 of a material is its
  numbers 0 (std140, 64 `vec4`), its textures from binding 16 and a sampler at 32. Whoever changes what those shaders
  read changes the interface's id by it, and materials are compiled again.
- What moves with time does so with `FRenderer::SetTime`: the game's seconds, which stand still while it is
  paused; the editor's are its own.
- A material that cannot be used is shown in a colour that nobody overlooks, and the log says why. One that changes on
  disk, or whose parent does, changes in the scene (`FEditorMaterials::Refresh`, `ReloadMaterial`), under the same id.
- Loading has needs: a material's file names textures, which `FAssetManager::SetNeedLister` tells `FLevelLoader`, so that
  they are read in the background too and are there when the material's finisher runs.
- Windows that edit a file derive from `FAssetEditor`, which has what they all do: opening, saving, the question about
  unsaved changes, undo (`TEditHistory`), and files that change on disk. `FEditor::AssetEditors` lists them, and
  `NewFileKinds` in `ContentBrowser.cpp` the files that can be made. Each edits a document (`FMaterialDocument`) through
  functions without a window (`Editor/MaterialDocument.h`). The canvas only says what the user wants (`FGraphActions`);
  its owner changes the graph. `FGraphMenu` is the list of nodes with a search field, `FFileChooser` a field for a file.
- Tests: `TestMaterial.cpp`, `Editor/TestMaterialGraph.cpp`, `TestMaterialCompiler.cpp` (real compiler, `PP_SHADER_COMPILER`),
  `TestMaterialRendering.cpp` (pixels), `TestMaterialDocument.cpp`, `TestNodeGraph.cpp` (the canvas, without a GPU),
  `TestMaterialEditor.cpp`, and a whole game, exported, in `Scripting/Editor/TestEditorInstance.cpp`.

## Physics

- Jolt is hidden behind the `FPhysicsWorld` pimpl in `Engine/Source/Physics`; no Jolt header may appear in a public
  header or outside that directory. Jolt is built with RTTI and exceptions enabled to match the engine.
- A collider by itself is a static body, as in Unreal; a RigidBody or a Character makes it move. Below an entity with one
  of those it is a part of that body (`GetColliderRole`, `FindBodyAbove` in `Core/PhysicsTypes.h`), unless it has a
  RigidBody of its own: a body of several shapes is several entities, and needs no collider on its own entity. Triggers
  below a body, and colliders on a bone (BoneAttachment), follow it instead: they have a kinematic body of their own
  that never meets the body above, nor each other (`FBodyFacts::AreFamily`).
- A body with parts is a Jolt compound whose sub shapes' user data is the part (`FBodyFacts::FindPart`), for friction and
  restitution (`CombineMaterials`), rays (`FRaycastHit::Collider`) and events. A part without a shape is left out, with a
  warning. A character walks with its own collider only (Jolt's sweep knows no compounds); its parts are in the body
  that stands for it in the rest of the world.
- Gameplay only edits `FRigidBodyComponent` / `FCharacterComponent` / `FColliderComponent`. `FPhysicsWorld::Step`
  creates, rebuilds and destroys bodies to match the scene, so never talk to Jolt directly.
- Dynamic bodies write their world pose back to the transform (in the parent's space for children) and their velocities
  to the component. Editing the transform of a dynamic body teleports it; editing a kinematic body's transform drives it
  as a moving platform; assigning a different velocity to a dynamic body applies it.
- Colliders made from a mesh: `ConvexHull` (any body) and `Mesh` (its triangles; static and kinematic bodies, a
  dynamic one gets the hull with a warning) use the collider's `MeshId`, else the mesh the entity's MeshRenderer draws.
  Geometry comes by id from `FPhysicsWorldDesc::Meshes`, which `AddGameSessionSystems` connects to
  `FRenderer::GetMeshGeometry` (the renderer keeps positions and indices in main memory for it), so physics does not
  depend on graphics. A shape is made once per mesh, kind and mirrored axes, and scaled by a `ScaledShape` around it.
  A collider whose shape cannot be made leaves its entity without a body, logs why once, and is tried again when the
  collider or the body type changes (`Shapeless`).
- What else needs colliders' surfaces (navigation) asks `MakeColliderSurfaceSource` (`Physics/ColliderSurfaces.h`),
  which makes the shapes as `FPhysicsWorld` does (`ColliderShapes.h`, private). Jolt gives triangles of leaf shapes only:
  collect those of scaled, moved or compound ones first (`CollectTransformedShapes`), as is done there.
- Bodies made of triangles, the ground of landscapes too, have Jolt's `mEnhancedInternalEdgeRemoval`, or what rolls over
  them would bump into the edges between triangles that lie flat next to each other.
- Triangles are solid from the front only, for bodies, rays and overlaps. Dynamic bodies use Jolt's linear cast, which
  sweeps the ones that move by most of their size in a step, or they would end up behind a surface. It needs shapes
  with some thickness, so flat hulls get `MinHalfSize`, as thin boxes do.
- Jolt reports contacts per pair of sub shapes (each triangle of a mesh); `FContactListener` turns them into one Begin
  and one End per pair of entities. Jolt also removes the contacts of bodies that fall asleep; those pairs are kept as
  resting, without an End, until one of them wakes and the contact does not come back.
- Layers: `FColliderComponent::Layers` (default layer 0) and `CollidesWith` (default all) are bit masks, and two bodies
  meet, triggers included, when each is in a layer the other collides with. They are a body's Jolt collision group
  (`FLayerFilter`), so changing them keeps the body. `Raycast` and `OverlapSphere` take a mask that is tested against
  `Layers` only. A body has one set of them, its first collider's. Properties that are such sets have `EPropertyFlags::Bits`, which the inspector shows as a list to tick.
- Joints: `FJointComponent` holds the body of its entity, or of the closest parent with one (so child entities give a
  body several joints), to another entity's body or the world. `FJointSet` (`Physics/Joints.h`, private to the module
  like `JoltConversions.h`) keeps a Jolt constraint per joint. The bodies' pose when a joint is first simulated is its
  zero: its frames are kept while `FPlacement` (type, anchors, axis, entities, scales) stays the same, also when a body
  is made again. Limits, springs and motors change in place. Jolt's first body is the connected one. A joint without a
  body to hold says why once (`Problem`). Joined bodies do not collide unless `bCollideConnected`
  (`FContactListener::OnContactValidate`).
- Joints break after a step in which they had to hold more than `BreakForce` (newtons) or `BreakTorque` (newton metres),
  from the impulses Jolt needed for them, motors not counted (`FJointSet::BreakOverloaded`). `bBroken` says so, and
  setting it to false joins the bodies as they are then. Both bodies' actors and scripts hear of it once.
- Characters: `FCharacterComponent` takes the place of a rigid body. `FCharacter` (`Physics/Character.h`, private to
  the module) wraps a Jolt `CharacterVirtual`, which finds the way around obstacles, and decides the velocity itself:
  Jolt does not report what collisions leave of it. On the ground that is the ground's velocity plus `Walk`, a
  horizontal velocity that follows `Move` and is turned along the slope; in the air gravity and `AirAcceleration`
  change it; without gravity it flies. It leaves the ground only when pushed up by more than gravity. Characters move
  before `System.Update`, with the velocities the other bodies will have in it; `Settle` follows sinking ground after.
- A character's inner body, kinematic, stands for it in the rest of the world (rays, triggers, joints, bodies that
  bounce off it), and its user data is the `FCharacter`; all other bodies have 0 there. What the character runs into
  is not in the simulation's contacts, so it tells `FContactListener` itself (`OnCharacterTouch`). Dynamic bodies and
  other characters only stop it, kinematic bodies and its ground move it (`CanPush`), and it pushes dynamic bodies in
  `PushBodies`, once per step, because Jolt's own impulses add up within a step. A new collider shape is put on the
  character in place, for crouching, without events.
- Bodies at rest sleep, and Jolt does not wake them when what holds them up goes away: whatever moves, removes or
  adds a body, or changes what it collides with, from outside the simulation has to call `WakeAround`.
- `DecomposeMatrix` takes the signs of a mirrored entity's scale from its own transform, so that body rotations are the
  ones in the scene.
- Collision events (`GetCollisionEvents`) are valid until the next `Step`; `GetStepCount` tells consumers whether they
  are new. A Begin says where the bodies met, the normal from B to A, how fast they came together there, and the impulse,
  which is an estimate of what the solver will need (`MeasureImpact`): the listener is called before it has solved
  anything. Triggers have no impulse.
- Other modules use physics only through `IPhysicsWorld` (`Core/PhysicsTypes.h`, with `FRaycastHit` and
  `FCollisionEvent`), which `FPhysicsWorld` implements, so nothing but the game depends on the optional physics module.
- Tests in `Tests/Physics` (`PhysicsFixture.h`; `TestMeshColliders.cpp` for shapes made from meshes) run on the calling
  thread (`NumWorkerThreads = 0`) for determinism, except one thread-pool test.

## Navigation

- An entity with a NavMeshBounds component (`FNavMeshBoundsComponent`) asks for a nav mesh in its box, as Unreal's volume
  does, for characters of one radius, height, slope and step. All boxes of a scene make one nav mesh; the first says
  whom it is for. It is made from what characters bump into: every static collider (`IsStaticCollider`) that is no
  trigger and has `bAffectsNavigation`, never from meshes that are only drawn. What moves is not in it.
- Recast and Detour are hidden in `Engine/Source/Navigation`: no header of theirs in a public one or elsewhere. The
  module knows neither physics nor graphics; it gets colliders' surfaces from an `FColliderSurfaceSource`, which
  `MakeNavigationSystem` (`Runtime/GameSystems.h`) connects. Others use it through `INavigationSystem`
  (`Core/NavigationTypes.h`): the world, C# scripts, the editor.
- A nav mesh is tiles (`BuildNavMeshTile`) of 96 cells, a cell being a third of the character's radius. Colliders without
  dents are full columns of cells, or there would be ground inside of them; mesh colliders are their triangles. A tile
  only depends on what is in it and in its border, and counts heights from a zero that all tiles share: neighbours must
  agree about the ground where they meet, or no way leads across.
- `Update` compares each entity's collider and place with what the nav mesh was made of, five times a second, and makes
  the tiles anew that changed, a few per frame; `GetBuildCount` grows, and whoever follows a path looks for it again. A
  scene's first nav mesh, and one whose boxes changed, is made at once, on several threads. `UpdateNow` leaves nothing for
  later. A nav mesh is never saved.
- Points may be beside the nav mesh, up to `DefaultNavigationExtent`. A goal that cannot be reached gives a partial path
  to where it gets closest. Searches share memory: one thread only.
- `AAIController` follows paths with the movement input a player would give, so what a character can do does not depend
  on who controls it. The rules are in its header. It steps around other characters by itself (`AvoidCharacters`), as
  they are not in the nav mesh. `APawn::AIControllerClass` names the class of a pawn's own controller, which the world
  makes when the pawn begins to play and which goes with it; controllers that the game made itself stay.
- Tests: `Tests/Navigation` (`NavigationFixture.h`; `TestAIController.cpp` plays characters with physics),
  `Physics/TestColliderSurfaces.cpp`, `Graphics/TestOverlay.cpp`, and whole games in `Scripting/Runtime/TestGame.cpp`
  (C#) and `TestCppGame.cpp` (C++). Whatever walks has to arrive at 10 frames per second as well as at 60.

## Input

- `FInputState` (`Platform/Input.h`) is everything a player holds in a frame, whoever sets it: the window, the editor for the
  game that plays in it (`Follow`, `CropScreen`), agents (`SetInput`), tests. Nothing else in the engine asks GLFW.
- Gamepads: `FWindow::PollEvents` reads them once a frame while the window has the focus, which they have none of their
  own of. `ApplyGlfwGamepads` makes one gamepad of all that are connected, names buttons by where they are, turns the
  sticks' up positive, and leaves out what is near their rest: a round dead zone, from whose edge values grow evenly.
  Triggers are axes and buttons (down at 0.3, up again at 0.2). GLFW knows the layouts of gamepads by a list of its own;
  other joysticks are left out. `IsUsingGamepad` says what the player had in hand last. GLFW cannot make them vibrate.
- C++ games name what is on a gamepad as Unreal does (`FKey`: `Gamepad_FaceButton_Bottom`, `Gamepad_LeftX`), C# ones as
  the engine (`GamepadButton.FaceBottom`, `Input.LeftStick`); those enums' order must match `EGamepadButton`'s and
  `EGamepadAxis`'s. A stick is held where the mouse moves: what it turns takes the time into account
  (`APawn::AddControllerYawRate`, with degrees per second as the mapping's scale).
- `FGameInputSystem` (`Runtime/GameInput.h`) stands between the player and a play session: what the user interface takes,
  a click on a button or the keys of an open menu, goes up for the game's code, and is not its again before it was let go
  of. The game's code reads the system's input, never the window's.
- C# games capture the mouse with `Input.IsMouseCaptured`. The world of C++ gameplay asks for the mouse, or not, in every
  frame (`FEngineLoop::SetWantsMouseCapture`), so the script host says again what scripts have said, after it.
- Tests: `TestInput.cpp` (GLFW's gamepads by their states, without a device), `TestPlatform.cpp` (asks the system),
  `Gameplay/TestPlayerInput.cpp`, `TestWidgetInput.cpp`, and `Scripting/Runtime/TestGameInput.cpp`.

## Audio

- miniaudio is hidden behind the `FAudioEngine` pimpl; no miniaudio header may appear in a public header or outside
  `Engine/Source/Audio`. It is compiled once, as C, in `Engine/ThirdParty/Miniaudio/MiniaudioImpl.c` (with stb_vorbis
  for Ogg). Its `MA_NO_*` definitions are PUBLIC on `PolygonPounderMiniaudio` because they change struct layouts:
  every translation unit that includes `miniaudio.h` must see the same set.
- Sounds are decoded fully into memory (`FSoundId`s are never reused). Each voice is an `ma_sound` over an
  `ma_audio_buffer_ref` into that memory, so any number of voices can share one sound. Files longer than
  `FAudioEngineDesc::StreamSeconds` stay encoded, and each of their voices has a decoder that runs on the audio thread:
  it reads from memory, never from a file.
- Groups (`ESoundGroup`: effects, music, voice, interface) have a volume each, which is multiplied into their voices'
  (`UpdateVolume`). Volumes last from scene to scene and survive `Reset`; the editor sets them to 1 when a game starts
  (`FEditorDesc::PlayStarting`).
- Reverb: voices that are spatial and have `bReverb` go through one node of the mixer (`FRoom`), which passes them on and
  adds the echoes of the room that the listener is in (`FReverb`, a feedback delay network, no miniaudio in it;
  `GetReverbAt` mixes the `FReverbZoneComponent` boxes, the smallest over the others). The node runs on the audio thread
  and gets its settings through atomics. Without a zone it copies samples exactly, which the tests rely on.
- Output modes: `Device` (audio thread), `Manual` (`bUseDevice = false`; the caller pulls the mix with `RenderFrames`,
  which is how every audio test works, deterministically), `Silent` (no device could be opened; `Update` consumes the
  mix in real time so sounds still finish). The null backend is compiled out so a missing device is detected.
- Gameplay edits `FAudioSourceComponent` and calls `Play`/`Stop`/`SetPaused` on the engine; `Update` does the rest.
  `bPlayOnStart` fires once per component instance. `EAudioAttenuation::None` maps to the inverse curve with zero
  rolloff, because miniaudio's own "none" model also disables panning.
- While the game is paused (`Update`'s `bGamePaused`), voices wait unless their source has `bPlayWhenPaused` or they are
  2D one-shots. That is separate from a source's own `SetPaused`: `IsPlaying` stays true. Only `UpdateRunning` starts and
  stops a voice's `ma_sound`.
- Spatial sounds are gain smoothed over 8 ms by miniaudio: tests render a warm-up block before measuring levels.
- Other modules use audio only through `IAudioEngine` (`Core/AudioTypes.h`), which `FAudioEngine` implements, so
  nothing but the game depends on the optional audio module.
- The engine remembers which sources it has started by entity handle, and handles repeat between scenes: call
  `Reset` whenever the scene given to `Update` changes, or the new scene's `bPlayOnStart` sources stay silent.

## Editor

- `FEditorSession` is the document: one scene, its file, the selection, the modified flag and the undo history. Every
  scene change the editor makes goes through a session function (create, destroy, duplicate, instantiate a prefab,
  reparent, group, rename, set a world matrix, add/remove components, new/open/save), so the agent control API can hook
  in there later. The inspector edits property values in place and calls `MarkModified("Edit <Component>")`.
  Duplicating saves the subtree as a prefab and loads it again, so references inside the copy point into the copy.
- Several entities can be selected (`GetSelectedEntities`, in the order they were chosen; `GetSelection` is the last
  one, whose values and gizmo are shown). What moves, copies or deletes them works on `GetSelectedRoots`, those that are
  below no other selected one, or a child would move twice, and is one undo step. A group (Ctrl+G, `GroupEntities`) is an
  entity without components of its own above them, and Shift+G takes it away. `Editor/SelectionTools.h` has what needs
  their meshes too (`GroupSelection`, `SnapSelectionToFloor`, `FindEntitiesInBox`) and how the gizmo moves them all
  (`FollowGizmo`).
- Undo is snapshot based: after each recorded step the session keeps the scene as a document saved with raw asset ids
  (valid for the run, so assets without a path survive), and undo/redo load a snapshot into a new scene. Entity
  handles therefore change on undo; the selection is carried over by document index (`SaveScene`'s `OutEntities`).
  One-call edits record a step at once. Gesture edits (`SetWorldMatrix`, `RenameEntity`, `MarkModified`) stay
  uncommitted until `Commit`, which `FEditor::Frame` calls once no ImGui item is active and the gizmo is released, so
  a drag is one step. A commit that leaves the scene as it was records nothing. `IsModified` compares the current
  state with the saved one, so undoing back to it clears the flag. History is capped at `MaxUndoSteps` and cleared
  by New and Open. Snapshots cost a full serialisation per step; switch to deltas if scenes outgrow that.
- The editor looks and is laid out like Unreal's, and its panels have Unreal's names: the Outliner (the entity tree)
  top right with the Details panel (the inspector) below it, the Content Browser and the Output Log along the bottom,
  the viewport in the middle with Place Actors left of it, and the main toolbar (Save, Compile, and icon buttons to
  play, pause, step and stop) below the menus. `Editor/EditorStyle.h` gives ImGui Unreal's dark greys with a blue accent, and the
  engine's font, Roboto. The dock space is named after the
  default layout's version (`EditorLayout.5`): change the name with the layout, or ini files keep the old one.
- Place Actors (`Editor/PlaceActors.h`) offers the engine's entities by Unreal's categories (an empty actor, a camera, a
  player start, lights, the built-in shapes with colliders, effects from fire to rain, trigger volumes, an ambient sound, the widgets of a user
  interface) and every placeable actor class under All Classes (`GetPlaceableActors`), each a prefab document (`MakePlaceableDocument`). A click places
  one where the middle of the viewport looks, a drag where it is dropped, with a ring there meanwhile; prefab and model
  files dragged from the Content Browser onto the viewport are placed the same way. `PlaceDocument` moves the document's
  roots to the point as one undo step ("Place Cube"). The point (`FViewportPanel::GetPlacement`) is on the surface of the
  scene's meshes that the camera's ray meets, else where it meets the plane y = 0, within 100 m, else in front of the
  camera (`FEditorCamera::GetGroundPoint`). `Lift` makes things stand on it; on walls and ceilings
  (`FViewportPanel::Place`) they are moved out until their box touches the surface. Widgets go to that point of the
  screen instead (`FPlacementOffset`).
- Panels (`Editor/EditorPanels.h`) draw one ImGui window each and change the scene only through the session; tree
  edits are collected while drawing and applied afterwards. Drag and drop payloads: `PP_ENTITY` (an `FEntity`),
  `PP_ASSET` (a project relative path) and `PP_PLACE_ACTOR` (a prefab document as text). The inspector is driven
  entirely by reflection, so a registered component needs no editor code; transient properties are shown read-only.
  Rotations show as Unreal's pitch, yaw and roll (`EditorInputRotation`, `FRotator`'s angles around X, Y and Z), and
  the angles set there are kept in ImGui's state storage while the rotation stays the one they make, so a drag past
  90 degrees goes on as it started. An asset that is part of a file and a bone (`EPropertyFlags::Bone`) have an arrow
  after them with a list to choose from (`ChooseText`), which is asked for only while it is open.
- With several entities selected, the Details panel shows the components they all have with the last one's values, and
  colours the names of those that differ. It draws and edits the last one, and `ApplyPropertyChange`
  (`Editor/PropertyEdits.h`) gives the others what changed and no more: one number of a vector, one bit, one field of a
  script, so that setting the height of ten lamps leaves them where they stand.
- The Outliner selects with ImGui's multi-select: Ctrl adds, Shift takes all between. Its rows are in an id scope of
  their own, since ImGui clears a selection when the keyboard leaves its scope, which a click on the panel would do.
- The Content Browser (`Editor/ContentBrowser.h`) reads its folder again once a second and draws only the tiles in
  sight. `FThumbnails` (`Editor/Thumbnails.h`) makes their pictures: files are read on up to four threads, into plain
  data and with textures made smaller (`RegisterMeshAndTextureAssets` with a target of its own), and then drawn, one per
  frame, by a renderer that is made for one picture (some 10 ms) and thrown away, or the GPU's memory would fill with
  whatever is in the folder. It draws nothing while a game plays or a button is held. What the engine logs meanwhile is
  dropped (`FThumbnails::IsWorking`): it is said when somebody uses the file. A new kind of file gets a line in
  `FileKinds`, and a picture in `FThumbnails::HasPicture` and `Read`.
- The viewport renders the scene with `FEditorCamera` (a camera that is not in the scene) through `FRenderView` into a
  texture of the panel's size, sRGB when the frame is sRGB. Its controls are Unreal's: the right button looks around
  and flies with WASD, Q and E (`Look`, `Fly`; the wheel sets the speed), Alt and the left button orbit, Alt and the
  right dolly, the middle button pans, the wheel zooms.
- `FEditor` owns the type registry, the project's `FAssetManager`, a renderer, the UI context and the session, and routes
  `FLog` into its log panel while it exists (warnings and errors also go to stderr). The default dock layout is
  built with ImGui's DockBuilder when the ini file has none. New, Open and Quit confirm before unsaved changes are lost;
  closing the window is a quit request (`FWindow::CancelClose`).
- Viewport input: the scene image is not an ImGui item, because ImGuizmo only starts a drag when no item is hovered.
  Camera drags are tracked by the panel (`EDragMode`) and last while their button is held; while the camera flies
  (`IsFlying`) the keyboard is the camera's, not the gizmo's or the game's (`WantsGameInput`). A left click picks only
  when it is not on a gizmo handle or the toolbar; Ctrl and Shift add to the selection, and dragging from it draws a box
  that selects the meshes and icons whose middle is inside. The gizmo (`FTransformGizmo`, the only code that talks to ImGuizmo)
  edits the selection's world matrix, which `FEditorSession::SetWorldMatrix` turns back into a local transform
  (`FTransformComponent::FromMatrix`; shear from non-uniformly scaled parents is dropped). The selection and its
  descendants are outlined, F frames their meshes (`FRenderer::GetWorldBounds`), and End puts them on what is below.
- Prefabs are saved from the Outliner (Save as Prefab... in an entity's menu) or the File menu, through
  `FEditorSession::SavePrefab`: the entity with all below it, standing at the origin, at its own height if it is a root,
  so that copies are where they are put. The entity becomes the first instance. Files are asked for in
  one way (`FEditor::RequestFile`, `EFileRequest`), whatever they are for.
- Instances of prefabs (see Scenes and prefabs) are blue in the Outliner and have a Prefab menu there and buttons in the
  Details panel: open the prefab, apply the instance's changes to it, revert them, or unlink. What an instance changes is
  blue in the Details panel, with an R to have the prefab's again (`FEditorSession::GetPrefabChanges`, `RevertToPrefab`).
  Applying writes the file and is an undo step all the same: undo writes the file as it was, unless something else has
  changed it since (`FPrefabChange`). Whatever changes a prefab makes the scene anew from a document, so entity handles
  change as on undo. The editor looks once a second whether files of prefabs changed (`RefreshPrefabs`), not while a game
  plays or a drag goes on. Opening a prefab from its instance remembers the scene for the toolbar's Back button
  (`FEditor::OpenPrefab`, `GoBack`), and a prefab without lights is lit for editing (`FRenderView::bWorkLight`).
- The Animation panel (`Editor/AnimationPanel.h`) shows the selected player's or layer's animation along a timeline, plays
  it without touching the scene (`FAnimationPanel::UpdatePoses` poses it at a time of the panel's own), and edits its
  events, which are saved at once (`SaveAnimationEventsOf`) and are in no undo history. `Editor/Timeline.h` has the
  times, the head and the marks that the mouse drags, for any panel with a timeline.
- The Landscape panel (`Editor/LandscapePanel.h`, behind Place Actors) has the tools that change the ground, as Unreal's
  landscape mode: while one is chosen and the panel shows, the left button in the viewport sculpts or paints
  (`FViewportPanel::Sculpt`) instead of selecting, Shift does the opposite, [ and ] change the brush and Escape ends it.
  A stroke is a gesture, so one undo step, and nothing but the picture follows the ground until it is over.
- Of the panels that share a place, the one that is drawn first in `FEditor::Frame` is in front in the default layout,
  but for the very last one of all, which has the keyboard.
- The nav mesh in the viewport: P and the Nav Mesh button show it, as in Unreal, and so does selecting an entity with a
  NavMeshBounds. The editor has a navigation system of its own (`FEditorDesc::Navigation`, `GetNavigation`), which follows
  the scene while it is shown or asked (`UpdateNow`); a game that plays has another one.
- A `String` property with `EPropertyFlags::SceneFile` takes a scene or prefab file dropped from the Content Browser.
- Lights in the viewport (`Editor/EntityVisuals.h`): each has an icon in its colour, which a click selects, and the selected
  one shows what it reaches: circles around a point light, a spot light's two cones, an arrow the way the sun shines.
  Particle systems, fog and streamed scenes have icons too; a selected particle system shows the shape its particles
  come from, and a streamed scene how near the camera has to come. Not through the scene's
  own camera, which shows what the game does.
- Particle systems play while the scene is edited (`Editor/ParticlePreview.h`), which leaves no trace in the document.
  The effect that the selection belongs to plays also when it waits for the game, and again when it is over. No time
  passes between agent commands, so `Screenshot` shows them as they are after its `ParticleSeconds`
  (`ShowParticlesAfter`).
- Widgets in the viewport: it draws the user interface over the scene as a game window of its shape would (the UI button
  hides it, to reach what it covers), a click selects the widget at a point before any mesh, and dragging moves it
  (`FWidgetComponent::Position`, one undo step). Only widgets in the world have a gizmo, which moves their entity, and
  the mouse does not drag them; only the selected widget gets a frame. Whatever holds an edit open until a drag ends
  belongs in `FEditor::IsGestureActive`.
- Play mode runs `FEditorDesc::PlaySystems` (a factory filling an `FEngineLoop`) on the edited scene itself, so the
  panels show and edit it live; `FEditorSession::BeginPlay`/`EndPlay` stop recording history and restore the pre-play
  snapshot afterwards. When the game opens another scene, that one plays in the document's place (`ReplacePlayScene`,
  and `RestartPlayScene` for the edited one, as it was at Play, saved or not) until Stop brings the edited one back;
  `FEditor::GetPlayScenePath` says which one it is. The loop is destroyed (systems newest first, `FEngineLoop`'s
  guarantee) before the scene is restored, so systems clean up in their destructors. The editor library depends on no
  optional module: `FEditorInstance` supplies the systems, `AddGameSessionSystems` (`Runtime/GameSystems.h`), the same
  ones an exported game (`FGame`) runs, so a game plays alike in both; the audio engine lives as long as the editor
  because sound assets load through it, and each session resets it. Files cannot be saved, opened or created while
  playing. The viewport can look through the scene's own camera (`SetUseSceneCamera`); its tools are off then. Play
  focuses the viewport and, once the game has a camera to look through, or at once when the scene has widgets,
  switches to it (Stop restores the earlier choice). The game then has the mouse as in Unreal
  (`FEditor::WantsMouseCapture`, which the app passes to `FWindow::SetCursorCaptured`, and ImGui ignores the mouse):
  while playing unpaused, through the scene camera, with the game asking for it. Shift+F1, pausing and the window
  losing focus free it, and a click in the viewport gives it back.
- Projects: `Project.json` at the project root (`Core/Project.h`) names the start scene, the loading scene, the game's C++ module and its
  script assemblies, as project relative paths, and how the game's window opens (`Window`: Title, Width, Height, Fullscreen,
  Resizable; `FProjectWindow`, which the editor ignores), the game's picture (`Icon`, by default the project's `Icon.png`)
  and what exports leave out (`ExportIgnore`); it loads forgivingly, like scene files. Fullscreen covers the
  primary monitor at its current resolution (`FWindow::SetFullscreen`); windows are created hidden and shown once set
  up, so a fullscreen window never appears as a window first and test windows stay hidden. The editor app opens the
  start scene when no `--scene` is given, loads the C++ module (`FEditor::SetGameModule`), starts one script host for its
  whole run if the project has scripts (`FEditorInstance`, `EditorHost/`,
  tears play, host, editor and audio down in that order), loads the assemblies, and adds an `FScriptSessionSystem` to
  play mode. `FEditorInstance` hides the optional modules behind a pimpl: their `PP_EDITOR_WITH_*` definitions are
  private to the library, so nothing that includes its header can see a different class layout. An assembly that does
  not exist yet is loaded by the first reload after it appears (`FScriptHost::IsAssemblyLoaded` tells the two apart), so
  a new project's scripts run after their first build.
- Project Settings (Edit > Project Settings..., `Editor/ProjectSettingsPanel.h`) is Unreal's window for `Project.json`.
  Whoever adds a setting adds its row there. Each change is saved as soon as it is made, a text once the user is done
  typing, through `FProjectSettings` (`Editor/ProjectSettings.h`), the file's document with an undo history of its own:
  Ctrl+Z is the settings' while the window has the keyboard, and never the scene's. People and agents write the file
  too, so it is read again when it changes on disk, and only what was changed here is written into it
  (`ApplyProjectChanges`): never save an `FProject` over a file that exists. What `LoadProject` would warn of is refused.
  Whoever uses a setting outside of play mode, which reads the file at each start, hears of changes through
  `FEditorDesc::ProjectChanged`. Tests press the window's items by their ids (`ImGui::ActivateItemByID`,
  `Tests/Editor/TestProjectSettings.cpp`), which needs no scanning with the mouse.
- New projects: `CreateProjectFromTemplate` (`Core/ProjectTemplate.h`) writes Project.json, a start scene (a Player
  Start for C++ or a camera for C#, sun, solid ground, a cube that turns), the game's code (C++: CMakeLists.txt, the game
  mode and `Source/Spinner.h/.cpp`; C#: a script project with `Spin.cs`) and a .gitignore into a new or empty folder; the name (`CheckProjectName`, PascalCase) names
  the module, or the scripts' namespace and assembly. `Editor --project DIR --new-project NAME [--csharp]` runs it
  unless DIR already has a Project.json, so an MCP client's command line can always carry
  it. Script projects find the engine's assembly through the `PPEngineAssembly` MSBuild property
  (`ScriptEngineAssemblyProperty`), never a path written into the project.
- Scripting in the editor goes through `IEditorScripting` (`Editor/EditorScripting.h`, set with `SetScripting`), which
  the app implements over its host, so the editor library still depends on no optional module. `FEditorGameplay`
  implements it for the C++ classes of Actor components (`GetGameplay`), which the inspector uses for lists with
  `EPropertyFlags::Native`. The inspector lists a
  script's fields from `DescribeScript` (cached until a reload, never asked while the class name is typed): saved
  values, the class's own (dimmed), and stale saved values (`GetScriptFieldRows`). Scripts reload on Ctrl+R and when
  an `FFileWatcher` sees an assembly settle after a change (polled once a second); while playing, the running
  scripts are replaced, otherwise an empty scene is passed so nothing in the edited scene starts.
- Compiling: Compile (Ctrl+B, the toolbar's button, Tools > Compile) builds the C++ module (`FEditorDesc::GameBuild`,
  see C++ gameplay) and then the C# project, and Reload Code (Ctrl+R) loads both again. `Project.json`'s
  `ScriptProject` names the game's C# project; the app gives the editor `dotnet
  msbuild <project> -restore -nologo -verbosity:minimal -clp:NoSummary -p:PPEngineAssembly=<Managed folder's
  PolygonPounder.Scripting.dll>` as its build command (`SetScriptBuild`; `dotnet build` repeats every diagnostic in a
  summary whatever the logger parameters say). The commands run in the background (`FCodeBuild` over `FProcess`), each
  output line is logged under Build at the verbosity `ClassifyBuildLine` gives it (MSVC, GCC, Clang, MSBuild, CMake and
  the header tool), and the code is reloaded when they exit with 0; on a failure the code stays as it was. A reload resets the app's file watcher, so the build's new assemblies are not reloaded twice. The
  inspector's "..." button picks a script class from `FScriptHost::GetScriptClasses` (`ListScriptClasses` in the
  managed table).
- File dialogs: `FEditor::SetFileDialogs` takes the dialogs that choose scene files (the app passes
  `Ui/FileDialog.h`'s, with the window as parent; `Ui/FileDialog.cpp` is the only code that talks to
  nativefiledialog-extended). They block, so the editor shows them after the frame is drawn (`RunFileDialog`).
  Without them (offscreen, tests), or when one fails (no portal), Open and Save As ask for a typed path. Tests drive
  the flows with fake dialogs; the real ones cannot be tested automatically.
- Game export: `ExportGame` (`Core/GameExport.h`) makes a folder that runs the game without the editor: the `Player`
  app's folder (its libraries and Managed folder, not its .pdb; the executable renamed after the project), Project.json
  without `ScriptProject`, the project's content, its compiled C++ module and its built script assemblies. Content is
  every file but hidden ones, the editor's `Editor.ini`, its `Saved` and `Intermediate` folders (but the compiled materials in there), the C# project's sources and bin/obj, the
  output folder or any other earlier export, and what Project.json's `ExportIgnore` names (`*.psd`, `Textures/Drafts`:
  names anywhere, or paths, of files and folders). It checks everything first (a usable name, the start scene, built
  assemblies, no clashes with the player's files) and only writes into a new or empty folder or one an earlier export
  wrote: `PolygonPounderExport.json` lists that export's files, which the next one removes, so nothing else in the
  folder is ever deleted. The editor gets the Player's path through `FEditorDesc::PlayerExecutable` (the app:
  `Player/Player` next to it, which the build puts there) and exports from File > Export Game... (a folder dialog, or
  a typed path), the agent API's `ExportGame` and `Editor --export OUT` (which compiles the code first). It exports
  the files on disk and warns when the scene has unsaved changes.
- What an exported game brings along, so that players install nothing: the licences (see Dependencies), and, if it has C#
  scripts, a `DotNet` folder with the runtime of the machine that exports (`FEditorDesc::DotNetRoot`, by default
  `FindDotNetRoot`), laid out like an installed one, some 77 MB. `ExportGame` copies the framework that
  `ChooseDotNetVersion` finds for the engine assembly's `.runtimeconfig.json`, the newest hostfxr, and Microsoft's
  licence and notices, without which it may not be passed on; it warns if there is none. The Player runs that .NET when
  the folder is there (`FGameDesc::DotNetRoot`). hostfxr looks for frameworks in the folder it is in itself, so nothing
  else has to be told of it.
- The game's icon: the Player gives it to its window (`FWindowDesc::Icon`; macOS and Wayland have none on windows), and
  after an export `FEditor` puts it into the executable (`SetExecutableIcon`, Windows only) under the resource name that
  GLFW looks for. The Player itself must have no resource of that name in another language, or there would be two.
- Game input: the game reads an `FInputState` that follows the window (`FEditor::UpdateGameInput`, with the viewport's
  image as the game's screen) only while `FEditor::WantsGameInput()` (playing, viewport focused, the camera not flying, and the game has the mouse unless it shows the cursor); the viewport's own
  keys are off while playing, and ImGui's keyboard navigation in it while the game has the keys, or the arrow keys and
  Space would press the viewport's buttons.
- The clipboard holds prefab text: `CopyEntity` writes the subtree with asset paths (so it pastes into other scenes,
  editors and text files) and `Paste` loads it next to the selection as one undo step. Ctrl+C/X/V/D (copy, cut,
  paste, duplicate) are global shortcuts unless a text field is typed in; Delete works in the hierarchy and viewport.
- Agent API (`Editor/AgentApi.h`, playbook in the `polygon-editor-agent` skill): JSON requests `{ "Command", "Args",
  "Id" }` answered with `{ "Ok", "Result" | "Error", "Warnings" }`. Commands read the scene (`GetScene`, `GetEntity`,
  `ListComponentTypes`, `GetLog`), edit it through the session (each editing command runs in an `FEditorSession` edit
  group, so it is one undo step), open and save files, play and `Step`, take screenshots, hold keys for the game
  (`SetInput`), save prefabs (`SavePrefab`) and change them through their instances (`ApplyPrefab`, `RevertPrefab`, `BreakPrefabLink`), list what is in a model file (`DescribeModel`), set the events of its animations (`SetAnimationEvents`), find ways over the nav mesh (`FindPath`), make and shape the ground (`CreateLandscape`, `EditLandscape`, `DescribeLandscape`), make materials (`SaveMaterial`, `GetMaterial`, `ListMaterialNodes`) and Blueprints (`SaveBlueprint`, `GetBlueprint`, `ListBlueprintNodes`), create, compile and describe classes (`CreateClass`, `Compile`, `ListClasses`, `DescribeClass`,
  `ReloadCode`), and export the game (`ExportGame`). Component values are the scene file
  format, read and written by `FSceneSerializer::LoadComponents`/`SaveComponents` with entity references as strings:
  `"#index.generation"` handles or paths of names. `Help` returns every command with a JSON schema of its arguments. The
  Editor app serves it with `--mcp`, `--agent` (one request per line on standard input, responses on standard output,
  logs on standard error) or `--agent-commands FILE`. Add commands with a test in `TestAgentApi.cpp`; those about one
  kind of file are in a file of their own (`AgentMaterialCommands.cpp`, `AgentBlueprintCommands.cpp`), with what reads arguments in `AgentArguments.h`. The end to end
  test (`Tests/Scripting/Editor/TestFallingBlocks.cpp`) makes the FallingBlocks sample from an empty folder with the
  sample's scripts and agent commands (`Build.json`), requires the saved scene to equal the sample's, and plays it;
  change the sample, its `Build.json` and its scene together. `TestCppGame.cpp` does the same for a C++ game.
  `FEditorInstanceDesc::bKeepBuildServers = false` keeps builds from leaving MSBuild nodes or the compiler server
  running after a test.
- The agents' game input: `SetInput` sets `FEditor::GetGameInput` directly, keys, mouse and gamepad (its `MouseOver` puts the cursor on a widget,
  on a screen of `ScreenSize`, or of a screenshot's size), and `RunPlayFrames` starts a new input frame after each
  frame, so a key that goes down is pressed in exactly one frame. Key names (`LexToString`/`LexFromString` in
  `Platform/Input.h`) are the C# `Key` enum's.
- MCP (`Editor/McpServer.h`): `FMcpServer` serves the agent API as a Model Context Protocol server, JSON-RPC 2.0 one
  message per line. It answers initialize (versions in `ProtocolVersions`, newest first), ping, tools/list (one tool
  per agent command, its argument schema as the input schema) and tools/call (the response as JSON text, `isError`
  when it failed, and a Screenshot's PNG as image content). Standard output carries nothing else: logs go to
  standard error.
- Tests: session, camera, log and content browser tests need no GPU; panels and the gizmo are driven headless through
  an ImGui context without a renderer (`Tests/Editor/HeadlessImGui.h`), with mouse events queued one per frame;
  `TestEditor.cpp` renders real editor frames and clicks and drags in them (picking, gizmo, camera), checking layout,
  pixels and validation.

## Skills

- `polygon-code-style` - naming and formatting rules
- `polygon-testing` - how to write and run tests
- `polygon-add-component` - adding an ECS component end to end
- `polygon-scripting` - extending the C# scripting API and writing script tests
- `polygon-editor-agent` - building and checking scenes through the editor's agent API, and adding commands
- `polygon-gameplay` - writing a game's C++ classes and Blueprints, and extending the gameplay framework
