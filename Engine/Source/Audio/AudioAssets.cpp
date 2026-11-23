#include "Audio/AudioAssets.h"

void RegisterAudioAssets(FAssetManager& Assets, FAudioEngine& Audio)
{
	Assets.SetLoader(EAssetType::Sound,
					 [&Audio](const std::filesystem::path& File) -> uint32 { return Audio.LoadSound(File); });
}
