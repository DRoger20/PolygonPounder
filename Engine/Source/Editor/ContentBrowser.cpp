#include "Editor/ContentBrowser.h"

#include "Core/AssetManager.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Editor/EditorPanels.h"
#include "Editor/Thumbnails.h"
#include "Gameplay/Blueprint.h"
#include "Ui/ImGuiRenderer.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
constexpr double RefreshSeconds = 1.0;
constexpr const char* SceneSuffix = ".scene.json";

// Sizes of a tile, in heights of its font.
constexpr float PictureSize = 5.5f;
constexpr float TileMargin = 0.4f;
constexpr int32 NumNameLines = 2;

/** What the page of a kind of files says, and the colour that stands for it. */
struct FFileKind
{
	std::string_view Suffix;
	const char* Name;
	ImU32 Color;
};
constexpr ImU32 SceneColor = IM_COL32(230, 140, 50, 255);
constexpr ImU32 PrefabColor = IM_COL32(60, 140, 235, 255);
constexpr ImU32 ModelColor = IM_COL32(50, 190, 200, 255);
constexpr ImU32 ImageColor = IM_COL32(205, 75, 85, 255);
constexpr ImU32 SoundColor = IM_COL32(150, 105, 225, 255);
constexpr ImU32 MaterialColor = IM_COL32(70, 200, 120, 255);
constexpr ImU32 BlueprintColor = IM_COL32(65, 125, 225, 255);
constexpr ImU32 CodeColor = IM_COL32(90, 180, 100, 255);
constexpr ImU32 OtherColor = IM_COL32(125, 125, 125, 255);
constexpr FFileKind FileKinds[] = {
	{SceneSuffix, "Scene", SceneColor},
	{".prefab.json", "Prefab", PrefabColor},
	{".fbx", "FBX", ModelColor},
	{".obj", "OBJ", ModelColor},
	{".png", "PNG", ImageColor},
	{".jpg", "JPG", ImageColor},
	{".jpeg", "JPG", ImageColor},
	{".bmp", "BMP", ImageColor},
	{".tga", "TGA", ImageColor},
	{".hdr", "HDR", ImageColor},
	{".wav", "WAV", SoundColor},
	{".ogg", "OGG", SoundColor},
	{".mp3", "MP3", SoundColor},
	{".flac", "FLAC", SoundColor},
	{".landscape", "Ground", ModelColor},
	{".material", "Material", MaterialColor},
	{BlueprintFileSuffix, "Blueprint", BlueprintColor},
	{".cpp", "C++", CodeColor},
	{".h", "C++", CodeColor},
	{".cs", "C#", CodeColor},
	{".json", "JSON", OtherColor},
	{".ttf", "Font", OtherColor},
	{".otf", "Font", OtherColor},
};

/** A kind of files that the browser can make. */
struct FNewFileKind
{
	std::string_view Suffix;
	const char* Label;
	const char* DefaultName;
	/** Why a file cannot have a name, or an empty text; null if it can have any. */
	std::string (*CheckName)(std::string_view Name);
};
constexpr FNewFileKind NewFileKinds[] = {{".material", "New Material", "NewMaterial", nullptr},
										 {BlueprintFileSuffix, "New Blueprint", "NewBlueprint", CheckBlueprintName}};
constexpr const char* NewFilePopupName = "New File";

bool HasSuffix(std::string_view FileName, std::string_view Suffix)
{
	return FileName.size() >= Suffix.size() &&
		   ImStrnicmp(FileName.data() + (FileName.size() - Suffix.size()), Suffix.data(), Suffix.size()) == 0;
}

const FNewFileKind* FindNewFileKind(std::string_view Suffix)
{
	const auto Found = std::find_if(std::begin(NewFileKinds),
									std::end(NewFileKinds),
									[Suffix](const FNewFileKind& Kind) { return Kind.Suffix == Suffix; });
	return Found != std::end(NewFileKinds) ? &*Found : nullptr;
}

