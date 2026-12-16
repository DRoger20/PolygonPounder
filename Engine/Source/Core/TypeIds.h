#pragma once

#include "Core/CoreTypes.h"

#include <memory>
#include <typeinfo>

class IComponentPool;

/** Makes an empty pool for one type of component. */
using FMakeComponentPool = std::unique_ptr<IComponentPool> (*)();

/**
 * The ids by which C++ types are known at run time. A process has one table, shared by its images: the program and the
 * game modules it loads, each of which has its own copy of the engine's code (see FGameModule). A type has the same id
 * in all of them, so a module finds the components the program made. An Image is any address that only one image has;
 * it says whose code a type came from, so that the types of a module can be forgotten with it.
 */
class ITypeIdTable
{
public:
	virtual ~ITypeIdTable() = default;

	/** The id of a component type, given out at the first call, from 0 up. MakePool is kept from that call. */
	virtual uint32 GetComponentTypeId(const std::type_info& Type, FMakeComponentPool MakePool, const void* Image) = 0;

	/**
	 * An empty pool for a component type, made by the image that first asked for its id. So the pools of the engine's
	 * components never depend on the code of a game module, which may be unloaded while the scene lives on.
	 */
	virtual std::unique_ptr<IComponentPool> MakeComponentPool(uint32 TypeId) = 0;

	/** The image that first asked for a component type's id, or null if there is no such type (any more). */
	virtual const void* GetComponentTypeImage(uint32 TypeId) = 0;

	/** The id of a reflected type that is not a component (an enum); these have numbers of their own, from 0 up. */
	virtual uint32 GetReflectedTypeId(const std::type_info& Type, const void* Image) = 0;

	/**
	 * Forgets the types an image was the first to ask for; its code is about to be unloaded. Their ids are not given
	 * out again, and no pool of theirs may be left (FRegistry::RemoveForeignComponents).
	 */
	virtual void ForgetImage(const void* Image) = 0;
};

/** This image's way to the table of the process. */
class FTypeIds
{
public:
	static uint32 GetComponentTypeId(const std::type_info& Type, FMakeComponentPool MakePool);
	static std::unique_ptr<IComponentPool> MakeComponentPool(uint32 TypeId);
	static uint32 GetReflectedTypeId(const std::type_info& Type);

	/** The table this image uses: its own, unless SetTable gave it another. */
	static ITypeIdTable& GetTable();

	/**
	 * Makes this image use the table of the program that loaded it. Only before anything here asked for an id
	 * (checked): templates remember the ids they get.
	 */
	static void SetTable(ITypeIdTable& Table);

	/** Identifies this image. */
	static const void* GetImage();
};
