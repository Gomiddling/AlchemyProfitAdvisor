#include <array>
#include "PotionValue.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>
#include <Windows.h>

namespace PotionValue
{
	namespace
	{
		RE::AlchemyItem* g_scratchPotion = nullptr;
        RE::FormID g_scratchID = 0;
		bool             g_entryPointChecked = false;
		// 0 = unverified/unsupported, 1 = (MagicItem*, EffectSetting*, float*), 2 = (EffectSetting*, float*), 3 = (float*)
		int g_alchemyEPSignature = 0;

		void DetectAlchemyEffectivenessEntryPoint()
		{
			if (g_entryPointChecked) {
				return;
			}
			g_entryPointChecked = true;

			auto* ep = RE::BGSEntryPoint::GetEntryPoint(RE::BGSEntryPoint::ENTRY_POINT::kModAlchemyEffectiveness);
			if (!ep) {
				logger::warn("BGSEntryPoint::GetEntryPoint(kModAlchemyEffectiveness) returned null");
				return;
			}

			std::string sig;
			for (std::uint32_t i = 0; i < ep->parameters.count; ++i) {
				if (i > 0) {
					sig += ", ";
				}
				const char* nm = ep->parameters.data && ep->parameters.data[i].name ? ep->parameters.data[i].name : "<null>";
				sig += nm;
			}
			logger::info("kModAlchemyEffectiveness entry point: count={}, params=[{}], fnType={}",
				ep->parameters.count, sig, static_cast<std::uint32_t>(ep->functionType));

			if (ep->parameters.count == 2) {
				const std::string p0 = ep->parameters.data[0].name ? ep->parameters.data[0].name : "";
				if (p0.find("Effect") != std::string::npos || p0.find("Spell") != std::string::npos || p0.find("Magic") != std::string::npos) {
					g_alchemyEPSignature = (p0.find("Effect") != std::string::npos) ? 2 : 10;
				}
			} else if (ep->parameters.count == 3) {
				g_alchemyEPSignature = 1;
			} else if (ep->parameters.count == 1) {
				g_alchemyEPSignature = 3;
			}
			logger::info("Selected safe kModAlchemyEffectiveness dispatch mode={}", g_alchemyEPSignature);
		}

		RE::AlchemyItem* GetOrCreateScratchPotion()
		{
			if (g_scratchPotion && g_scratchID &&
                RE::TESForm::LookupByID<RE::AlchemyItem>(g_scratchID) == g_scratchPotion) {
				return g_scratchPotion;
			}
			auto* factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::AlchemyItem>();
			if (!factory) {
				logger::error("Failed to get AlchemyItem form factory");
				return nullptr;
			}
			g_scratchPotion = factory->Create();
			if (g_scratchPotion) {
				g_scratchID = g_scratchPotion->GetFormID();
                g_scratchPotion->data.costOverride = 0;
				g_scratchPotion->data.flags.reset(RE::AlchemyItem::AlchemyFlag::kCostOverride);
				logger::info("Created reusable scratch AlchemyItem {:08X}", g_scratchPotion->GetFormID());
			}
			return g_scratchPotion;
		}

		struct SharedEffect
		{
			RE::EffectSetting* baseEffect = nullptr;
			const RE::Effect*  bestSource = nullptr;
			std::uint32_t      count = 0;
		};

		float ApplyPerkEffectiveness(
			RE::PlayerCharacter* a_player,
			RE::AlchemyItem*     a_potion,
			RE::EffectSetting*   a_effectSetting)
		{
			float mult = 1.0f;
			if (!a_player || g_alchemyEPSignature == 0) {
				return mult;
			}
			switch (g_alchemyEPSignature) {
			case 1:
				RE::BGSEntryPoint::HandleEntryPoint(
					RE::BGSEntryPoint::ENTRY_POINT::kModAlchemyEffectiveness,
					a_player,
					a_potion,
					a_effectSetting,
					&mult);
				break;
			case 2:
				RE::BGSEntryPoint::HandleEntryPoint(
					RE::BGSEntryPoint::ENTRY_POINT::kModAlchemyEffectiveness,
					a_player,
					a_effectSetting,
					&mult);
				break;
			case 10:
				RE::BGSEntryPoint::HandleEntryPoint(
					RE::BGSEntryPoint::ENTRY_POINT::kModAlchemyEffectiveness,
					a_player,
					a_potion,
					&mult);
				break;
			case 3:
				RE::BGSEntryPoint::HandleEntryPoint(
					RE::BGSEntryPoint::ENTRY_POINT::kModAlchemyEffectiveness,
					a_player,
					&mult);
				break;
			default:
				break;
			}
			return mult;
		}

