#pragma once

#include "Core/Log.h"
#include "Graphics/RenderDevice.h"

#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <vector>

// Graphics tests run on whatever Vulkan device exists (llvmpipe in CI containers). Validation is always on and
// every test asserts that no validation or NVRHI error was reported. If no Vulkan device is available the tests
// skip instead of failing.

/**
 * Keeps log output out of the test output while alive and collects the errors, so a test that skips because setup
 * failed can say why. Restores the default sink when destroyed.
 */
class FScopedLogCapture
{
public:
	FScopedLogCapture()
	{
		FLog::SetSink(
			[this](ELogVerbosity Verbosity, const char* Category, const std::string& Message)
			{
				if (Verbosity <= ELogVerbosity::Error)
				{
					Errors += std::string(Errors.empty() ? "" : "; ") + Category + ": " + Message;
				}
			});
	}

	~FScopedLogCapture() { FLog::SetSink(nullptr); }

	FScopedLogCapture(const FScopedLogCapture&) = delete;
	FScopedLogCapture& operator=(const FScopedLogCapture&) = delete;

	/** The errors logged so far, or a note that there were none. */
	std::string GetErrors() const { return Errors.empty() ? std::string("no error was logged") : Errors; }

private:
	std::string Errors;
};

/** Errors logged by the most recent CreateTestDevice call that failed, so skipped tests can say why. */
inline std::string& GetTestDeviceFailure()
{
	static std::string Failure;
	return Failure;
}

/** Creates a device with validation enabled; on failure the logged errors go to GetTestDeviceFailure(). */
inline std::unique_ptr<FRenderDevice> CreateTestDevice()
{
	FRenderDeviceDesc Desc;
	Desc.bEnableValidation = true;
	FScopedLogCapture Capture;
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(Desc);
	if (!Device)
	{
		GetTestDeviceFailure() = Capture.GetErrors();
	}
	return Device;
}

struct FPixel
{
	uint8 R, G, B, A;
};

inline FPixel GetPixel(const std::vector<uint8>& Pixels, uint32 Width, uint32 X, uint32 Y)
{
	const size_t Offset = (static_cast<size_t>(Y) * Width + X) * 4;
	return FPixel{Pixels[Offset], Pixels[Offset + 1], Pixels[Offset + 2], Pixels[Offset + 3]};
}

/** True when every channel of the pixel is within Tolerance of the expected 0-255 value. */
inline bool PixelNear(const FPixel& Pixel, int32 R, int32 G, int32 B, int32 Tolerance = 4)
{
	const auto Close = [Tolerance](int32 Actual, int32 Expected)
	{ return Actual >= Expected - Tolerance && Actual <= Expected + Tolerance; };
	return Close(Pixel.R, R) && Close(Pixel.G, G) && Close(Pixel.B, B);
}

/** True when a test device can be created. Probed once per process: device availability does not change mid run. */
inline bool HasTestDevice()
{
	static const bool bAvailable = CreateTestDevice() != nullptr;
	return bAvailable;
}

#define REQUIRE_TEST_DEVICE(Name)                                                                                      \
	std::unique_ptr<FRenderDevice> Name = CreateTestDevice();                                                          \
	if (!Name)                                                                                                         \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}

/**
 * Skips the current test when no Vulkan device exists. For tests that create their devices inside helpers or
 * lambdas, where returning early would only leave the helper and the test would then fail instead of skipping.
 */
#define SKIP_WITHOUT_TEST_DEVICE()                                                                                     \
	if (!HasTestDevice())                                                                                              \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
