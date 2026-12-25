#pragma once
#include "Core.h"

namespace UwU_Engine::CrashReporter
{
    UWU_API void Install(int argc, char** argv);
    const char* SessionId();
    bool SmokeTest();
}