		// POD-only SEH guard so a faulty native call returns 0 instead of crashing Skyrim.
		__declspec(noinline) bool SafeEvalNativePotion(
			RE::AlchemyItem* a_potion,
			RE::Effect*      a_effects,
			std::size_t      a_count,
			std::uint32_t    a_defaultFlags,
			float&           a_outGold,
			unsigned long&   a_outExc)
		{
			a_outGold = 0.0f;
			a_outExc = 0;
			__try {
				a_potion->effects.clear();
				for (std::size_t i = 0; i < a_count; ++i) {
					a_potion->effects.push_back(&a_effects[i]);
				}
				a_outGold = a_potion->CalculateTotalGoldValue(nullptr);
				a_potion->effects.clear();
				a_potion->data.flags = static_cast<RE::AlchemyItem::AlchemyFlag>(a_defaultFlags);
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				a_outExc = GetExceptionCode();
				a_potion->effects.clear();
				a_potion->data.flags = static_cast<RE::AlchemyItem::AlchemyFlag>(a_defaultFlags);
				return false;
			}
		}

		__declspec(noinline) bool SafeScaleEffect(
			RE::Effect*    a_dst,
			float          a_totalPower,
			unsigned long& a_outExc)
		{
			a_outExc = 0;
			__try {
				if (a_totalPower != 1.0f && a_dst->baseEffect) {
					const auto flags = a_dst->baseEffect->data.flags;
					if (flags.any(RE::EffectSetting::EffectSettingData::Flag::kPowerAffectsMagnitude)) {
						a_dst->SetMagnitude(std::round(a_dst->effectItem.magnitude * a_totalPower));
					} else if (flags.any(RE::EffectSetting::EffectSettingData::Flag::kPowerAffectsDuration)) {
						const auto newDur = static_cast<std::int32_t>(std::lround(static_cast<double>(a_dst->effectItem.duration) * a_totalPower));
						a_dst->SetDuration((std::max)(1, newDur));
					}
				}
				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				a_outExc = GetExceptionCode();
				return false;
			}
		}

		std::atomic<bool> g_loggedSehError{ false };
		std::atomic<bool> g_loggedFirstEval{ false };


		float GetFloatGMST(const char* a_name, float a_fallback)
		{
			if (auto* gmst = RE::GameSettingCollection::GetSingleton()) {
				if (auto* s = gmst->GetSetting(a_name)) {
					return s->GetFloat();
				}
			}
			return a_fallback;
		}
	}

	bool EvaluationContext::Initialize(
		RE::PlayerCharacter*                          a_player,
		bool                                          a_hasPurityPerk,
		const std::vector<const RE::IngredientItem*>& a_ingredients)
	{
		player = a_player;
		hasPurityPerk = a_hasPurityPerk;
		ingredients = a_ingredients;

		DetectAlchemyEffectivenessEntryPoint();

		scratchPotion = GetOrCreateScratchPotion();
		if (!scratchPotion || !player) {
			return false;
		}
		defaultPotionFlags = scratchPotion->data.flags.underlying();

		// Read Skyrim's own game settings and player actor values once per solve.
		const float initMult = GetFloatGMST("fAlchemyIngredientInitMult", 4.0f);
		const float skillFactor = GetFloatGMST("fAlchemySkillFactor", 1.5f);
		float       skill = 0.0f;
		float       alchemyMod = 0.0f;
		float       powerMod = 0.0f;
		if (auto* avOwner = player->AsActorValueOwner()) {
			skill = avOwner->GetActorValue(RE::ActorValue::kAlchemy);
			alchemyMod = avOwner->GetActorValue(RE::ActorValue::kAlchemyModifier);
			powerMod = avOwner->GetActorValue(RE::ActorValue::kAlchemyPowerModifier);
		}
		baseAlchemyPower = initMult * (1.0f + (skillFactor - 1.0f) * (skill / 100.0f)) *
		                   (g_alchemyEPSignature == 3 ? 1.0f : (1.0f + alchemyMod / 100.0f)) *
		                   (1.0f + powerMod / 100.0f);
		if (baseAlchemyPower <= 0.0f || !std::isfinite(baseAlchemyPower)) {
			baseAlchemyPower = 1.0f;
		}
		if (auto* phys = RE::TESForm::LookupByID<RE::BGSPerk>(0x00058215)) {
			hasPhysician = player->HasPerk(phys);
		}
		if (auto* bene = RE::TESForm::LookupByID<RE::BGSPerk>(0x00058216)) {
			hasBenefactor = player->HasPerk(bene);
		}
		if (auto* pois = RE::TESForm::LookupByID<RE::BGSPerk>(0x00058217)) {
			hasPoisoner = player->HasPerk(pois);
		}
		rawPerkMult = ApplyPerkEffectiveness(player, scratchPotion, nullptr);
		if (rawPerkMult <= 0.0f || !std::isfinite(rawPerkMult)) {
			rawPerkMult = 1.0f;
		}
		logger::debug("Alchemy power: initMult={:.2f}, skillFactor={:.2f}, skill={:.1f}, alchemyMod={:.1f}, powerMod={:.1f} -> base={:.3f}, rawPerk={:.3f} (Phys={}, Bene={}, Pois={})",
			initMult, skillFactor, skill, alchemyMod, powerMod, baseAlchemyPower, rawPerkMult,
			hasPhysician, hasBenefactor, hasPoisoner);

		return true;
	}

