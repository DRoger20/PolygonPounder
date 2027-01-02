#pragma once

#include "Core/CoreTypes.h"

#include <utility>
#include <vector>

/**
 * A document that is edited in place, and what it was before: undo and redo by copies of the whole of it, for
 * documents that are small. Changes become a step of the history when Commit is called, which whoever draws the editor
 * does whenever no gesture goes on, so that a drag is one step.
 */
template <typename TState>
class TEditHistory
{
public:
	/** To be changed by anybody. */
	TState Current;

	/** Begins anew with what a file has. */
	void Reset(TState State)
	{
		Current = std::move(State);
		Committed = Current;
		Saved = Current;
		UndoSteps.clear();
		RedoSteps.clear();
	}

	/** Makes what was changed since the last call a step. False if nothing was. */
	bool Commit()
	{
		if (Current == Committed)
		{
			return false;
		}
		UndoSteps.push_back(std::exchange(Committed, Current));
		if (UndoSteps.size() > MaxSteps)
		{
			UndoSteps.erase(UndoSteps.begin());
		}
		RedoSteps.clear();
		return true;
	}

	bool CanUndo() const { return !UndoSteps.empty() || !(Current == Committed); }
	bool CanRedo() const { return !RedoSteps.empty() && Current == Committed; }

	bool Undo()
	{
		Commit();
		return Step(UndoSteps, RedoSteps);
	}

	bool Redo() { return CanRedo() && Step(RedoSteps, UndoSteps); }

	/** Whether it differs from what the file has. */
	bool IsModified() const { return !(Current == Saved); }
	void MarkSaved() { Saved = Current; }

	static constexpr size_t MaxSteps = 200;

private:
	bool Step(std::vector<TState>& From, std::vector<TState>& To)
	{
		if (From.empty())
		{
			return false;
		}
		To.push_back(std::exchange(Committed, std::move(From.back())));
		From.pop_back();
		Current = Committed;
		return true;
	}

	TState Committed;
	TState Saved;
	std::vector<TState> UndoSteps;
	std::vector<TState> RedoSteps;
};
