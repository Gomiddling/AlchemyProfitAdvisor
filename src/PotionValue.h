#pragma once

#include <cstdint>
#include <vector>

namespace PotionValue
{
	// Context for evaluating candidate recipes using Skyrim's OWN native value calculation.
	struct EvaluationContext
	{
		RE::PlayerCharacter*                   player = nullptr;
		RE::AlchemyItem*                       scratchPotion = nullptr;
		bool                                   hasPurityPerk = false;
		bool                                   hasPhysician = false;
		bool                                   hasBenefactor = false;
		bool                                   hasPoisoner = false;
        bool                                   logEffects = false;
		float                                  baseAlchemyPower = 1.0f;
		float                                  rawPerkMult = 1.0f;
		std::vector<const RE::IngredientItem*> ingredients;
		std::uint32_t                          defaultPotionFlags = 0;

		bool Initialize(
			RE::PlayerCharacter*                          a_player,
			bool                                          a_hasPurityPerk,
			const std::vector<const RE::IngredientItem*>& a_ingredients);

		void Shutdown();
	};

	// Evaluate the native Skyrim gold value of combining 2 or 3 ingredients (indices into
	// EvaluationContext::ingredients) using ONLY their unlocked (known) effects.
	std::uint32_t EvaluateIndices(const std::vector<std::size_t>& a_indices, void* a_userData);

	// Log the real engine-created AlchemyMenu::resultPotion gold value vs our evaluator
	// whenever the player manually selects 2-3 ingredients, so we can verify exact parity in logs.
	void LogResultPotionParity(RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu);

	void ResetScratchPotion();
}
