#include "Optimizer.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <numeric>
#include <map>
#include <unordered_map>

namespace AlchemyOptimizer
{
	namespace
	{
		bool SharesAnyEffect(const IngredientInput& a_a, const IngredientInput& a_b)
		{
			for (const auto ea : a_a.knownEffects) {
				for (const auto eb : a_b.knownEffects) {
					if (ea == eb) {
						return true;
					}
				}
			}
			return false;
		}

		bool PairBetter(const CandidateRecipe& a_lhs, const CandidateRecipe& a_rhs)
		{
			if (a_lhs.goldValue != a_rhs.goldValue) {
				return a_lhs.goldValue > a_rhs.goldValue;
			}
			// 1. Prefer 2-ingredient recipes over 3-ingredient recipes when tied (saves a material).
			if (a_lhs.indices.size() != a_rhs.indices.size()) {
				return a_lhs.indices.size() < a_rhs.indices.size();
			}
			// 2. Prefer recipes with higher minimum stock so rare ingredients are preserved.
			if (a_lhs.minCount != a_rhs.minCount) {
				return a_lhs.minCount > a_rhs.minCount;
			}
			// 3. Prefer recipes using cheaper base ingredients.
			if (a_lhs.totalBaseValue != a_rhs.totalBaseValue)
                return a_lhs.totalBaseValue < a_rhs.totalBaseValue;
            return a_lhs.indices < a_rhs.indices;
		}

		CandidateRecipe MakeRecipe(
			std::vector<std::size_t>            a_indices,
			std::uint32_t                       a_goldValue,
			const std::vector<IngredientInput>& a_ingredients)
		{
			CandidateRecipe r;
			r.minCount = std::numeric_limits<std::uint32_t>::max();
			r.totalBaseValue = 0;
			for (const auto idx : a_indices) {
				r.minCount = (std::min)(r.minCount, a_ingredients[idx].count);
				r.totalBaseValue += a_ingredients[idx].baseValue;
			}
			if (r.minCount == std::numeric_limits<std::uint32_t>::max()) {
				r.minCount = 0;
			}
			r.indices = std::move(a_indices);
			r.goldValue = a_goldValue;
			return r;
		}

		std::uint64_t PackPairKey(std::size_t a_i, std::size_t a_j)
		{
			return (static_cast<std::uint64_t>(a_i) << 32) | static_cast<std::uint64_t>(a_j);
		}

		std::uint32_t MaxCraftable(const CandidateRecipe& a_r, const std::vector<std::uint32_t>& a_remaining)
		{
			std::uint32_t q = std::numeric_limits<std::uint32_t>::max();
			for (const auto idx : a_r.indices) {
				q = std::min(q, a_remaining[idx]);
			}
			return q == std::numeric_limits<std::uint32_t>::max() ? 0 : q;
		}

		void ApplyRecipe(
			const CandidateRecipe&      a_r,
			std::uint32_t               a_qty,
			std::vector<std::uint32_t>& a_remaining,
			int                         a_sign)
		{
			for (const auto idx : a_r.indices) {
				if (a_sign < 0) {
					a_remaining[idx] -= a_qty;
				} else {
					a_remaining[idx] += a_qty;
				}
			}
		}

		struct Solution
		{
			std::vector<std::uint32_t> counts;  // length = recipes.size()
			std::vector<std::uint32_t> remaining;
			std::uint64_t              totalGold = 0;

			void RefillGreedyByOrder(
				const std::vector<CandidateRecipe>& a_recipes,
				const std::vector<std::size_t>&     a_order)
			{
				for (const auto rIdx : a_order) {
					const auto& r = a_recipes[rIdx];
					const auto  q = MaxCraftable(r, remaining);
					if (q > 0) {
						counts[rIdx] += q;
						ApplyRecipe(r, q, remaining, -1);
						totalGold += static_cast<std::uint64_t>(q) * r.goldValue;
					}
				}
			}
		};

