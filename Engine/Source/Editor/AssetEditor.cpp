#include "Editor/AssetEditor.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <imgui.h>

#include <utility>

FAssetEditor::FAssetEditor(std::string InTitle, std::filesystem::path InProjectRoot)
	: ProjectRoot(std::move(InProjectRoot)), Title(std::move(InTitle)), UnsavedPopupName(Title + ": Unsaved Changes")
{
}

void FAssetEditor::Open(const std::string& InReference)
{
	if (bOpen && InReference == Reference)
	{
		bFocus = true;
		return;
	}
	if (bOpen && IsModified())
	{
		Pending = InReference;
		bAsk = true;
		bFocus = true;
		return;
	}
	OpenNow(InReference);
}

void FAssetEditor::OpenNow(const std::string& InReference)
{
	const std::filesystem::path File = ProjectRoot / PathFromUtf8(InReference);
	std::string Error;
	if (!Load(File, Error))
	{
		PP_LOG(Editor, Error, "Cannot open %s: %s", InReference.c_str(), Error.c_str());
		return;
	}
	Reference = InReference;
	Watcher.emplace(std::vector<std::filesystem::path>{File});
	SecondsSinceWatch = 0.0;
	bOpen = true;
	bFocus = true;
}

bool FAssetEditor::Save()
{
	Commit();
	const std::filesystem::path File = ProjectRoot / PathFromUtf8(Reference);
	std::string Error;
	if (!bOpen || !Write(File, Error))
	{
		PP_LOG(Editor, Error, "Cannot save %s: %s", Reference.c_str(), Error.c_str());
		return false;
	}
	PP_LOG(Editor, Log, "Saved %s", Reference.c_str());
	Watcher->Reset();
	bSaved = true;
	return true;
}

void FAssetEditor::Close()
{
	if (bOpen)
	{
		bOpen = false;
		Unload();
	}
}

bool FAssetEditor::Draw(double DeltaSeconds)
{
	if (!bOpen)
	{
		return std::exchange(bSaved, false);
	}
	SecondsSinceWatch += DeltaSeconds;
	if (SecondsSinceWatch >= WatchSeconds)
	{
		SecondsSinceWatch = 0.0;
		std::string Error;
		if (Watcher->Poll() && !IsModified() && !Load(ProjectRoot / PathFromUtf8(Reference), Error))
		{
			// It may be half written by somebody who works on it; what is shown can be saved again.
			PP_LOG(Editor, Warning, "%s changed on disk and cannot be read: %s", Reference.c_str(), Error.c_str());
		}
	}

	const ImGuiViewport* const Viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowSize(ImVec2(Viewport->WorkSize.x * 0.8f, Viewport->WorkSize.y * 0.8f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowPos(Viewport->GetWorkCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
	if (std::exchange(bFocus, false))
	{
		ImGui::SetNextWindowFocus();
	}
	bool bKeepOpen = true;
	if (ImGui::Begin(Title.c_str(), &bKeepOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
	{
		DrawButtons();
		DrawToolbar();
		ImGui::Separator();
		DrawContent(DeltaSeconds);
		HandleShortcuts();
	}
	if (!bKeepOpen)
	{
		if (IsModified())
		{
			Pending.emplace();
			bAsk = true;
		}
		else
		{
			Close();
		}
	}
	if (std::exchange(bAsk, false))
	{
		ImGui::OpenPopup(UnsavedPopupName.c_str());
	}
	DrawUnsavedPopup();
	ImGui::End();
	if (bOpen && !ImGui::IsAnyItemActive() && !IsDragging())
	{
		Commit();
	}
	return std::exchange(bSaved, false);
}

void FAssetEditor::DrawButtons()
{
	const bool bModified = IsModified();
	ImGui::BeginDisabled(!bModified);
	if (ImGui::Button("Save"))
	{
		Save();
	}
	ImGui::SetItemTooltip("Ctrl+S");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!CanUndo());
	if (ImGui::Button("Undo"))
	{
		Undo();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!CanRedo());
	if (ImGui::Button("Redo"))
	{
		Redo();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	ImGui::Text("%s%s", Reference.c_str(), bModified ? " *" : "");
}

void FAssetEditor::HandleShortcuts()
{
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteFocused) && IsModified())
	{
		Save();
	}
	constexpr ImGuiInputFlags HistoryFlags = ImGuiInputFlags_RouteFocused | ImGuiInputFlags_Repeat;
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, HistoryFlags) && CanUndo())
	{
		Undo();
	}
	if ((ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, HistoryFlags) ||
		 ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, HistoryFlags)) &&
		CanRedo())
	{
		Redo();
	}
}

void FAssetEditor::DrawUnsavedPopup()
{
	if (!ImGui::BeginPopupModal(UnsavedPopupName.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}
	ImGui::Text("%s has changes that are not saved.", Reference.c_str());
	bool bGoOn = false;
	if (ImGui::Button("Save"))
	{
		// What cannot be saved stays open.
		bGoOn = Save();
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Discard"))
	{
		bGoOn = true;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
	{
		Pending.reset();
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
	if (!bGoOn || !Pending)
	{
		return;
	}
	const std::string Next = *std::exchange(Pending, std::nullopt);
	if (Next.empty())
	{
		Close();
	}
	else
	{
		OpenNow(Next);
	}
}
