#pragma once

#include <cstdint>
#include <vector>
#include <unordered_map>

namespace AlchemyOptimizer
{
	struct IngredientInput
	{
		std::uint32_t formID = 0;
		std::uint32_t count = 0;
		std::uint32_t baseValue = 0;
		// Distinct EffectSetting pointers/IDs for unlocked effects (max 4 in vanilla).
		// Using uint64_t keeps the optimizer completely decoupled from Skyrim headers for unit testing.
		std::vector<std::uint64_t> knownEffects;
	};

	struct CandidateRecipe
	{
		// Indices into the filtered (non-blacklisted, count > 0) ingredients array.
		// Sorted strictly ascending. Length is 2 or 3.
		std::vector<std::size_t> indices;
		std::uint32_t            goldValue = 0;
		std::uint32_t            minCount = 0;
		std::uint64_t            totalBaseValue = 0;
	};

	struct PlanEntry
	{
		std::vector<std::uint32_t> formIDs;
		std::uint32_t quantity = 0;
	};

	std::uint32_t Consumed(const PlanEntry& recipe,
        const std::unordered_map<std::uint32_t,std::uint32_t>& before,
        const std::vector<IngredientInput>& now);

    struct OptimizationResult
	{
        std::vector<PlanEntry> plan;
		// Best single potion recipe (highest goldValue). Empty if no valid recipe exists.
		std::vector<std::uint32_t> bestSingleFormIDs;
		std::uint32_t              bestSingleValue = 0;

		// Highest-value recipe appearing in the global-profit-maximizing plan.
		std::vector<std::uint32_t> bestGlobalFormIDs;
		std::uint32_t              bestGlobalRecipeValue = 0;
		std::uint32_t              bestGlobalRecipeQty = 0;
		std::uint64_t              bestGlobalTotalGold = 0;
		std::uint32_t              bestGlobalTotalPotions = 0;

		std::size_t evaluatedRecipes = 0;
		std::size_t retainedRecipes = 0;
	};

	// Callback supplied by the game layer that computes the TRUE native Skyrim potion gold value
	// for a 2- or 3-ingredient recipe (indices into the input ingredient vector).
	// Return 0 if the ingredients produce no valid potion.
	using ValueEvaluator = std::uint32_t (*)(const std::vector<std::size_t>& a_indices, void* a_userData);

	// Check whether at least two ingredients share a known effect (fast pre-filter before calling engine).
	bool HasSharedKnownEffect(const std::vector<IngredientInput>& a_ingredients, const std::vector<std::size_t>& a_indices);

	// Generate valid 2- and 3-ingredient candidate recipes (evaluated via a_eval), prune strictly
	// dominated 3-ingredient recipes (whose value <= best of its three 2-ingredient sub-recipes),
	// and solve both:
	//   1) Single-bottle maximum value
	//   2) Global multi-bottle inventory profit maximization
	OptimizationResult Solve(
		const std::vector<IngredientInput>& a_ingredients,
		ValueEvaluator                      a_eval,
		void*                               a_userData,
		double                              a_timeBudgetMs = 15.0,
        const std::vector<PlanEntry>& previous = {});
}