		// Refill using dynamic shadow prices (value - sum of dual prices of ingredients).
		// Helps pack combinations like A+D (1000) + B+C (900) = 1900 ahead of A+B+C (1500).
		Solution BuildShadowPriceSolution(
			const std::vector<CandidateRecipe>& a_recipes,
			const std::vector<std::uint32_t>&   a_initialCounts,
			const std::vector<double>&          a_shadowPrices)
		{
			Solution sol;
			sol.counts.assign(a_recipes.size(), 0);
			sol.remaining = a_initialCounts;

			std::vector<std::size_t> order(a_recipes.size());
			std::iota(order.begin(), order.end(), 0);
			std::vector<double> score(order.size());
            for (auto r : order) {
                score[r] = a_recipes[r].goldValue;
                for (auto i : a_recipes[r].indices) score[r] -= a_shadowPrices[i];
            }
            std::sort(order.begin(), order.end(), [&](auto l, auto r) {
                if (score[l] != score[r]) return score[l] > score[r];
                return PairBetter(a_recipes[l], a_recipes[r]);
			});

			sol.RefillGreedyByOrder(a_recipes, order);
			return sol;
		}

		// Solve independent small components exactly. Mixed-radix digits
        // encode available quantities. Only commit fully computed plans.
        void ImproveComponents(Solution& plan, const std::vector<CandidateRecipe>& recipes,
            const std::vector<std::size_t>& order, const std::vector<std::uint32_t>& stock,
            std::chrono::steady_clock::time_point deadline)
        {
            std::vector<std::vector<std::size_t>> incident(stock.size());
            for (auto r : order)
                for (auto i : recipes[r].indices) incident[i].push_back(r);
            std::vector<bool> seen(stock.size()), used(recipes.size());
            std::vector<std::size_t> stride(stock.size());
            for (std::size_t root=0; root<stock.size(); ++root) {
                if (seen[root] || incident[root].empty()) continue;
                if (std::chrono::steady_clock::now() >= deadline) return;
                std::vector<std::size_t> nodes{root}, ids;
                seen[root]=true;
                for (std::size_t k=0; k<nodes.size(); ++k) {
                    for (auto r : incident[nodes[k]]) {
                        if (used[r]) continue;
                        used[r]=true;
                        ids.push_back(r);
                        for (auto i : recipes[r].indices) {
                            if (!seen[i]) { seen[i]=true; nodes.push_back(i); }
                        }
                    }
                }
                if (ids.size()<2) continue;
                std::size_t states=1;
                for (auto i : nodes) {
                    stride[i]=states;
                    const auto radix=std::size_t(stock[i])+1;
                    if (radix>32768/states) { states=0; break; }
                    states*=radix;
                }
                if (!states || states*ids.size()>600000) continue;
                std::sort(ids.begin(),ids.end(),[&](auto a,auto b){return PairBetter(recipes[a],recipes[b]);});
                std::vector<std::uint64_t> value(states);
                std::vector<std::size_t> pick(states,recipes.size());
                for (std::size_t state=1; state<states; ++state) {
                    if ((state&15)==0 && std::chrono::steady_clock::now()>=deadline) return;
                    for (auto r : ids) {
                        auto prev=state;
                        bool fits=true;
                        for (auto i : recipes[r].indices) {
                            if ((state/stride[i])%(std::size_t(stock[i])+1)==0) {fits=false; break;}
                            prev-=stride[i];
                        }
                        if (fits && value[prev]+recipes[r].goldValue>value[state]) {
                            value[state]=value[prev]+recipes[r].goldValue;
                            pick[state]=r;
                        }
                    }
                }
                std::uint64_t old=0;
                for (auto r : ids) old+=std::uint64_t(plan.counts[r])*recipes[r].goldValue;
                if (value.back()<=old) continue;
                plan.totalGold+=value.back()-old;
                for (auto r : ids) plan.counts[r]=0;
                for (auto i : nodes) plan.remaining[i]=stock[i];
                for (auto state=states-1; pick[state]!=recipes.size();) {
                    const auto r=pick[state];
                    ++plan.counts[r];
                    for (auto i : recipes[r].indices) { --plan.remaining[i]; state-=stride[i]; }
                }
            }
        }

