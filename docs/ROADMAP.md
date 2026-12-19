# Polygon Pounder roadmap

Legend: [x] done, [~] in progress, [ ] not started. Update this file with every change so any session can resume.

## Phase 1 - Foundation
- [x] Repo, CMake (C++20), warnings as errors, sanitizer option, pinned FetchContent dependencies
- [x] Core types, logging, assertion handler
- [x] ECS: entity handles with generations, sparse-set component pools, `ForEach`
- [x] Scene with name/transform/hierarchy, parenting, world matrices, recursive destroy
- [x] Fixed timestep clock
- [x] Unit tests (doctest), AGENTS.md, skills, `.clang-format`
- [x] Systems and engine loop (`FSystem`, `FEngineLoop`): fixed update + variable update
- [x] JSON (`FJson`, nlohmann/json 3.12.0, ordered keys, shortest floats, non-throwing parse with line/column errors)
- [x] Reflection: `FTypeRegistry` with enums, component types and typed properties (bool, ints, float, vectors, quat, string, enum, entity, asset), flags (colour, transient), type erased add/find/remove; every engine component registered by `RegisterEngineTypes`
- [x] CI (GitHub Actions) for Windows, macOS, Linux: Windows (`.github/workflows/windows.yml`, MSVC Debug and Debug + ASan, both test executables; graphics tests skip on the GPU-less runners); Linux (`.github/workflows/linux.yml`, GCC and Clang Debug + ASan/UBSan, graphics and swapchain tests run on lavapipe under Xvfb); macOS (`.github/workflows/macos.yml`, Apple Clang Debug + ASan/UBSan on MoltenVK, weekly and on demand because macOS minutes cost 10x on a private repo). Linux and macOS fail if the graphics tests skip

## Phase 2 - Platform and rendering core
- [x] Window and input via GLFW (`FWindow`, `FInputState`, `FApplication`); headless Null platform option for CI/containers
- [x] NVRHI + Vulkan device (`FVulkanContext`, `FRenderDevice`), validation layer integration, offscreen render + readback, tested on lavapipe
- [x] Swapchain with resize handling and frames in flight (tested under Xvfb)
- [x] Forward renderer (`FRenderer`) + `FRenderSystem`: camera, directional light, depth testing, meshes, per-object push constants
- [x] Procedural meshes (box, plane, sphere), `Samples/Showcase`
- [ ] Frame graph / multiple render passes
- [x] GLSL to embedded SPIR-V at build time (`PP_CompileShaders`)
- [ ] Engine shader library, shader permutations, HLSL (via DXC) support
- [x] Camera, directional light and mesh renderer components
- [x] Textures: image loading (stb), mip chains, repeat sampler, UV scale, base colour tint
- [x] Material parameters: metallic/roughness scalars with GGX Cook-Torrance direct lighting
- [x] Material maps: normal (tangent space, green up), metallic, roughness, occlusion and emissive maps on
  `FMeshRendererComponent`, with emissive colour and intensity; tangents on every mesh (`FMeshData::ComputeTangents`,
  split where mirrored UVs meet); data maps read through a linear view of typeless textures

