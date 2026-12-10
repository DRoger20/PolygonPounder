#include "Ui/FileDialog.h"

#include "Platform/Window.h"

#include <nfd.h>

// GLFW's native access for the dialogs' parent windows comes last: the X11 headers it pulls in define macros (None,
// Status, Bool...) that would collide with names in the engine's headers.
#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#elif defined(PP_UI_GLFW_X11)
#define GLFW_EXPOSE_NATIVE_X11
#endif
#include <nfd_glfw3.h>

namespace
{
std::string ToUtf8(const std::filesystem::path& Path)
{
	const std::u8string Text = Path.u8string();
	return std::string(Text.begin(), Text.end());
}

/** What a dialog call needs that must outlive the call: the filter list and the strings it points into. */
struct FDialogArgs
{
	explicit FDialogArgs(const FFileDialogDesc& Desc)
		: Filters(Desc.Filters), DefaultFolder(ToUtf8(Desc.DefaultFolder)), DefaultName(Desc.DefaultName)
	{
		for (const FFileDialogFilter& Filter : Filters)
		{
			Items.push_back({Filter.Name.c_str(), Filter.Extensions.c_str()});
		}
		if (Desc.Parent != nullptr && !NFD_GetNativeWindowFromGLFWWindow(Desc.Parent->GetNativeHandle(), &Parent))
		{
			// Without a parent the dialog still works; it is just not tied to the window.
			Parent = nfdwindowhandle_t{};
		}
	}

	std::vector<FFileDialogFilter> Filters;
	std::vector<nfdu8filteritem_t> Items;
	std::string DefaultFolder;
	std::string DefaultName;
	nfdwindowhandle_t Parent{};
};

/** Runs one dialog between NFD_Init and NFD_Quit, turning its result and path into a choice. */
template <typename TShow>
FFileDialogChoice RunDialog(TShow&& Show)
{
	FFileDialogChoice Choice;
	if (NFD_Init() != NFD_OKAY)
	{
		const char* Error = NFD_GetError();
		Choice.Error = Error != nullptr ? Error : "The file dialogs could not be started";
		NFD_ClearError();
		return Choice;
	}
	nfdu8char_t* Path = nullptr;
	const nfdresult_t Result = Show(&Path);
	if (Result == NFD_OKAY && Path != nullptr)
	{
		const std::string Text(Path);
		Choice.Result = EFileDialogResult::Chosen;
		Choice.Path = std::filesystem::path(std::u8string(Text.begin(), Text.end()));
		NFD_FreePathU8(Path);
	}
	else if (Result == NFD_CANCEL)
	{
		Choice.Result = EFileDialogResult::Cancelled;
	}
	else
	{
		const char* Error = NFD_GetError();
		Choice.Error = Error != nullptr ? Error : "The file dialog failed";
		NFD_ClearError();
	}
	NFD_Quit();
	return Choice;
}
} // namespace

FFileDialogChoice ShowOpenFileDialog(const FFileDialogDesc& Desc)
{
	const FDialogArgs Args(Desc);
	return RunDialog(
		[&Args](nfdu8char_t** OutPath)
		{
			nfdopendialogu8args_t Open{};
			Open.filterList = Args.Items.empty() ? nullptr : Args.Items.data();
			Open.filterCount = static_cast<nfdfiltersize_t>(Args.Items.size());
			Open.defaultPath = Args.DefaultFolder.empty() ? nullptr : Args.DefaultFolder.c_str();
			Open.parentWindow = Args.Parent;
			return NFD_OpenDialogU8_With(OutPath, &Open);
		});
}

FFileDialogChoice ShowSaveFileDialog(const FFileDialogDesc& Desc)
{
	const FDialogArgs Args(Desc);
	return RunDialog(
		[&Args](nfdu8char_t** OutPath)
		{
			nfdsavedialogu8args_t Save{};
			Save.filterList = Args.Items.empty() ? nullptr : Args.Items.data();
			Save.filterCount = static_cast<nfdfiltersize_t>(Args.Items.size());
			Save.defaultPath = Args.DefaultFolder.empty() ? nullptr : Args.DefaultFolder.c_str();
			Save.defaultName = Args.DefaultName.empty() ? nullptr : Args.DefaultName.c_str();
			Save.parentWindow = Args.Parent;
			return NFD_SaveDialogU8_With(OutPath, &Save);
		});
}

FFileDialogChoice ShowPickFolderDialog(const FFileDialogDesc& Desc)
{
	const FDialogArgs Args(Desc);
	return RunDialog(
		[&Args](nfdu8char_t** OutPath)
		{
			nfdpickfolderu8args_t Pick{};
			Pick.defaultPath = Args.DefaultFolder.empty() ? nullptr : Args.DefaultFolder.c_str();
			Pick.parentWindow = Args.Parent;
			return NFD_PickFolderU8_With(OutPath, &Pick);
		});
}
