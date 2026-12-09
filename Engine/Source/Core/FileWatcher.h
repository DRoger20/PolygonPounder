#pragma once

#include <filesystem>
#include <vector>

/**
 * Notices when files change on disk by comparing their modification times each time Poll is called (a file that
 * appears or disappears counts as a change). A change is only reported once the file has stopped changing between two
 * polls, so a file a build is still writing is not picked up half done: poll about once a second.
 */
class FFileWatcher
{
public:
	/** Watches Files from their state now. */
	explicit FFileWatcher(std::vector<std::filesystem::path> InFiles);

	/** True once for each settled change of any watched file since the last change reported. */
	bool Poll();

	/** Takes the files as they are now as seen, so changes made before (and already dealt with) are not reported. */
	void Reset();

	const std::vector<std::filesystem::path>& GetFiles() const { return Files; }

private:
	using FStamps = std::vector<std::filesystem::file_time_type>;

	FStamps ReadStamps() const;

	std::vector<std::filesystem::path> Files;
	/** The state last reported (or found at the start). */
	FStamps Reported;
	/** A different state seen at the previous poll, waiting to be seen again before it is reported. */
	FStamps Pending;
};
