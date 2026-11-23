#pragma once

#include "Core/ImageData.h"

#include <optional>
#include <string>
#include <vector>

/** Decodes PNG/JPEG/BMP/TGA bytes into 8 bit RGBA. Returns nullopt for corrupt or unsupported data. */
std::optional<FImageData> LoadImageFromMemory(const uint8* Data, size_t Size);

/** Reads and decodes an image file. Returns nullopt if the file is missing or cannot be decoded. */
std::optional<FImageData> LoadImageFromFile(const std::string& Path);

/** Encodes as PNG. Returns an empty vector for invalid images. */
std::vector<uint8> EncodePng(const FImageData& Image);

/** Writes a PNG file. Returns false on invalid images or I/O errors. */
bool SavePng(const std::string& Path, const FImageData& Image);