        // Try inserting a blocked recipe by releasing one unit from each
        // conflicting recipe. Accept only complete, strictly better plans.
        void Exchange(Solution& plan, const std::vector<CandidateRecipe>& recipes,
            const std::vector<std::size_t>& order, std::chrono::steady_clock::time_point deadline, bool expand)
        {
            const auto limit=(std::min)(order.size(),std::size_t(96));
            for (std::size_t k=0; k<limit; ++k) {
                if (std::chrono::steady_clock::now()>=deadline) return;
                const auto target=order[k];
                if ((plan.counts[target] != 0) != expand) continue;
                auto trial=plan;
                for (auto i : recipes[target].indices) {
                    if (trial.remaining[i]) continue;
                    for (auto it=order.rbegin(); it!=order.rend(); ++it) {
                        if (*it == target || !trial.counts[*it]) continue;
                        const auto& r=recipes[*it];
                        if (std::find(r.indices.begin(),r.indices.end(),i)==r.indices.end()) continue;
                        --trial.counts[*it];
                        trial.totalGold-=r.goldValue;
                        ApplyRecipe(r,1,trial.remaining,+1);
                        break;
                    }
                }
                if (!MaxCraftable(recipes[target],trial.remaining)) continue;
                ApplyRecipe(recipes[target],1,trial.remaining,-1);
                trial.counts[target]++;
                trial.totalGold+=recipes[target].goldValue;
                trial.RefillGreedyByOrder(recipes,order);
                if (trial.totalGold>plan.totalGold) plan=std::move(trial);
            }
        }

        // Local search: try removing 1 unit of a used recipe and greedily refilling.
		// Focus on high-value ingredients within the remaining budget.
		// Uses multiple candidate fill orders (value desc, value/size desc) under a strict time budget.
		void LocalSearch(
			Solution&                                     a_sol,
			const std::vector<CandidateRecipe>&           a_recipes,
			const std::vector<std::size_t>&               a_orderByValue,
			const std::vector<std::size_t>&               a_orderByDensity,
			const std::chrono::steady_clock::time_point& a_deadline)
		{
			// Restrict removals to recipes actually used, including low-ranked pairs.

			bool improved = true;
			while (improved && std::chrono::steady_clock::now() < a_deadline) {
				improved = false;

				// 1-recipe removal (single unit) + greedy refill
				for (std::size_t p = 0; p < a_orderByValue.size(); ++p) {
					if (std::chrono::steady_clock::now() >= a_deadline) {
						return;
					}
					const std::size_t rIdx = a_orderByValue[p];
					if (a_sol.counts[rIdx] == 0) {
						continue;
					}

					const std::uint32_t removeQty = 1;
					const auto&         r = a_recipes[rIdx];

					// Build a quick delta trial
					auto trial = a_sol;
					trial.counts[rIdx] -= removeQty;
					ApplyRecipe(r, removeQty, trial.remaining, +1);
					trial.totalGold -= static_cast<std::uint64_t>(removeQty) * r.goldValue;

					// Refill excluding rIdx first so we genuinely explore alternatives
					std::vector<std::size_t> tryList;
					for (std::size_t k = 0; k < a_orderByValue.size(); ++k) {
						const auto cand = a_orderByValue[k];
						if (cand == rIdx) {
							continue;
						}
						if (MaxCraftable(a_recipes[cand], trial.remaining) > 0) {
							tryList.push_back(cand);
                            if (tryList.size() == 24) break;
						}
					}

					// Try filling with each feasible partner first (handles A+B+C -> {A+D, B+C} cleanly)
					const std::size_t maxFirstChoices = std::min<std::size_t>(tryList.size(), 24);
					bool              foundBetter = false;
					for (std::size_t fi = 0; fi < maxFirstChoices; ++fi) {
						if (std::chrono::steady_clock::now() >= a_deadline) return;
                        const auto first = tryList[fi];
						auto       sub = trial;
						const auto fq = MaxCraftable(a_recipes[first], sub.remaining);
						if (fq == 0) {
							continue;
						}
						sub.counts[first] += 1;
						ApplyRecipe(a_recipes[first], 1, sub.remaining, -1);
						sub.totalGold += a_recipes[first].goldValue;
						sub.RefillGreedyByOrder(a_recipes, a_orderByValue);
						if (sub.totalGold > a_sol.totalGold) {
							a_sol = std::move(sub);
							improved = true;
							foundBetter = true;
							break;
						}
					}
					if (foundBetter) {
						break;
					}

					// Also try pure density refill
					trial.RefillGreedyByOrder(a_recipes, a_orderByDensity);
					if (trial.totalGold > a_sol.totalGold) {
						a_sol = std::move(trial);
						improved = true;
						break;
					}
				}
			}
		}
	}

