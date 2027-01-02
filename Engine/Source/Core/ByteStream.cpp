#include "Core/ByteStream.h"

#include <fstream>
#include <iterator>
#include <system_error>

std::optional<std::vector<uint8>> ReadFileBytes(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	if (!Stream)
	{
		return std::nullopt;
	}
	std::vector<uint8> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
	if (Stream.bad())
	{
		return std::nullopt;
	}
	return Bytes;
}

bool ReplaceFile(const std::filesystem::path& File, std::span<const uint8> Bytes)
{
	std::error_code Error;
	std::filesystem::create_directories(File.parent_path(), Error);
	std::filesystem::path Beside = File;
	Beside += ".new";
	{
		std::ofstream Stream(Beside, std::ios::binary);
		Stream.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
		if (!Stream.flush())
		{
			Stream.close();
			std::filesystem::remove(Beside, Error);
			return false;
		}
	}
	std::filesystem::rename(Beside, File, Error);
	if (Error)
	{
		std::filesystem::remove(Beside, Error);
		return false;
	}
	return true;
}