	void EvaluationContext::Shutdown()
	{
		if (scratchPotion) {
			scratchPotion->effects.clear();
		}
		ingredients.clear();
	}

    void ResetScratchPotion()
    {
        // The engine owns dynamic forms. Never dereference the previous save here.
        g_scratchPotion = nullptr;
        g_scratchID = 0;
    }

	std::uint32_t EvaluateIndices(const std::vector<std::size_t>& a_indices, void* a_userData)
	{
		auto* ctx = static_cast<EvaluationContext*>(a_userData);
		if (!ctx || !ctx->scratchPotion || !ctx->player || a_indices.size() < 2) {
			return 0;
		}

		SharedEffect shared[12]{};
		std::size_t  sharedCount = 0;

		for (const auto idx : a_indices) {
			if (idx >= ctx->ingredients.size()) {
				continue;
			}
			const auto* ing = ctx->ingredients[idx];
			if (!ing) {
				continue;
			}

			const std::uint32_t maxSlots = (std::min)(4u, static_cast<std::uint32_t>(ing->effects.size()));
			const std::uint16_t knownFlags = ing->gamedata.knownEffectFlags;

			for (std::uint32_t slot = 0; slot < maxSlots; ++slot) {
				if ((knownFlags & (1u << slot)) == 0) {
					continue;
				}
				const RE::Effect* eff = ing->effects[slot];
				if (!eff || !eff->baseEffect) {
					continue;
				}
				bool found = false;
				for (std::size_t s = 0; s < sharedCount; ++s) {
					if (shared[s].baseEffect == eff->baseEffect) {
						shared[s].count++;
						if (eff->cost > shared[s].bestSource->cost) {
							shared[s].bestSource = eff;
						}
						found = true;
						break;
					}
				}
				if (!found && sharedCount < std::size(shared)) {
					shared[sharedCount].baseEffect = eff->baseEffect;
					shared[sharedCount].bestSource = eff;
					shared[sharedCount].count = 1;
					++sharedCount;
				}
			}
		}

		const RE::Effect* winners[12]{};
		std::size_t       winnerCount = 0;
		const RE::Effect* dominantEffect = nullptr;

		for (std::size_t s = 0; s < sharedCount; ++s) {
			if (shared[s].count >= 2 && shared[s].bestSource) {
				winners[winnerCount++] = shared[s].bestSource;
				if (!dominantEffect || shared[s].bestSource->cost > dominantEffect->cost) {
					dominantEffect = shared[s].bestSource;
				}
			}
		}

		if (winnerCount == 0 || !dominantEffect) {
			return 0;
		}

		const bool isPoison = dominantEffect->IsHostile();
        if (ctx->logEffects) {
            logger::debug("Preview poison={} purity={} shared={}",isPoison,ctx->hasPurityPerk,winnerCount);
            for (std::size_t i=0;i<winnerCount;++i)
                logger::debug("Source {:X} hostile={} cost={}",winners[i]->baseEffect->GetFormID(),winners[i]->IsHostile(),winners[i]->cost);
        }

		RE::Effect  effectBuf[12];
		std::size_t usedCount = 0;

		auto* potion = ctx->scratchPotion;
		potion->data.costOverride = 0;
		potion->data.flags.reset(RE::AlchemyItem::AlchemyFlag::kCostOverride);
		if (isPoison) {
			potion->data.flags.set(RE::AlchemyItem::AlchemyFlag::kPoison);
		} else {
			potion->data.flags.reset(RE::AlchemyItem::AlchemyFlag::kPoison);
		}

		for (std::size_t i = 0; i < winnerCount; ++i) {
			const RE::Effect* src = winners[i];
			if (ctx->hasPurityPerk && src->IsHostile() != isPoison) {
				continue;
			}
			auto& dst = effectBuf[usedCount++];
			// POD-safe field copy: avoids allocating/freeing TESCondition heap nodes on stack-allocated RE::Effect.
			dst.effectItem = src->effectItem;
			dst.baseEffect = src->baseEffect;
			dst.cost = src->cost;
			dst.conditions.head = nullptr;

			// Owner-only entry point already includes equipment and Alchemist.
            // Apply conditional perks to the effects that actually qualify.
            float perkMult = ctx->rawPerkMult;
            if (ctx->hasPhysician && dst.baseEffect->HasAnyKeywordByEditorID({
                "MagicAlchRestoreHealth"sv, "MagicAlchRestoreMagicka"sv, "MagicAlchRestoreStamina"sv }))
                perkMult *= 1.25f;
            if (ctx->hasBenefactor && !isPoison && !dst.IsHostile()) perkMult *= 1.25f;
            if (ctx->hasPoisoner && isPoison && dst.IsHostile()) perkMult *= 1.25f;
            const float   totalPower = ctx->baseAlchemyPower * perkMult;
			unsigned long exc = 0;
			if (!SafeScaleEffect(&dst, totalPower, exc)) {
				if (!g_loggedSehError.exchange(true)) {
					logger::error("SafeScaleEffect caught SEH 0x{:08X}", exc);
				}
				return 0;
			}
		}

		if (ctx->logEffects) {
            for (std::size_t i=0;i<usedCount;++i)
                logger::info("Predicted effect {:X} mag={} duration={}",effectBuf[i].baseEffect->GetFormID(),effectBuf[i].effectItem.magnitude,effectBuf[i].effectItem.duration);
        }
        if (usedCount == 0) {
			return 0;
		}

		float         rawGold = 0.0f;
		unsigned long exc = 0;
		if (!SafeEvalNativePotion(potion, effectBuf, usedCount, ctx->defaultPotionFlags, rawGold, exc)) {
			if (!g_loggedSehError.exchange(true)) {
				logger::error("SafeEvalNativePotion caught SEH 0x{:08X}", exc);
			}
			return 0;
		}

		if (rawGold <= 0.0f || !std::isfinite(rawGold)) {

			return 0;
		}
		const float scaledGold = rawGold;

		return static_cast<std::uint32_t>(std::floor(scaledGold));
	}

