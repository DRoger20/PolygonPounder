#include "Platform/Application.h"

std::unique_ptr<FApplication> FApplication::Create(const FWindowDesc& Desc)
{
	std::unique_ptr<FWindow> NewWindow = FWindow::Create(Desc);
	if (!NewWindow)
	{
		return nullptr;
	}
	std::unique_ptr<FApplication> Application(new FApplication());
	Application->Window = std::move(NewWindow);
	return Application;
}

uint64 FApplication::Run(uint64 MaxFrames)
{
	uint64 FramesRun = 0;
	double PreviousTime = FWindow::GetTimeSeconds();

	while (!Window->ShouldClose() && (MaxFrames == 0 || FramesRun < MaxFrames))
	{
		Window->PollEvents();

		const double CurrentTime = FWindow::GetTimeSeconds();
		Loop.Tick(Scene, CurrentTime - PreviousTime);
		PreviousTime = CurrentTime;
		++FramesRun;
	}
	return FramesRun;
}