	bool HasSharedKnownEffect(
		const std::vector<IngredientInput>& a_ingredients,
		const std::vector<std::size_t>&     a_indices)
	{
		if (a_indices.size() == 2) {
			return SharesAnyEffect(a_ingredients[a_indices[0]], a_ingredients[a_indices[1]]);
		}
		if (a_indices.size() == 3) {
			return SharesAnyEffect(a_ingredients[a_indices[0]], a_ingredients[a_indices[1]]) ||
			       SharesAnyEffect(a_ingredients[a_indices[0]], a_ingredients[a_indices[2]]) ||
			       SharesAnyEffect(a_ingredients[a_indices[1]], a_ingredients[a_indices[2]]);
		}
		return false;
	}

	std::uint32_t Consumed(const PlanEntry& recipe,
        const std::unordered_map<std::uint32_t,std::uint32_t>& before,
        const std::vector<IngredientInput>& now)
    {
        if (recipe.formIDs.empty()) return 0;
        auto qty=recipe.quantity;
        for (auto id : recipe.formIDs) {
            auto old=before.find(id);
            if (old==before.end()) return 0;
            auto item=std::find_if(now.begin(),now.end(),[id](const auto& i){ return i.formID==id; });
            auto count=item==now.end()?0u:item->count;
            if (count>=old->second) return 0;
            qty=std::min(qty,old->second-count);
        }
        return qty;
    }