const FFileKind& GetFileKind(std::string_view FileName)
{
	static constexpr FFileKind Other{"", "", OtherColor};
	const auto IsOfKind = [FileName](const FFileKind& Kind) { return HasSuffix(FileName, Kind.Suffix); };
	const auto Found = std::find_if(std::begin(FileKinds), std::end(FileKinds), IsOfKind);
	return Found == std::end(FileKinds) ? Other : *Found;
}

void DrawFolder(ImDrawList& DrawList, const ImRect& Rect)
{
	const float Unit = Rect.GetWidth() / 12.0f;
	const ImU32 Back = IM_COL32(150, 115, 60, 255);
	const ImU32 Front = IM_COL32(200, 160, 90, 255);
	const ImVec2 Min(Rect.Min.x + Unit, Rect.Min.y + 2.5f * Unit);
	const ImVec2 Max(Rect.Max.x - Unit, Rect.Max.y - 2.0f * Unit);
	DrawList.AddRectFilled(Min, ImVec2(Min.x + 4.0f * Unit, Max.y), Back, 0.5f * Unit);
	DrawList.AddRectFilled(ImVec2(Min.x, Min.y + Unit), Max, Back, 0.5f * Unit);
	DrawList.AddRectFilled(ImVec2(Min.x, Min.y + 2.0f * Unit), Max, Front, 0.5f * Unit);
}

/** A sheet of paper with a corner folded, and what is on it. */
void DrawPage(ImDrawList& DrawList, const ImRect& Rect, const FFileKind& Kind)
{
	const float Unit = Rect.GetWidth() / 12.0f;
	const ImVec2 Min(Rect.Min.x + 2.0f * Unit, Rect.Min.y + 0.8f * Unit);
	const ImVec2 Max(Rect.Max.x - 2.0f * Unit, Rect.Max.y - 0.8f * Unit);
	const float Fold = 2.4f * Unit;
	const ImVec2 Outline[] = {Min, ImVec2(Max.x - Fold, Min.y), ImVec2(Max.x, Min.y + Fold), Max, ImVec2(Min.x, Max.y)};
	DrawList.AddConvexPolyFilled(Outline, IM_ARRAYSIZE(Outline), IM_COL32(72, 72, 72, 255));
	DrawList.AddTriangleFilled(ImVec2(Max.x - Fold, Min.y),
							   ImVec2(Max.x, Min.y + Fold),
							   ImVec2(Max.x - Fold, Min.y + Fold),
							   IM_COL32(125, 125, 125, 255));
	const ImVec2 TextSize = ImGui::CalcTextSize(Kind.Name);
	const ImVec2 Middle((Min.x + Max.x) * 0.5f, (Min.y + Fold + Max.y) * 0.5f);
	DrawList.AddText(ImVec2(std::floor(Middle.x - TextSize.x * 0.5f), std::floor(Middle.y - TextSize.y * 0.5f)),
					 ImGui::GetColorU32(ImGuiCol_Text),
					 Kind.Name);
}

/** A name in the middle of a rectangle, on up to NumNameLines lines; what does not fit is left out with an ellipsis. */
void DrawName(ImDrawList& DrawList, const ImRect& Rect, const std::string& Name)
{
	const char* Text = Name.data();
	const char* const End = Text + Name.size();
	const float Width = Rect.GetWidth();
	const float LineHeight = ImGui::GetTextLineHeight();
	for (int32 Line = 0; Line < NumNameLines && Text != End; ++Line)
	{
		const bool bLastLine = Line + 1 == NumNameLines;
		const char* const LineEnd =
			bLastLine ? End : ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), Text, End, Width);
		const ImVec2 TextSize = ImGui::CalcTextSize(Text, LineEnd);
		const float Left = Rect.Min.x + std::floor(std::max(Width - TextSize.x, 0.0f) * 0.5f);
		const float Top = Rect.Min.y + static_cast<float>(Line) * LineHeight;
		ImGui::RenderTextEllipsis(
			&DrawList, ImVec2(Left, Top), ImVec2(Rect.Max.x, Top + LineHeight), Rect.Max.x, Text, LineEnd, &TextSize);
		Text = LineEnd;
		while (Text != End && *Text == ' ')
		{
			++Text;
		}
	}
}