	void LogResultPotionParity(RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu)
	{
		if (!a_menu || !a_menu->resultPotion || a_menu->selectedIndexes.size() < 2) {
			return;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		std::vector<const RE::IngredientItem*> ings;
		std::vector<std::size_t>               idxs;
		for (std::uint32_t i = 0; i < a_menu->selectedIndexes.size(); ++i) {
			const auto entryIdx = a_menu->selectedIndexes[i];
			if (entryIdx < a_menu->ingredientEntries.size()) {
				auto* inv = a_menu->ingredientEntries[entryIdx].ingredient;
				auto* ing = inv && inv->object ? inv->object->As<RE::IngredientItem>() : nullptr;
				if (ing) {
					idxs.push_back(ings.size());
					ings.push_back(ing);
				}
			}
		}
		if (ings.size() < 2) {
			return;
		}
		EvaluationContext ctx;
		if (ctx.Initialize(player, a_menu->playerHasPurityPerk, ings)) {
			ctx.logEffects = true;
			const auto rawOurVal = EvaluateIndices(idxs, &ctx);
			const auto nativeGold = a_menu->resultPotion->GetGoldValue();
			const auto nativeCalc = a_menu->resultPotion->CalculateTotalGoldValue(player);
			logger::info("[Parity] native={} nativeFloat={:.3f} predicted={}",nativeGold,nativeCalc,rawOurVal);
            ctx.Shutdown();
		}
	}
}
