#include "Audio/AudioAssets.h"

void RegisterAudioAssets(FAssetManager& Assets, FAudioEngine& Audio)
{
	Assets.SetReader(EAssetType::Sound, [&Audio](const std::filesystem::path& File) { return Audio.ReadSound(File); });
}