ImVec2 GetTileSize()
{
	const float FontSize = ImGui::GetFontSize();
	const float Side = (PictureSize + 2.0f * TileMargin) * FontSize;
	return ImVec2(std::floor(Side),
				  std::floor(Side + TileMargin * FontSize) +
					  static_cast<float>(NumNameLines) * ImGui::GetTextLineHeight());
}
} // namespace

FContentBrowser::FContentBrowser(std::filesystem::path InRoot) : Root(std::move(InRoot))
{
	Refresh();
}

bool FContentBrowser::OpenFolder(const std::string& RelativeFolder)
{
	std::string Normalized;
	if (!RelativeFolder.empty())
	{
		const std::optional<std::string> Reference = FAssetManager::NormalizeReference(RelativeFolder);
		if (!Reference)
		{
			return false;
		}
		Normalized = *Reference;
	}
	std::error_code Error;
	if (!std::filesystem::is_directory(Root / PathFromUtf8(Normalized), Error))
	{
		return false;
	}
	Folder = std::move(Normalized);
	Refresh();
	return true;
}

void FContentBrowser::Refresh()
{
	std::error_code Error;
	while (!Folder.empty() && !std::filesystem::is_directory(Root / PathFromUtf8(Folder), Error))
	{
		const size_t Slash = Folder.rfind('/');
		Folder.resize(Slash == std::string::npos ? 0 : Slash);
	}
	Entries.clear();
	const std::filesystem::path Path = Root / PathFromUtf8(Folder);
	for (std::filesystem::directory_iterator It(Path, Error), End; !Error && It != End; It.increment(Error))
	{
		if (Folder.empty() && It->path().filename() == IntermediateFolderName)
		{
			// Nobody's content, and it comes as soon as the first picture of a material is made.
			continue;
		}
		std::error_code EntryError;
		Entries.push_back(
			{PathToUtf8(It->path().filename()), It->is_directory(EntryError), It->last_write_time(EntryError)});
	}
	std::sort(Entries.begin(),
			  Entries.end(),
			  [](const FEntry& A, const FEntry& B)
			  {
				  if (A.bFolder != B.bFolder)
				  {
					  return A.bFolder;
				  }
				  const int Order = ImStricmp(A.Name.c_str(), B.Name.c_str());
				  return Order != 0 ? Order < 0 : A.Name < B.Name;
			  });
}

std::string FContentBrowser::GetPath(const std::string& Name) const
{
	return Folder.empty() ? Name : Folder + "/" + Name;
}

bool FContentBrowser::HasEditor(std::string_view FileName)
{
	return std::any_of(std::begin(NewFileKinds),
					   std::end(NewFileKinds),
					   [FileName](const FNewFileKind& Kind) { return HasSuffix(FileName, Kind.Suffix); });
}

void FContentBrowser::AskForNewFile(std::string_view Suffix, std::string Parent)
{
	const FNewFileKind* const Kind = FindNewFileKind(Suffix);
	NewFile = {std::string(Suffix), std::move(Parent), {}, {}, false};
	// A child is likely a variant of its parent.
	const std::string Base = !NewFile.Parent.empty() ? PathToUtf8(PathFromUtf8(NewFile.Parent).stem()) + "Child"
							 : Kind != nullptr		 ? Kind->DefaultName
													 : "New";
	NewFile.Name = Base;
	std::error_code Error;
	for (int32 Number = 2; std::filesystem::exists(Root / PathFromUtf8(GetPath(NewFile.Name + NewFile.Suffix)), Error);
		 ++Number)
	{
		NewFile.Name = Base + std::to_string(Number);
	}
	bOpenNewFile = true;
}

