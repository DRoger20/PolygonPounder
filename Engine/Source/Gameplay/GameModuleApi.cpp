#include "Gameplay/GameModuleApi.h"

void StartGameModule(const FGameModuleHost& Host, FGetClassesFunction GetClasses, FGameModuleInfo& OutInfo)
{
	FTypeIds::SetTable(*Host.TypeIds);
	// The program decides what is worth logging.
	FLog::SetMinVerbosity(ELogVerbosity::Verbose);
	FLog::SetSink(Host.Log);
	SetAssertHandler(Host.CheckFailed);
	OutInfo.Image = FTypeIds::GetImage();
	GetClasses(OutInfo.Classes);
}
