#include <doctest/doctest.h>

#include "Core/FileWatcher.h"

#include <chrono>
#include <fstream>

namespace
{
/** Writes a file and moves its modification time Seconds past the watcher's view, without waiting for the clock. */
void Touch(const std::filesystem::path& Path, int Seconds)
{
	std::ofstream(Path, std::ios::trunc) << Seconds;
	std::filesystem::last_write_time(Path,
									 std::filesystem::file_time_type::clock::now() + std::chrono::seconds(Seconds));
}
} // namespace

TEST_CASE("A file watcher reports a change once the file has settled")
{
	const std::filesystem::path Dir = std::filesystem::temp_directory_path() / "pp_test_file_watcher";
	std::filesystem::remove_all(Dir);
	std::filesystem::create_directories(Dir);
	const std::filesystem::path A = Dir / "A.dll";
	const std::filesystem::path B = Dir / "B.dll";
	Touch(A, 0);
	Touch(B, 0);

	FFileWatcher Watcher({A, B});
	CHECK(Watcher.GetFiles().size() == 2);
	CHECK_FALSE(Watcher.Poll());

	// Seen changed once: maybe still being written. Seen the same again: reported, once.
	Touch(A, 10);
	CHECK_FALSE(Watcher.Poll());
	CHECK(Watcher.Poll());
	CHECK_FALSE(Watcher.Poll());

	// A file that keeps changing is not reported until it stops.
	Touch(B, 20);
	CHECK_FALSE(Watcher.Poll());
	Touch(B, 30);
	CHECK_FALSE(Watcher.Poll());
	CHECK(Watcher.Poll());

	// Changed and changed back before settling: nothing to report.
	const std::filesystem::file_time_type Settled = std::filesystem::last_write_time(B);
	Touch(B, 40);
	CHECK_FALSE(Watcher.Poll());
	std::filesystem::last_write_time(B, Settled);
	CHECK_FALSE(Watcher.Poll());
	CHECK_FALSE(Watcher.Poll());

	// Disappearing and appearing are changes too.
	std::filesystem::remove(A);
	CHECK_FALSE(Watcher.Poll());
	CHECK(Watcher.Poll());
	Touch(A, 50);
	CHECK_FALSE(Watcher.Poll());
	CHECK(Watcher.Poll());

	std::filesystem::remove_all(Dir);
}

TEST_CASE("A reset file watcher forgets the changes made before")
{
	const std::filesystem::path File = std::filesystem::temp_directory_path() / "pp_test_file_watcher_reset.dll";
	Touch(File, 0);
	FFileWatcher Watcher({File});
	Touch(File, 10);
	CHECK_FALSE(Watcher.Poll());
	Watcher.Reset();
	CHECK_FALSE(Watcher.Poll());
	CHECK_FALSE(Watcher.Poll());
	Touch(File, 20);
	CHECK_FALSE(Watcher.Poll());
	CHECK(Watcher.Poll());
	std::filesystem::remove(File);
}

TEST_CASE("A file watcher over files that never exist reports nothing")
{
	FFileWatcher Watcher({std::filesystem::temp_directory_path() / "pp_never_there.dll"});
	CHECK_FALSE(Watcher.Poll());
	CHECK_FALSE(Watcher.Poll());
	FFileWatcher Empty({});
	CHECK_FALSE(Empty.Poll());
}
