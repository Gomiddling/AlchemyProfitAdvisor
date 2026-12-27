#include "Config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <cmath>
#include <sstream>

namespace Config
{
	namespace
	{
		Settings g_settings;

		std::string Trim(std::string a_s)
		{
			auto notSpace = [](unsigned char c) { return !std::isspace(c); };
			a_s.erase(a_s.begin(), std::find_if(a_s.begin(), a_s.end(), notSpace));
			a_s.erase(std::find_if(a_s.rbegin(), a_s.rend(), notSpace).base(), a_s.end());
			return a_s;
		}
	}

	const Settings& Get()
	{
		return g_settings;
	}

	void Load(const std::filesystem::path& a_iniPath)
	{
		g_settings = Settings{};
        std::ifstream in(a_iniPath, std::ios::binary);
		if (!in.is_open()) {
			return;
		}

		std::string line;
		bool        firstLine = true;
		while (std::getline(in, line)) {
			if (firstLine) {
				firstLine = false;
				// Strip UTF-8 BOM if present.
				if (line.size() >= 3 &&
					static_cast<unsigned char>(line[0]) == 0xEF &&
					static_cast<unsigned char>(line[1]) == 0xBB &&
					static_cast<unsigned char>(line[2]) == 0xBF) {
					line.erase(0, 3);
				}
			}
			line = Trim(std::move(line));
			if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') {
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			auto key = Trim(line.substr(0, eq));
			auto val = Trim(line.substr(eq + 1));

			if (key == "bDebugLogging") {
                g_settings.debugLogging = val == "1" || val == "true";
            } else if (key.starts_with("Reserve.")) {
                const auto sep=key.rfind('|');
                if (sep==std::string::npos || sep<=8 || val.empty() || val.find_first_not_of("0123456789")!=std::string::npos) continue;
                try {
                    const auto id=Trim(key.substr(sep+1));
                    if (id.empty() || id.front()=='-' || id.front()=='+') continue;
                    std::size_t end=0;
                    const auto local=std::stoul(id,&end,16);
                    if (end!=id.size() || local>0xffffff) continue;
                    if (auto* dh=RE::TESDataHandler::GetSingleton()) {
                        if (auto* form=dh->LookupForm(local,Trim(key.substr(8,sep-8)))) {
                            const auto amount=std::stoul(val);
                            if (amount) g_settings.reserve[form->GetFormID()]=amount;
                            else g_settings.reserve.erase(form->GetFormID());
                        }
                    }
                } catch (...) {}
            } else if (key == "iBlacklistHotkeyScanCode" || key == "BlacklistHotkeyScanCode") {
				try {
					std::size_t end = 0;
                    if (val.empty() || val.front()=='-' || val.front()=='+') continue;
                    auto code = std::stoul(val, &end, 0);
                    if (end == val.size() && code <= 255) g_settings.blacklistHotkeyScanCode = code;
				} catch (...) {}
			} else if (key == "fOptimizerTimeBudgetMs" || key == "OptimizerTimeBudgetMs") {
				try {
					std::size_t end = 0;
                    auto ms = std::stod(val, &end);
                    if (end == val.size() && std::isfinite(ms))
                        g_settings.optimizerTimeBudgetMs = std::clamp(ms, 1.0, 200.0);
				} catch (...) {}
			} else if (key == "sCategoryBestSingle" && !val.empty()) {
				g_settings.catBestSingle = std::move(val);
			} else if (key == "sCategoryBestGlobal" && !val.empty()) {
				g_settings.catBestGlobal = std::move(val);
			} else if (key == "sCategoryBlacklist" && !val.empty()) {
				g_settings.catBlacklist = std::move(val);
			}
		}
	}
}