## Phase 3 - Renderer features
- [x] FBX import with materials and textures: ufbx v0.24.0 reads FBX and OBJ files into one mesh asset (`ImportMeshFromMemory`; node transforms, axes and units converted to metres with +Y up, triangulation, missing normals computed, texture rows flipped, mirrored parts kept outward), loaded by the renderer as `EAssetType::Mesh`. Models also import as nodes, parts (one node's faces with one material, referenced as `Models/Ship.fbx#Hull`) and PBR materials with their base colour texture (`ImportModelFromMemory`, OBJ material libraries read from the project), and instantiate as prefabs (`LoadPrefabDocument`: an entity per node, a MeshRenderer per part) from the editor's hierarchy, the agent API and C# `Scene.Instantiate`. Materials bring every map (normal, metallic, roughness, occlusion, emissive, and emissive colour and intensity; an FBX texture replaces the value it is connected to, an OBJ's multiplies it; glossiness maps are skipped with a warning), and imported meshes get tangents. Images inside FBX files load as textures (`Models/Ship.fbx#Wood.png`), and instantiated models use them unless the file is where the model names it. One image used for several of the metallic, roughness and occlusion maps is read from the channels glTF and ORM textures have them in
- [x] PBR materials: metallic-roughness with normal, metallic, roughness, occlusion and emissive maps (see Phase 2), each data map read from a channel of its own (`ETextureChannel`), so packed ORM textures work
- [x] Transparency: `EAlphaMode` on `FMeshRendererComponent` (opaque, cutout with a cutoff, blended and sorted back to front) and double sided surfaces, in every pass (shadows, SSAO, picking, outlines), and from model files
- [ ] Transparency, later: sorting within a mesh or order independent blending, refraction, shadows that thin with alpha, cutouts that keep their coverage in small mips
- [x] IBL: Radiance .hdr loading (Poly Haven), SH9 diffuse irradiance, GGX prefiltered specular, analytic split-sum BRDF, sky background (`--hdr file.hdr` in the Showcase)
- [x] Soft shadow maps: directional light shadow map with PCSS contact-hardening penumbrae (cascades still to do)
- [x] SSAO: horizon based (GTAO style) with depth pre-pass, bilateral blur, multi-bounce and specular occlusion
- [x] HDR pipeline (RGBA16F scene buffer) with exposure, Reinhard and ACES tonemapping, sRGB output encode

## Phase 4 - Physics and audio
- [x] Physics: Jolt 5.3.0 behind `FPhysicsWorld`; rigid body + collider components (box, sphere, capsule), static/kinematic/dynamic, triggers, friction/restitution, forces and impulses, raycast and sphere overlap, collision begin/end events, hierarchy-aware write back
- [x] Physics: convex hull and triangle mesh colliders from any mesh asset or the mesh the entity draws, scaled and mirrored with it, one contact event per pair of entities, and fast bodies swept so they do not pass through thin surfaces
- [x] Physics: collision layers, 32 per collider as bit masks (`Layers`, `CollidesWith`) that can change while bodies live, for collisions, triggers, raycasts and overlaps, in the inspector and from C#; bodies at rest wake when what holds them changes, and still touch while they sleep
- [x] Physics: joints between bodies or to the world (`Joint`: fixed, ball, hinge, slider, distance) with limits, springs and motors, several per body through child entities, with the joint's angle or position readable by scripts
- [ ] Physics: joints that break, motors that go to a position, joints and colliders drawn in the editor's viewport
- [x] Physics: character controller (`Character`, in place of a `RigidBody`): walks on slopes and steps up to limits, slides along walls, jumps and falls, rides moving and turning platforms, pushes bodies with limited force, flies without gravity, crouches by changing its collider; with collision events, triggers, layers, joints, forces and impulses like other bodies, driven from C#
- [ ] Physics: compound colliders (several shapes on one body)
- [ ] Names for collision layers in `Project.json`, shown by the inspector and usable in scene files and scripts
- [x] Audio: miniaudio 0.11.26 behind `FAudioEngine`; WAV/FLAC/MP3/Ogg decoding, PCM sounds, audio source + listener components, 3D panning and distance attenuation (none/inverse/linear/exponential), volume, pitch, looping, play/stop/pause, one-shots, voice limit, master volume, device/manual/silent output modes, `FAudioSystem`
- [ ] Audio: Doppler (needs source/listener velocities), sound groups/buses (music vs effects volume), streaming of long music files, reverb/filters

## Phase 5 - Scripting
- [x] .NET 10 runtime host (`FScriptHost`, hostfxr, one runtime per process, collectible script load context) and versioned native/managed function tables with exception-safe entry points
- [x] Script component and lifecycle (OnStart, OnFixedUpdate, OnUpdate, OnDestroy), `FScriptSystem`, script time
- [x] C# API: Entity (name, hierarchy, world matrix, components, destroy), Scene (create, find, instantiate prefabs), Assets, Input, Time, Log; component classes generated from reflection by `PolygonPounderBindGen`
- [x] Tests: 20 native tests driving C# test scripts, including `ApiCoverage`, which checks the whole API from C#
- [x] Script fields: public fields and get/set properties (bool, int, uint, float, Vector2/3/4, Quaternion, string, Entity, Asset) stored on the Script component as typed values (`FScriptField`, `FDynamicValue`, `EPropertyType::ScriptFields`), saved in scenes and prefabs with entity remapping and asset paths, applied before OnStart, listed with defaults by `FScriptHost::DescribeScript`, `[AssetField]` for the asset type of empty asset fields
- [ ] Script fields, later: C# enum fields, opting private fields in with an attribute, pushing edits into running instances (live inspector)
- [x] Physics from scripts: C# `Physics` class (Raycast, OverlapSphere, forces, impulses, torques, Gravity) through `IPhysicsWorld`, and OnCollisionEnter/Exit and OnTriggerEnter/Exit callbacks delivered once per physics step
- [x] Audio from scripts: C# `Audio` class (play, stop, pause and resume an entity's AudioSource, its state and position, one-shots, sound durations, master volume) through `IAudioEngine`
- [ ] Collision callbacks with contact points and impulses
- [x] Several scripts per entity: the Script component lists `FScriptEntry`s (scene format version 2, with a migration from version 1), one instance each in list order, instances kept across list edits by class; C# `Entity.AddScript`/`RemoveScript`/`ScriptClasses`/`GetScript<T>`
- [x] C# bindings for components games register: `RunScriptBindingTool` and `PP_AddScriptBindings` generate a game's own components and enums into its namespace (engine types left out by C++ type, name clashes rejected), on the public `PolygonPounder.Bindings` support API; the test game's `TestPlayer` restores end-to-end coverage of string properties from C#
- [x] Script hot reload: `FScriptHost::ReloadAssemblies` reloads rebuilt assemblies (loaded from memory, so the files are not locked), restores script field values, calls `OnReloaded` instead of OnStart, and `GetNumUnloadingScriptContexts` detects old assemblies that leak
- [x] Hot reload in the editor: reloading when script assemblies change on disk (`FFileWatcher`), Ctrl+R, and building the script project with Ctrl+B
- [ ] Hot reload, later: carrying private state across a reload

## Phase 6 - Editor and export
- [x] Editor shell, viewport, gizmos, inspector, content browser. Done: Dear ImGui UI module (`FUiContext`, NVRHI `FImGuiRenderer`), renderer view override (`FRenderView`), editor library (`FEditorSession`, `FEditorCamera`, hierarchy, reflection driven inspector, viewport, content browser and log panels, `FEditor` with a docked layout and File New/Open/Save/Save As) and the `Editor` app with an offscreen `--screenshot` mode, click picking in the viewport (`FRenderer::Pick`) and move/rotate/scale gizmos (ImGuizmo, local or world space, Ctrl snaps), snapshot based undo/redo in the session (Edit menu, Ctrl+Z / Ctrl+Y, a gesture is one step), a selection outline and F framing the selection's meshes, cut/copy/paste/duplicate through the clipboard as prefab text, and play mode (Play/Pause/Step/Stop running physics and audio on the scene, restored on Stop; a scene camera view). C# scripts in play mode (a `Project.json` names the script assemblies; the engine's managed assembly ships next to the executable). Script fields listed in the inspector, hot reload on Ctrl+R and when assemblies change on disk, script input only while the game has the viewport's focus. Building the game's script project from the editor (Ctrl+B, `ScriptProject` in `Project.json`, output in the log, reload on success) and a picker listing the script classes. Native open and save dialogs (nativefiledialog-extended), falling back to typed paths
- [ ] Editor, later: multi-selection, dropping meshes and textures into the viewport, a recent files list, editing the script fields of running instances, an asset preview in the content browser
- [x] AI-agent control API for the editor (build a whole game, such as a falling-block puzzle, with no manual steps). Done: `FAgentApi`, JSON commands over the session (scene tree and entity values, create/set/remove/rename/reparent/duplicate/destroy, prefabs, selection, undo/redo, new/open/save, play/step/stop, screenshots through the editor or scene camera, script classes, fields, reload and build, the log), each edit one undo step (`FEditorSession` edit groups), entity references by handle or path, component values in the scene file format (`FSceneSerializer::LoadComponents`/`SaveComponents`); the Editor app's `--agent` (JSON lines over standard input and output) and `--agent-commands` modes; the `polygon-editor-agent` skill; an MCP server (`FMcpServer`, `Editor --mcp`: every command a tool, screenshots returned as images); simulated input while playing (`SetInput` holds keys and mouse buttons for the game, key names shared with C#); new projects from a template (`CreateProjectFromTemplate`, `Editor --new-project NAME`: project file, start scene, C# script project and a starter script; the editor passes the engine assembly to script builds and loads a new project's assemblies after their first build); live script field values while playing (`GetEntity`'s `RunningScripts`, `FScriptHost::GetLiveScripts`); the app's editor setup as the `EditorHost` library (`FEditorInstance`) so tests run what the app runs; FallingBlocks, an original falling-block puzzle made entirely through the API (`Samples/FallingBlocks`: a new project, C# scripts written with file tools, `Build.json` for the rest), which the end to end test (`Tests/Scripting/Editor`) makes again from an empty folder and plays with simulated keys
- [ ] Agent API, later: file commands (write a script, list the project's files) if an MCP client without its own file tools needs them
- [x] Scene/prefab serialization: `FSceneSerializer` JSON documents (format v1) for scenes and prefab subtrees; hierarchy and child order, entity reference remapping, asset references through `IAssetResolver` (raw ids without one), forgiving loads with entity/property specific warnings, file helpers
- [x] Asset manager (`FAssetManager`): project relative references with path escape protection, load once on demand, per type loaders installed by the renderer (sRGB textures, HDR or LDR environments, built-in cube/sphere/plane) and the audio engine (sounds)
- [ ] Asset manager: unloading/reference counting, hot reload (mesh files load through ufbx, see Phase 3)
- [ ] Prefab instances that keep a link to their prefab and store only overrides
- [x] Game export (runtime-only executable). Done: the runtime library (`FGame`: a project's start scene with physics, audio, C# scripts and the renderer; `AddGameSessionSystems`, shared with the editor's play mode), the `Player` app (plays a project, or the game in its own folder; offscreen screenshots for tests), and `ExportGame` (`Core/GameExport.h`: the player renamed after the project with its libraries and Managed folder, Project.json, the content and built script assemblies; a manifest so exporting again replaces only the earlier export's files) from File > Export Game... (a folder dialog), the agent API (`ExportGame`) and `Editor --export OUT`; FallingBlocks exported and run is pixel identical to the Player on its project. Exported games open no console window on Windows (the Player is a windowed application that attaches the terminal it is started from), end with C#'s `Application.Quit` (`FEngineLoop::RequestQuit`; in the editor it stops play mode), and open the window Project.json's `Window` describes (title, size, fullscreen at the monitor's resolution, resizable)
- [ ] Game export, later: a self-contained .NET runtime so players need no .NET install, an export ignore list, window control from C# (fullscreen toggle, title, size), an icon for the executable
- [ ] All-features test scene covering every component and the scripting API

## Phase 7 - What complete games still need
In the order to do them. The open items above are improvements to what exists; these are whole features that are missing.
- [ ] In-game text and UI: fonts, text, images and buttons over the scene and in it, laid out for any window size, as components that the editor and game code (C++ and C#) use like any other
- [ ] Animation: skinned meshes, skeletons and clips from model files, playing and blending them, from game code too
- [ ] Point and spot lights, with shadows
- [ ] Changing the scene from game code (a level, a menu) and saving a game's progress where the system keeps such files
- [ ] Input: gamepads, and locking and hiding the mouse cursor from game code
- [ ] Rendering of larger scenes: culling what is off screen, instancing, shadow cascades, anti-aliasing
- [ ] Release builds of the engine and the player, built and tested in CI
- [ ] Particles
- [ ] Navigation: finding ways through a scene for characters

## Phase 8 - An engine like Unreal
The direction since December 2026: games are written in C++ like Unreal's, in an editor that works like Unreal's. C#
scripts stay as an option; units stay metres with +Y up; there are no Blueprints.
- [x] C++ gameplay: `UCLASS`/`UPROPERTY` classes deriving from `AActor` and `UActorComponent` with BeginPlay, Tick, FixedTick, EndPlay, hit and overlap events (`Engine/Source/Gameplay`, `UWorld` running an entity's Actor component), the header tool writing the code behind the macros, game modules (a library per game with its own copy of the engine, sharing type ids, log and assert handler with the program, refused when built for another engine), compiling from the editor with the engine's compiler (`GameBuild.json`, Compile button and Ctrl+B, errors at the user's line) and loading the new code (when play stops if it was compiled while playing), the C++ project template (default; `--csharp` for scripts), Tools > New C++ Class, the inspector and the agent API for C++ classes (`CreateClass`, `Compile`, `ListClasses`, `DescribeClass`, `ReloadCode`, `RunningClasses`), exported C++ games that need no .NET, and an end to end test that compiles, plays, changes and exports a real C++ game
- [x] Game framework: a game mode named in Project.json (`AGameModeBase`, made before anything plays, giving the player a pawn of the scene or a new one at an `APlayerStart`), `APlayerController` (input to the pawn's bindings, control rotation turned by the mouse, the view target's camera as the scene's active camera), `APawn` (movement input, controller rotation), `ADefaultPawn` (flies, is a camera), `ACharacter` with `UCharacterMovementComponent` (on the character controller: walking, jumping, turning to where it walks), input mappings in Project.json (`Input`'s actions and axes, `UInputComponent`'s `BindAction`, `BindAxis` and `BindKey`), `FTimerManager` and `SetLifeSpan`, `FMath` and `FRandomStream`
- [ ] Game framework, later: a spring arm for third person cameras, capturing the mouse while playing (and then a game mode in the C++ template, whose default pawn looks around with the mouse), Project.json's game mode and input in a project settings window, `UCLASS(NotPlaceable)` for classes the editor should not offer (game modes, controllers, input components), components an actor class requires, AI controllers that move pawns
- [ ] An editor like Unreal's (in progress): done are Unreal's panel names and layout (the Outliner top right with the Details panel below it, the Content Browser and the Output Log along the bottom), the main toolbar (Save, Compile, play, pause, step and stop), a dark grey theme and Roboto (`Editor/EditorStyle.h`); Unreal's viewport camera (the right mouse button looks and flies with WASD, Q and E, the wheel sets the speed; Alt orbits and dollies), and the Place Actors panel (the engine's entities by Unreal's categories and every placeable actor class, placed by a click where the viewport looks or by dragging them, and prefab and model files from the Content Browser, onto the ground; `UCLASS(NotPlaceable)` keeps the game's own classes out); still to do are rotations edited as pitch, yaw and roll in the Details panel
- [ ] C++ gameplay, later: enum properties, calling `UFUNCTION`s by name, replacing C++ code while the game plays (keeping its state), opening the project in an IDE from the editor (Tools > Open C++ Project), a packaged engine install (`GameBuild.json` names this machine's tools)