    OptimizationResult Solve(
		const std::vector<IngredientInput>& a_ingredients,
		ValueEvaluator                      a_eval,
		void*                               a_userData,
		double                              a_timeBudgetMs,
        const std::vector<PlanEntry>& previous)
	{
		OptimizationResult result;
		if (!a_eval || a_ingredients.size() < 2) {
			return result;
		}

		const auto deadline =
			std::chrono::steady_clock::now() +
			std::chrono::duration_cast<std::chrono::steady_clock::duration>(
				std::chrono::duration<double, std::milli>(a_timeBudgetMs));

		// Build adjacency bitsets/lists of ingredients that share at least one known effect.
		const std::size_t n = a_ingredients.size();
		std::vector<std::vector<std::size_t>> neighbors(n);
		for (std::size_t i = 0; i < n; ++i) {
			if (a_ingredients[i].count == 0 || a_ingredients[i].knownEffects.empty()) {
				continue;
			}
			for (std::size_t j = i + 1; j < n; ++j) {
				if (a_ingredients[j].count == 0 || a_ingredients[j].knownEffects.empty()) {
					continue;
				}
				if (SharesAnyEffect(a_ingredients[i], a_ingredients[j])) {
					neighbors[i].push_back(j);
					neighbors[j].push_back(i);
				}
			}
		}

		// 1) Evaluate all valid 2-ingredient pairs.
		std::vector<CandidateRecipe>                 recipes;
		// Compact lookup for ordinary inventories. Fall back to sparse storage
        // above 512 ingredients so an oversized mod list cannot force a huge matrix.
        std::vector<std::uint32_t> table(n <= 512 ? n*n : 0);
        std::unordered_map<std::uint64_t, std::uint32_t> pairValue;

		for (std::size_t i = 0; i < n; ++i) {
			for (const auto j : neighbors[i]) {
				if (j <= i) {
					continue;
				}
				std::vector<std::size_t> idxs{ i, j };
				const std::uint32_t      val = a_eval(idxs, a_userData);
				++result.evaluatedRecipes;
				if (!table.empty()) {
                    table[i*n+j] = val;
                    table[j*n+i] = 1; // lower triangle records the edge even if value is zero
                } else pairValue[PackPairKey(i, j)] = val;
				if (val > 0) {
					recipes.push_back(MakeRecipe(std::move(idxs), val, a_ingredients));
				}
			}
		}

		// 2) Evaluate connected 3-ingredient triples (at least two pairs share effects).
		// Skip triples whose value <= max of its three 2-ingredient sub-recipes (strict dominance pruning).
		const auto getPairVal = [&](std::size_t a_a, std::size_t a_b) -> std::uint32_t {
			if (!table.empty()) return table[a_a*n+a_b];
            const auto it = pairValue.find(PackPairKey(a_a, a_b));
			return it != pairValue.end() ? it->second : 0;
		};

		// Every connected triple has a center linked to both other ingredients.
        // Neighbors are sorted by construction. In triangles only the lowest
        // index acts as center. A zero-valued pair still counts as an edge.
        // Only retained triples need their own storage.
        std::vector<std::size_t> triple(3);
        for (std::size_t center = 0; center < n; ++center) {
            const auto& links = neighbors[center];
            for (std::size_t x = 0; x < links.size(); ++x) {
                const auto a = links[x];
                for (std::size_t y = x + 1; y < links.size(); ++y) {
                    const auto b = links[y];
                    if (a < center && (!table.empty() ? table[b*n+a] != 0 : pairValue.contains(PackPairKey(a, b)))) {
                        continue;
                    }
                    const auto lo = std::min(a, center);
                    const auto hi = std::max(b, center);
                    const auto mid = center < a ? a : (center > b ? b : center);
                    const auto bestSub = std::max({
                        getPairVal(lo, mid), getPairVal(lo, hi), getPairVal(mid, hi) });
                    triple[0] = lo;
                    triple[1] = mid;
                    triple[2] = hi;
                    const auto val = a_eval(triple, a_userData);
                    ++result.evaluatedRecipes;
                    if (val > bestSub) {
                        recipes.push_back(MakeRecipe(triple, val, a_ingredients));
                    }
                }
            }
        }

        result.retainedRecipes = recipes.size();
		if (recipes.empty()) {
			return result;
		}

		// Sort orders for greedy & local search.
		std::vector<std::size_t> orderByValue(recipes.size());
		std::iota(orderByValue.begin(), orderByValue.end(), 0);
		std::sort(orderByValue.begin(), orderByValue.end(), [&](std::size_t a_lhs, std::size_t a_rhs) {
			return PairBetter(recipes[a_lhs], recipes[a_rhs]);
		});

		std::vector<std::size_t> orderByDensity(recipes.size());
		std::iota(orderByDensity.begin(), orderByDensity.end(), 0);
		std::sort(orderByDensity.begin(), orderByDensity.end(), [&](std::size_t a_lhs, std::size_t a_rhs) {
			const auto& rl = recipes[a_lhs];
			const auto& rr = recipes[a_rhs];
			const double dl = static_cast<double>(rl.goldValue) / static_cast<double>(rl.indices.size());
			const double dr = static_cast<double>(rr.goldValue) / static_cast<double>(rr.indices.size());
			if (dl != dr) {
				return dl > dr;
			}
			return PairBetter(rl, rr);
		});

		// Mode 1: Single-bottle max value
		const auto& bestSingle = recipes[orderByValue[0]];
		result.bestSingleValue = bestSingle.goldValue;
		for (const auto idx : bestSingle.indices) {
			result.bestSingleFormIDs.push_back(a_ingredients[idx].formID);
		}

		// Mode 2: Global inventory max profit
		std::vector<std::uint32_t> initialCounts(n, 0);
		for (std::size_t i = 0; i < n; ++i) {
			initialCounts[i] = a_ingredients[i].count;
		}

		// Pass A: greedy by total value
		Solution bestSol;
		bestSol.counts.assign(recipes.size(), 0);
		bestSol.remaining = initialCounts;
		bestSol.RefillGreedyByOrder(recipes, orderByValue);

		// Pass B: greedy by value per ingredient
		{
			Solution densitySol;
			densitySol.counts.assign(recipes.size(), 0);
			densitySol.remaining = initialCounts;
			densitySol.RefillGreedyByOrder(recipes, orderByDensity);
			if (densitySol.totalGold > bestSol.totalGold) {
				bestSol = std::move(densitySol);
			}
		}

		// Pass C: iterative shadow-price (Lagrangian-inspired) greedy passes
		std::vector<double> shadowPrices(n, 0.0);
		const std::vector<double> alphas{ 0.25, 0.45, 0.65, 0.85 };
		for (const double alpha : alphas) {
			if (std::chrono::steady_clock::now() >= deadline) {
				break;
			}
			std::fill(shadowPrices.begin(), shadowPrices.end(), 0.0);
			// Initialize shadow price of each ingredient to alpha * max per-ingredient value of recipes containing it.
			for (const auto& r : recipes) {
				const double share = static_cast<double>(r.goldValue) / static_cast<double>(r.indices.size());
				for (const auto idx : r.indices) {
					shadowPrices[idx] = std::max(shadowPrices[idx], share * alpha);
				}
			}
			auto sol = BuildShadowPriceSolution(recipes, initialCounts, shadowPrices);
			// Compute feedback BEFORE moving sol into bestSol (avoids use-after-move on sol.remaining).
			for (std::size_t i = 0; i < n; ++i) {
				if (initialCounts[i] > 0 && sol.remaining[i] == 0) {
					shadowPrices[i] *= 1.35;
				}
			}
			if (sol.totalGold > bestSol.totalGold) {
				bestSol = std::move(sol);
			}
			if (std::chrono::steady_clock::now() >= deadline) break;
            auto sol2 = BuildShadowPriceSolution(recipes, initialCounts, shadowPrices);
			if (sol2.totalGold > bestSol.totalGold) {
				bestSol = std::move(sol2);
			}
		}

		if (std::chrono::steady_clock::now()<deadline)
            ImproveComponents(bestSol, recipes, orderByValue, initialCounts, deadline);

        // Pass D: local search improvement on the best solution found so far.
		Exchange(bestSol, recipes, orderByValue, deadline, false);
        LocalSearch(bestSol, recipes, orderByValue, orderByDensity, deadline);
        Exchange(bestSol, recipes, orderByValue, deadline, true);

		// Reprice the unconsumed part of the previous plan using current candidates.
        // Rows can reorder, disappear or change price after crafting. Only use
        // current stock and current values, never a cached estimate.
        if (!previous.empty()) {
            std::map<std::uint32_t,std::size_t> current;
            for (std::size_t i=0; i<n; ++i) current.emplace(a_ingredients[i].formID,i);
            std::map<std::vector<std::size_t>,std::uint32_t> wanted;
            for (const auto& entry : previous) {
                std::vector<std::size_t> key;
                for (auto id : entry.formIDs)
                    if (auto it=current.find(id); it!=current.end()) key.push_back(it->second);
                if (key.size()!=entry.formIDs.size()) continue;
                std::sort(key.begin(),key.end());
                wanted.emplace(std::move(key),entry.quantity);
            }
            Solution carry;
            carry.counts.resize(recipes.size());
            carry.remaining=initialCounts;
            for (auto r : orderByValue) {
                const auto& recipe=recipes[r];
                auto it=wanted.find(recipe.indices);
                if (it==wanted.end()) continue;
                auto qty=std::min(it->second, MaxCraftable(recipe,carry.remaining));
                carry.counts[r]=qty;
                ApplyRecipe(recipe,qty,carry.remaining,-1);
                carry.totalGold+=std::uint64_t(qty)*recipe.goldValue;
            }
            carry.RefillGreedyByOrder(recipes,orderByValue);
            // Keep the fully searched fresh solution as a floor. Reprice even
            // with zero budget, but spend only remaining time on a second search.
            if (carry.counts != bestSol.counts && std::chrono::steady_clock::now()<deadline) {
                ImproveComponents(carry, recipes, orderByValue, initialCounts, deadline);
                Exchange(carry, recipes, orderByValue, deadline, false);
                LocalSearch(carry, recipes, orderByValue, orderByDensity, deadline);
                Exchange(carry, recipes, orderByValue, deadline, true);
            }
            if (carry.totalGold > bestSol.totalGold) bestSol=std::move(carry);
        }

        // Extract total gold, total potions, and highest-value recipe in the winning plan.
		result.bestGlobalTotalGold = bestSol.totalGold;
		std::size_t bestPlanRecipeIdx = recipes.size();
		for (std::size_t rIdx : orderByValue) {
			if (bestSol.counts[rIdx] > 0) {
				auto& entry=result.plan.emplace_back();
                for (auto i : recipes[rIdx].indices) entry.formIDs.push_back(a_ingredients[i].formID);
                entry.quantity=bestSol.counts[rIdx];
                result.bestGlobalTotalPotions += entry.quantity;
				if (bestPlanRecipeIdx == recipes.size()) {
					bestPlanRecipeIdx = rIdx;
				}
			}
		}

		if (bestPlanRecipeIdx < recipes.size()) {
			const auto& r = recipes[bestPlanRecipeIdx];
			result.bestGlobalRecipeValue = r.goldValue;
			result.bestGlobalRecipeQty = bestSol.counts[bestPlanRecipeIdx];
			for (const auto idx : r.indices) {
				result.bestGlobalFormIDs.push_back(a_ingredients[idx].formID);
			}
		}

		return result;
	}
}

