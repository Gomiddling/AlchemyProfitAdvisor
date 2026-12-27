#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_set>

namespace Blacklist
{
	struct EntryKey
	{
		std::string   pluginName;   // lowercase filename, e.g. "skyrim.esm"
		std::uint32_t localFormID = 0;

		bool operator==(const EntryKey& a_other) const noexcept = default;
	};

	void Load(const std::filesystem::path& a_path);
	void Save(const std::filesystem::path& a_path);

	bool Contains(RE::FormID a_formID);
	bool Contains(const RE::IngredientItem* a_ingredient);

	enum class Change { Added, Removed, Failed, SessionAdded, SessionRemoved };
	Change Toggle(const RE::IngredientItem* a_ingredient, const std::filesystem::path& a_path);

	std::size_t Size();
}
