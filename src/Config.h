#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace Config
{
	struct Settings
	{
		// DirectInput scan code for toggling blacklist on the highlighted ingredient.
		// Default: 0x30 (B key).
		std::uint32_t blacklistHotkeyScanCode = 0x30;
		std::unordered_map<std::uint32_t,std::uint32_t> reserve;
        bool debugLogging = false;
        double        optimizerTimeBudgetMs = 15.0;
		std::string   catBestSingle = "单瓶最贵配方";
		std::string   catBestGlobal = "整体最赚配方";
		std::string   catBlacklist = "黑名单材料";
	};

	const Settings& Get();
	void            Load(const std::filesystem::path& a_iniPath);
}
