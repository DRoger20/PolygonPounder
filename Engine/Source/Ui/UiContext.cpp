#include "Ui/UiContext.h"

#include "Core/Log.h"
#include "Platform/Window.h"

#include <imgui_impl_glfw.h>

#include <algorithm>

namespace
{
bool GUiContextExists = false;
} // namespace

std::unique_ptr<FUiContext> FUiContext::Create(FRenderDevice& Device, FWindow* Window, const FUiContextDesc& Desc)
{
	if (GUiContextExists)
	{
		PP_LOG(Ui, Error, "Only one UI context may exist at a time");
		return nullptr;
	}
	std::unique_ptr<FUiContext> Ui(new FUiContext());
	IMGUI_CHECKVERSION();
	Ui->Context = ImGui::CreateContext();
	ImGui::SetCurrentContext(Ui->Context);
	GUiContextExists = true;

	ImGuiIO& Io = ImGui::GetIO();
	Ui->IniPath = Desc.IniPath;
	Io.IniFilename = Ui->IniPath.empty() ? nullptr : Ui->IniPath.c_str();
	Io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	if (Desc.bDocking)
	{
		Io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	}
	ImGui::StyleColorsDark();

	Ui->Renderer = FImGuiRenderer::Create(Device);
	if (!Ui->Renderer)
	{
		return nullptr;
	}
	if (Window != nullptr)
	{
		// Chains to the window's own callbacks, so FWindow keeps receiving input as well.
		if (!ImGui_ImplGlfw_InitForOther(Window->GetNativeHandle(), true))
		{
			PP_LOG(Ui, Error, "Cannot connect ImGui to the window");
			return nullptr;
		}
		Ui->bPlatformInitialized = true;
	}
	return Ui;
}

FUiContext::~FUiContext()
{
	if (Context == nullptr)
	{
		return;
	}
	ImGui::SetCurrentContext(Context);
	if (bPlatformInitialized)
	{
		ImGui_ImplGlfw_Shutdown();
	}
	Renderer.reset();
	ImGui::DestroyContext(Context);
	GUiContextExists = false;
}

void FUiContext::BeginFrame(double DeltaSeconds, const glm::ivec2& DisplaySize)
{
	ImGui::SetCurrentContext(Context);
	if (bPlatformInitialized)
	{
		ImGui_ImplGlfw_NewFrame();
	}
	else
	{
		ImGuiIO& Io = ImGui::GetIO();
		Io.DisplaySize =
			ImVec2(static_cast<float>(std::max(DisplaySize.x, 1)), static_cast<float>(std::max(DisplaySize.y, 1)));
		Io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
		Io.DeltaTime = static_cast<float>(std::max(DeltaSeconds, 1e-4));
	}
	ImGui::NewFrame();
}

void FUiContext::Render(nvrhi::ITexture* Target)
{
	ImGui::SetCurrentContext(Context);
	ImGui::Render();
	Renderer->Render(ImGui::GetDrawData(), Target);
}
