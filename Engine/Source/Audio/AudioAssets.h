#pragma once

#include "Audio/AudioEngine.h"
#include "Core/AssetManager.h"

/**
 * Connects an asset manager to an audio engine: sound files (WAV, FLAC, MP3, Ogg Vorbis) load through
 * FAudioEngine::LoadSound. The audio engine must outlive the asset manager's use of it.
 */
void RegisterAudioAssets(FAssetManager& Assets, FAudioEngine& Audio);
