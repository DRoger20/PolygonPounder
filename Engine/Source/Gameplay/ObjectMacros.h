#pragma once

// The marks that make a C++ class known to the engine, after Unreal's. The header tool (PolygonPounderHeaderTool) reads
// them in the headers of a module before it compiles, and writes the code behind them:
//
//     #include "Gameplay/Actor.h"
//
//     #include "Door.generated.h"
//
//     /** Opens when something comes near. */
//     UCLASS()
//     class ADoor : public AActor
//     {
//         GENERATED_BODY()
//
//     public:
//         /** How far it opens, in degrees. */
//         UPROPERTY(EditAnywhere)
//         float Angle = 90.0f;
//     };
//
// The comments become the descriptions the editor shows. To the compiler the marks themselves are nothing.

/**
 * Before a class deriving from UObject. UCLASS(Abstract) is a class only others derive from. UCLASS(NotPlaceable) is
 * one the editor does not offer for entities, because the game makes its objects itself (a game mode, a controller);
 * the classes deriving from it are not placeable either, unless they say UCLASS(Placeable).
 */
#define UCLASS(...)

/**
 * Before a data member of such a class.
 *
 * - UPROPERTY(EditAnywhere): the editor shows it, and scenes keep the values set there. Its type is bool, int32,
 *   uint32, float, FVector2D, FVector, FVector4, FQuat, FRotator, FString, FEntity, an asset (FMeshAsset,
 *   FTextureAsset, FEnvironmentAsset, FSoundAsset, FFontAsset, FSkeletonAsset, FAnimationAsset), a pointer to an actor
 *   class, or TSubclassOf.
 * - UPROPERTY(VisibleAnywhere): tools can read it while the game plays, but not set it.
 * - UPROPERTY() in a save game (USaveGame): it is saved, unless it is UPROPERTY(Transient).
 * - BlueprintReadOnly and BlueprintReadWrite besides, with or without those: Blueprints can read it, and set it. They
 * can do that with EditAnywhere too, and read it with VisibleAnywhere.
 * - Pointers to actors and components marked UPROPERTY(), with or without those, become null when what they point to is
 *   destroyed. Others are left dangling.
 *
 * A TArray of any of these types can be UPROPERTY() too, but not EditAnywhere or VisibleAnywhere, as the editor and
 * tools do not show lists: values in it are saved in a save game, and pointers in it become null.
 */
#define UPROPERTY(...)

/**
 * Before a member function of such a class, for Blueprints (Gameplay/Blueprint.h):
 *
 * - UFUNCTION(BlueprintCallable): there is a node that calls it.
 * - UFUNCTION(BlueprintPure): the same for one that changes nothing. Its node has no place in the order of things: it
 * is called whenever another one asks for what it returns.
 * - UFUNCTION(BlueprintImplementableEvent): it has no body, returns nothing, and is called in C++ as any other. A
 *   Blueprint that derives from the class says what happens then.
 *
 * Parameters, by value or as const references, and what is returned have the types of a UPROPERTY(EditAnywhere), and
 * names; their defaults can be numbers, texts, true and false, nullptr, and FVector(0.0f, 1.0f, 0.0f) and its like. Two
 * functions of one name cannot both be marked.
 */
#define UFUNCTION(...)

#define PP_GENERATED_BODY_NAME_INNER(File, Line) File##_##Line##_GENERATED_BODY
#define PP_GENERATED_BODY_NAME(File, Line) PP_GENERATED_BODY_NAME_INNER(File, Line)

/**
 * First in the body of every UCLASS: declares StaticClass, and Super and ThisClass as names for its base class and
 * itself. The "<Header>.generated.h" the header includes last defines what it stands for. What follows is private.
 */
#define GENERATED_BODY() PP_GENERATED_BODY_NAME(PP_CURRENT_FILE, __LINE__)
