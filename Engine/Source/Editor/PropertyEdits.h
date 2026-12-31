#pragma once

#include "Core/Components.h"
#include "Core/Reflection.h"

#include <variant>
#include <vector>

/*
 * Editing several entities at once: the Details panel edits the properties of one of them, and what changed there is
 * made to the others too, without what else is in the same property. Setting the height of three lamps leaves them
 * where they are on the ground.
 */

/** What a property of a component holds: enums as their number, scripts as the whole list. */
using FPropertyValue = std::variant<FDynamicValue, int64, std::vector<FScriptEntry>>;

FPropertyValue GetPropertyValue(const FPropertyInfo& Property, const void* Component);

/**
 * Makes the change that turned Before into After in the same property of another component, both values of that
 * property (GetPropertyValue). Of vectors, only the numbers that changed are set, but colours are set as a whole; of
 * rotations, the angles that changed; of sets of bits (EPropertyFlags::Bits), the bits that did. Of scripts, the
 * entries and fields that changed, unless the component has scripts of other classes than Before (HaveSameClasses):
 * then nothing.
 */
void ApplyPropertyChange(const FPropertyInfo& Property,
						 void* Component,
						 const FPropertyValue& Before,
						 const FPropertyValue& After);

/** True if two lists of scripts name the same classes in the same order, whatever values they save. */
bool HaveSameClasses(const std::vector<FScriptEntry>& A, const std::vector<FScriptEntry>& B);