std::optional<FContentRequest> FContentBrowser::DrawNewFilePopup()
{
	if (std::exchange(bOpenNewFile, false))
	{
		ImGui::OpenPopup(NewFilePopupName);
	}
	std::optional<FContentRequest> Request;
	if (!ImGui::BeginPopupModal(NewFilePopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return Request;
	}
	if (NewFile.Parent.empty())
	{
		ImGui::TextUnformatted("Name of the new file:");
	}
	else
	{
		ImGui::Text("Name of the child of %s:", NewFile.Parent.c_str());
	}
	// Also once more after a name that was refused, which Enter has ended the typing of.
	if (ImGui::IsWindowAppearing() || std::exchange(NewFile.bFocusName, false))
	{
		ImGui::SetKeyboardFocusHere();
	}
	const bool bEnter = EditorInputText("##Name",
										NewFile.Name,
										static_cast<ImGuiInputTextFlags>(ImGuiInputTextFlags_EnterReturnsTrue) |
											ImGuiInputTextFlags_AutoSelectAll);
	ImGui::SameLine();
	ImGui::TextDisabled("%s", NewFile.Suffix.c_str());
	if (!NewFile.Error.empty())
	{
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", NewFile.Error.c_str());
	}
	if (ImGui::Button("Create") || bEnter)
	{
		const std::string Path = GetPath(NewFile.Name + NewFile.Suffix);
		const FNewFileKind* const Kind = FindNewFileKind(NewFile.Suffix);
		const std::string Problem = Kind != nullptr && Kind->CheckName != nullptr ? Kind->CheckName(NewFile.Name) : "";
		std::error_code Error;
		// Names only: no folders, and nothing that is none on some system.
		if (NewFile.Name.empty() || NewFile.Name.find_first_of("/\\:*?\"<>|#") != std::string::npos ||
			FAssetManager::NormalizeReference(Path) != Path)
		{
			NewFile.Error = "This cannot be the name of a file";
		}
		else if (!Problem.empty())
		{
			NewFile.Error = "This cannot be its name: " + Problem;
		}
		else if (std::filesystem::exists(Root / PathFromUtf8(Path), Error))
		{
			NewFile.Error = "There is a file of this name already";
		}
		else
		{
			Request = {EContentRequest::Create, Path, NewFile.Parent};
			ImGui::CloseCurrentPopup();
		}
		NewFile.bFocusName = !Request;
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
	{
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
	return Request;
}

std::optional<FContentRequest> FContentBrowser::Draw(FThumbnails* Thumbnails)
{
	std::optional<FContentRequest> Request;
	if (!ImGui::Begin(ContentBrowserPanelName))
	{
		ImGui::End();
		return Request;
	}
	if (ImGui::GetTime() >= NextRefreshTime)
	{
		Refresh();
		NextRefreshTime = ImGui::GetTime() + RefreshSeconds;
	}
	std::optional<std::string> FolderToOpen;
	ImGui::BeginDisabled(Folder.empty());
	if (ImGui::ArrowButton("Up", ImGuiDir_Up))
	{
		const size_t Slash = Folder.rfind('/');
		FolderToOpen = Slash == std::string::npos ? std::string() : Folder.substr(0, Slash);
	}
	ImGui::SetItemTooltip("To the folder above");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextUnformatted(Folder.empty() ? "(project)" : Folder.c_str());
	ImGui::Separator();

	if (ImGui::BeginChild("Files"))
	{
		const ImVec2 TileSize = GetTileSize();
		const ImVec2 Spacing = ImGui::GetStyle().ItemSpacing;
		const size_t NumColumns = static_cast<size_t>(
			std::max((ImGui::GetContentRegionAvail().x + Spacing.x) / (TileSize.x + Spacing.x), 1.0f));
		const size_t NumRows = (Entries.size() + NumColumns - 1) / NumColumns;
		ImGuiListClipper Clipper;
		Clipper.Begin(static_cast<int>(NumRows), TileSize.y + Spacing.y);
		while (Clipper.Step())
		{
			const size_t First = static_cast<size_t>(Clipper.DisplayStart) * NumColumns;
			const size_t Last = std::min(static_cast<size_t>(Clipper.DisplayEnd) * NumColumns, Entries.size());
			for (size_t Index = First; Index < Last; ++Index)
			{
				if (Index % NumColumns != 0)
				{
					ImGui::SameLine();
				}
				const FEntry& Entry = Entries[Index];
				if (!DrawTile(Entry, Thumbnails))
				{
					continue;
				}
				if (Entry.bFolder)
				{
					FolderToOpen = GetPath(Entry.Name);
				}
				else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
				{
					if (Entry.Name.ends_with(SceneSuffix))
					{
						Request = {EContentRequest::OpenScene, GetPath(Entry.Name), {}};
					}
					else if (HasEditor(Entry.Name))
					{
						Request = {EContentRequest::OpenAsset, GetPath(Entry.Name), {}};
					}
				}
			}
		}
		if (ImGui::BeginPopupContextWindow("##FolderMenu",
										   static_cast<ImGuiPopupFlags>(ImGuiPopupFlags_MouseButtonRight) |
											   ImGuiPopupFlags_NoOpenOverItems))
		{
			for (const FNewFileKind& Kind : NewFileKinds)
			{
				if (ImGui::MenuItem((std::string(Kind.Label) + "...").c_str()))
				{
					AskForNewFile(Kind.Suffix);
				}
			}
			ImGui::EndPopup();
		}
	}
	ImGui::EndChild();
	if (std::optional<FContentRequest> Created = DrawNewFilePopup())
	{
		Request = std::move(Created);
	}
	ImGui::End();
	if (FolderToOpen)
	{
		OpenFolder(*FolderToOpen);
	}
	return Request;
}

bool FContentBrowser::DrawTile(const FEntry& Entry, FThumbnails* Thumbnails)
{
	const std::string Path = GetPath(Entry.Name);
	const ImVec2 TileSize = GetTileSize();
	const float Margin = std::floor(TileMargin * ImGui::GetFontSize());
	const ImVec2 Min = ImGui::GetCursorScreenPos();
	ImGui::PushID(Path.c_str());
	constexpr ImGuiSelectableFlags Flags = static_cast<ImGuiSelectableFlags>(ImGuiSelectableFlags_AllowDoubleClick) |
										   ImGuiSelectableFlags_NoPadWithHalfSpacing;
	const bool bClicked = ImGui::Selectable("##Tile", false, Flags, TileSize);
	const bool bBlueprint = HasSuffix(Entry.Name, BlueprintFileSuffix);
	if ((bBlueprint || IsMaterialFileName(Entry.Name)) && ImGui::BeginPopupContextItem("##FileMenu"))
	{
		if (ImGui::MenuItem(bBlueprint ? "Create Child Blueprint..." : "Create Child Material..."))
		{
			AskForNewFile(bBlueprint ? BlueprintFileSuffix : MaterialFileSuffix, Path);
		}
		ImGui::EndPopup();
	}
	ImGui::PopID();
	if (!Entry.bFolder && ImGui::BeginDragDropSource())
	{
		ImGui::SetDragDropPayload(EditorDragAsset, Path.data(), Path.size());
		ImGui::TextUnformatted(Path.c_str());
		ImGui::EndDragDropSource();
	}
	ImGui::SetItemTooltip("%s", Entry.Name.c_str());

	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	const float Side = TileSize.x - 2.0f * Margin;
	const ImRect Picture(Min.x + Margin, Min.y + Margin, Min.x + Margin + Side, Min.y + Margin + Side);
	if (Entry.bFolder)
	{
		DrawFolder(DrawList, Picture);
	}
	else
	{
		const FFileKind& Kind = GetFileKind(Entry.Name);
		nvrhi::ITexture* const Texture = Thumbnails != nullptr ? Thumbnails->Get(Path, Entry.Time) : nullptr;
		if (Texture != nullptr)
		{
			DrawList.AddRectFilled(Picture.Min, Picture.Max, IM_COL32(20, 20, 20, 255));
			DrawList.AddImage(ImTextureRef(FImGuiRenderer::GetTextureId(Texture)), Picture.Min, Picture.Max);
		}
		else
		{
			DrawPage(DrawList, Picture, Kind);
		}
		constexpr float StripeHeight = 2.0f;
		DrawList.AddRectFilled(ImVec2(Picture.Min.x, Picture.Max.y - StripeHeight), Picture.Max, Kind.Color);
	}
	DrawName(DrawList, ImRect(Picture.Min.x, Picture.Max.y + Margin, Picture.Max.x, Min.y + TileSize.y), Entry.Name);
	return bClicked;
}
