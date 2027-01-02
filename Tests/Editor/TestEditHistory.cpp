#include "Editor/EditHistory.h"

#include <doctest/doctest.h>

#include <string>

TEST_CASE("An edit history takes back what was committed, step by step")
{
	TEditHistory<std::string> History;
	History.Reset("a");
	CHECK_FALSE(History.CanUndo());
	CHECK_FALSE(History.CanRedo());
	CHECK_FALSE(History.IsModified());
	CHECK_FALSE(History.Commit());

	// A gesture of two frames is one step.
	History.Current = "ab";
	History.Current = "abc";
	CHECK(History.IsModified());
	CHECK(History.Commit());
	History.Current = "abcd";
	// What was not committed yet is taken back first.
	CHECK(History.CanUndo());
	CHECK(History.Undo());
	CHECK(History.Current == "abc");
	CHECK(History.Undo());
	CHECK(History.Current == "a");
	CHECK_FALSE(History.IsModified());
	CHECK_FALSE(History.Undo());

	CHECK(History.Redo());
	CHECK(History.Current == "abc");
	History.MarkSaved();
	CHECK_FALSE(History.IsModified());
	CHECK(History.CanRedo());
	// Another change ends what could be done again.
	History.Current = "x";
	CHECK_FALSE(History.CanRedo());
	CHECK_FALSE(History.Redo());
	History.Commit();
	CHECK_FALSE(History.CanRedo());
	CHECK(History.Undo());
	CHECK(History.Current == "abc");
	CHECK_FALSE(History.IsModified());
	History.Undo();
	CHECK(History.IsModified());

	History.Reset("new");
	CHECK_FALSE(History.CanUndo());
	CHECK_FALSE(History.CanRedo());
}

TEST_CASE("An edit history forgets its oldest steps")
{
	TEditHistory<int> History;
	History.Reset(0);
	constexpr int NumSteps = static_cast<int>(TEditHistory<int>::MaxSteps) + 10;
	for (int Value = 1; Value <= NumSteps; ++Value)
	{
		History.Current = Value;
		History.Commit();
	}
	while (History.Undo())
	{
	}
	CHECK(History.Current == 10);
}
