#pragma once

#include <chrono>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string_view>
#include <Windows.h>

namespace UwU_Engine
{
    inline std::u8string CapturePathTemplate(const std::filesystem::path& directory, std::string name,
        std::chrono::system_clock::time_point now, std::error_code& error)
    {
        // The name is a single UTF-8 filename component. RenderDoc strips extensions.
        if (name.find_first_not_of(" .") == std::string::npos) name = "Sandbox";
        for (char& c : name)
            if (static_cast<unsigned char>(c) < 32 || std::string_view{"<>:\"/\\|?*."}.find(c) != std::string_view::npos)
                c = '_';

        using namespace std::chrono;
        const auto secondsPart = floor<seconds>(now);
        const auto time = system_clock::to_time_t(secondsPart);
        std::tm local{};
        if (localtime_s(&local, &time) != 0)
        {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
#ifdef _DEBUG
        constexpr auto build = "_Debug";
#else
        constexpr auto build = "_Release";
#endif
        std::ostringstream stem;
        stem << name << build << std::put_time(&local, "_%Y-%m-%d_%H-%M-%S_")
             << std::setfill('0') << std::setw(3) << duration_cast<milliseconds>(now - secondsPart).count()
             << "_p" << GetCurrentProcessId();
        const auto base = stem.str();
        // Separate running processes by PID and handle repeated timestamps or reused PIDs on disk.
        for (unsigned index = 1; ; ++index)
        {
            const auto candidate = index == 1 ? base : base + "_" + std::to_string(index);
            const auto path = directory / std::u8string(candidate.begin(), candidate.end());
            auto file = path;
            file += L"_capture.rdc";
            if (!std::filesystem::exists(file, error))
                return error ? std::u8string{} : path.u8string();
        }
    }
}
