#pragma once

#if defined(UWU_PLATFORM_WINDOWS) && !defined(UWU_NO_ENTRY_POINT)

extern UwU_Engine::Application* UwU_Engine::CreateApplication();

int main(int argc, char** argv)
{
	UwU_Engine::Logger::Init();

	auto app = UwU_Engine::CreateApplication();
	app->Run();
	delete app;

	UwU_Engine::Logger::Shutdown();
}

#endif
