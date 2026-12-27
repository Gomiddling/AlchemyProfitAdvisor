#pragma once
#include <filesystem>
#include <fstream>
#include <string_view>
#include <windows.h>

namespace Storage {
    inline bool Replace(const std::filesystem::path& file, std::string_view data)
    {
        std::error_code ec;
        if (!file.parent_path().empty()) std::filesystem::create_directories(file.parent_path(), ec);
        if (ec) return false;
        auto tmp = file;
        tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        if (out && MoveFileExW(tmp.c_str(), file.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        std::filesystem::remove(tmp, ec);
        return false;
    }
}
