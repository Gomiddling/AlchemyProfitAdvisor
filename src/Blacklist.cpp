#include "Blacklist.h"
#include "Storage.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <mutex>
#include <sstream>

namespace Blacklist
{
	namespace
	{
		std::mutex                    g_mutex;
        bool g_readFailed = false;
		std::unordered_set<RE::FormID> g_resolvedFormIDs;
		std::vector<EntryKey>         g_entries;
		std::filesystem::path         g_loadedPath;

		std::string ToLower(std::string a_s)
		{
			std::transform(a_s.begin(), a_s.end(), a_s.begin(), [](unsigned char c) {
				return static_cast<char>(std::tolower(c));
			});
			return a_s;
		}

		std::string Trim(std::string a_s)
		{
			auto notSpace = [](unsigned char c) { return !std::isspace(c); };
			a_s.erase(a_s.begin(), std::find_if(a_s.begin(), a_s.end(), notSpace));
			a_s.erase(std::find_if(a_s.rbegin(), a_s.rend(), notSpace).base(), a_s.end());
			return a_s;
		}

		bool MakeKey(RE::FormID a_formID, EntryKey& a_out)
		{
			auto* form = RE::TESForm::LookupByID(a_formID);
			if (!form) {
				return false;
			}
			auto* file = form->GetFile(0);
			if (!file || !file->fileName[0]) {
				return false;
			}
			a_out.pluginName = ToLower(file->fileName);
			if (file->IsLight()) {
				a_out.localFormID = a_formID & 0x00000FFFu;
			} else {
				a_out.localFormID = a_formID & 0x00FFFFFFu;
			}
			return true;
		}

		void RebuildResolvedLocked()
		{
			g_resolvedFormIDs.clear();
			auto* dh = RE::TESDataHandler::GetSingleton();
			if (!dh) {
				return;
			}
			for (const auto& entry : g_entries) {
				if (auto* form = dh->LookupForm(entry.localFormID, entry.pluginName)) {
					g_resolvedFormIDs.insert(form->GetFormID());
				}
			}
		}

		bool SaveLocked(const std::filesystem::path& a_path)
		{
            if (g_readFailed) return false;
            std::ostringstream out;
			out << "# AlchemyProfitAdvisor Blacklist (PluginName|LocalFormIDHex)\n";
			out << "# In-game: hover an ingredient in Alchemy Menu and press the hotkey (default B).\n";
			for (const auto& e : g_entries) {
				char buf[32]{};
				std::snprintf(buf, sizeof(buf), "%X", e.localFormID);
				out << e.pluginName << "|0x" << buf << "\n";
			}
            if (Storage::Replace(a_path, out.str())) return true;
            logger::error("Blacklist write failed");
            return false;
        }
    }

    void Load(const std::filesystem::path& a_path)
	{
		std::scoped_lock lk(g_mutex);
		g_loadedPath = a_path;
		g_entries.clear();
        g_readFailed = false;

		std::ifstream in(a_path, std::ios::binary);
		if (!in.is_open()) {
			std::error_code ec;
            if (std::filesystem::exists(a_path, ec) || ec) {
                g_readFailed = true;
                logger::error("Cannot read existing blacklist; refusing to overwrite");
            } else {
                SaveLocked(a_path);
            }
            RebuildResolvedLocked();
			return;
		}

		std::string line;
		bool        firstLine = true;
		while (std::getline(in, line)) {
			if (firstLine) {
				firstLine = false;
				if (line.size() >= 3 &&
					static_cast<unsigned char>(line[0]) == 0xEF &&
					static_cast<unsigned char>(line[1]) == 0xBB &&
					static_cast<unsigned char>(line[2]) == 0xBF) {
					line.erase(0, 3);
				}
			}
			line = Trim(std::move(line));
			if (line.empty() || line[0] == '#' || line[0] == ';') {
				continue;
			}
			const auto sep = line.find('|');
			if (sep == std::string::npos) {
				continue;
			}
			EntryKey key;
			key.pluginName = ToLower(Trim(line.substr(0, sep)));
			const auto idStr = Trim(line.substr(sep + 1));
			if (key.pluginName.empty() || idStr.empty()) {
				continue;
			}
			try {
				std::size_t end = 0;
                if (idStr.front() == '-' || idStr.front() == '+') continue;
                key.localFormID = std::stoul(idStr, &end, 16);
                if (end != idStr.size() || key.localFormID > 0xffffff) continue;
			} catch (...) {
				continue;
			}
			if (std::find(g_entries.begin(), g_entries.end(), key) == g_entries.end()) {
				g_entries.push_back(std::move(key));
			}
		}

        if (in.bad()) {
            g_readFailed = true;
            logger::error("Incomplete blacklist read; refusing to overwrite");
        }
        RebuildResolvedLocked();
        logger::info("Loaded {} blacklisted ingredients from {}", g_entries.size(), a_path.string());
	}

	void Save(const std::filesystem::path& a_path)
	{
		std::scoped_lock lk(g_mutex);
		SaveLocked(a_path);
	}

	bool Contains(RE::FormID a_formID)
	{
		std::scoped_lock lk(g_mutex);
		return g_resolvedFormIDs.contains(a_formID);
	}

	bool Contains(const RE::IngredientItem* a_ingredient)
	{
		if (!a_ingredient) {
			return false;
		}
		return Contains(a_ingredient->GetFormID());
	}

	Change Toggle(const RE::IngredientItem* a_ingredient, const std::filesystem::path& a_path)
	{
		if (!a_ingredient) {
			return Change::Failed;
		}
		const auto formID = a_ingredient->GetFormID();
		std::scoped_lock lk(g_mutex);

		EntryKey key;
		if (!MakeKey(formID, key)) {
			// Fallback: just toggle in-memory runtime set if form has no owning file.
			if (g_resolvedFormIDs.erase(formID) > 0) {
				return Change::SessionRemoved;
			}
			g_resolvedFormIDs.insert(formID);
			return Change::SessionAdded;
		}

		auto oldEntries = g_entries;
        auto oldIDs = g_resolvedFormIDs;
        auto it = std::find(g_entries.begin(), g_entries.end(), key);
		bool added = false;
		if (it != g_entries.end()) {
			g_entries.erase(it);
			g_resolvedFormIDs.erase(formID);
			added = false;
		} else {
			g_entries.push_back(std::move(key));
			g_resolvedFormIDs.insert(formID);
			added = true;
		}

		if (!SaveLocked(a_path.empty() ? g_loadedPath : a_path)) {
            g_entries.swap(oldEntries);
            g_resolvedFormIDs.swap(oldIDs);
            return Change::Failed;
        }
        return added ? Change::Added : Change::Removed;
	}

	std::size_t Size()
	{
		std::scoped_lock lk(g_mutex);
		return g_resolvedFormIDs.size();
	}
}
