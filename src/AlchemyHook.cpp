#include "AlchemyHook.h"

#include "Blacklist.h"
#include "Config.h"
#include "Reserve.h"
#include <Windows.h>
#include "Optimizer.h"
#include "PotionValue.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <format>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace AlchemyHook
{
	namespace
	{
		// Vanilla AlchemyMenu filterFlag packs four 8-bit effect category IDs into a uint32_t.
		// Pick 3 unused high 8-bit category IDs (250, 251, 252) and NEVER bitwise-mask against 0xFFFFFFFF.
		constexpr std::uint32_t kCatFlagBestSingle = 250u;
		constexpr std::uint32_t kCatFlagBestGlobal = 251u;
		constexpr std::uint32_t kCatFlagBlacklist = 252u;
		constexpr std::uint32_t kSentinelCatFlag = 0xFFFFFFFEu;

		constexpr bool IsOurCategoryFlag(std::uint32_t a_flag) noexcept
		{
			return a_flag == kCatFlagBestSingle ||
			       a_flag == kCatFlagBestGlobal ||
			       a_flag == kCatFlagBlacklist;
		}

		std::atomic<std::uint64_t> g_session{0};
        std::atomic<bool> g_alchemyOpen{ false };
		std::atomic<bool> g_alchemyReady{ false };
		unsigned          g_pendingFilterFrames = 0;
        bool              g_repairAttempted = false;
        bool              g_loggedSchema = false;
		std::atomic<bool> g_refreshQueued{ false };
		std::mutex        g_uiMutex;

		// Cached optimization state for instant dynamic filterFlag swapping on category switch.
		std::vector<AlchemyOptimizer::PlanEntry> g_plan;
        std::unordered_map<RE::FormID,std::uint32_t> g_previousStock;
        std::unordered_set<RE::FormID> g_bestSingleSet;
		std::unordered_set<RE::FormID> g_bestGlobalSet;
		std::unordered_set<RE::FormID> g_blacklistedSet;
		std::uint32_t                  g_bestSingleValue = 0;
		std::uint32_t                  g_bestGlobalRecipeValue = 0;
		std::uint32_t                  g_bestGlobalRecipeQty = 0;
		std::uint64_t                  g_bestGlobalTotalGold = 0;
		std::uint32_t                  g_bestGlobalTotalPotions = 0;
		std::atomic<std::uint32_t> g_lastActiveCatFlag{ kSentinelCatFlag };
		std::string                    g_originalMenuDescription;
		bool                           g_loggedBannerSchema = false;

		using AdvanceMovie_t = void (*)(RE::CraftingMenu*, float, std::uint32_t);
		REL::Relocation<AdvanceMovie_t> g_origAdvanceMovie;

		std::filesystem::path GetBlacklistPath()
		{
			return std::filesystem::path("Data") / "SKSE" / "Plugins" / "AlchemyProfitAdvisor_Blacklist.txt";
		}

		RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* GetActiveAlchemyMenu()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return nullptr;
			}
			auto menu = ui->GetMenu<RE::CraftingMenu>();
			if (!menu) {
				return nullptr;
			}
			auto* sub = menu->GetCraftingSubMenu();
			if (!sub) {
				return nullptr;
			}
			return skyrim_cast<RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu*>(sub);
		}

		void LogGFxObjectSchema(const char* a_label, const RE::GFxValue& a_obj)
		{
			if (a_obj.IsArray()) {
				logger::debug("[Schema] {} is Array (size={})", a_label, a_obj.GetArraySize());
				return;
			}
			if (!a_obj.IsObject()) {
				logger::debug("[Schema] {} is not an object (type={})", a_label, static_cast<int>(a_obj.GetType()));
				return;
			}
			std::string fields;
			a_obj.VisitMembers([&](const char* a_name, const RE::GFxValue& a_val) {
				if (!fields.empty()) {
					fields += ", ";
				}
				fields += a_name;
				fields += "=";
				if (a_val.IsString()) {
					fields += "\"";
					fields += a_val.GetString();
					fields += "\"";
				} else if (a_val.IsNumber()) {
					fields += std::format("{}", a_val.GetNumber());
				} else if (a_val.IsBool()) {
					fields += a_val.GetBool() ? "true" : "false";
				} else {
					fields += std::format("<t:{}>", static_cast<int>(a_val.GetType()));
				}
			});
			logger::debug("[Schema] {}: {{ {} }}", a_label, fields);
		}

		bool TryExtractEntriesArray(const RE::GFxValue& a_listClip, RE::GFxValue& a_outEntries, const char*& a_outMemberName)
		{
			if (!a_listClip.IsObject()) {
				return false;
			}
			static constexpr const char* kArrayMembers[] = { "EntriesA", "entryList" };
			for (const char* name : kArrayMembers) {
				RE::GFxValue arr;
				if (a_listClip.GetMember(name, &arr) && arr.IsArray()) {
					a_outEntries = arr;
					a_outMemberName = name;
					return true;
				}
			}
			return false;
		}

		bool FindCategoryList(
			RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu,
			RE::GFxValue&                                        a_outListClip,
			RE::GFxValue&                                        a_outEntriesArray,
			RE::GFxValue&                                        a_outInvLists,
			std::string&                                         a_outPath)
		{
			a_outListClip.SetUndefined();
			a_outEntriesArray.SetUndefined();
			a_outInvLists.SetUndefined();
			a_outPath.clear();

			const char* arrName = nullptr;
			static constexpr const char* kListNames[] = { "CategoriesList", "_CategoriesList", "CategoryList" };

			if (a_menu->categories.IsArray()) {
				a_outEntriesArray = a_menu->categories;
				a_outPath = "alchemyMenu.categories[]";
				if (a_menu->craftingMenu.IsObject()) {
					if (a_menu->craftingMenu.GetMember("InventoryLists", &a_outInvLists) && a_outInvLists.IsObject()) {
						for (const char* ln : kListNames) {
							RE::GFxValue clip;
							if (a_outInvLists.GetMember(ln, &clip) && clip.IsObject()) {
								a_outListClip = clip;
								break;
							}
						}
					} else {
						for (const char* ln : kListNames) {
							RE::GFxValue clip;
							if (a_menu->craftingMenu.GetMember(ln, &clip) && clip.IsObject()) {
								a_outListClip = clip;
								break;
							}
						}
					}
				}
				return true;
			}

			if (a_menu->categories.IsObject() && TryExtractEntriesArray(a_menu->categories, a_outEntriesArray, arrName)) {
				a_outListClip = a_menu->categories;
				a_outPath = std::format("alchemyMenu.categories.{}", arrName);
				return true;
			}

			if (a_menu->craftingMenu.IsObject()) {
				if (a_menu->craftingMenu.GetMember("InventoryLists", &a_outInvLists) && a_outInvLists.IsObject()) {
					for (const char* ln : kListNames) {
						RE::GFxValue clip;
						if (a_outInvLists.GetMember(ln, &clip) && TryExtractEntriesArray(clip, a_outEntriesArray, arrName)) {
							a_outListClip = clip;
							a_outPath = std::format("craftingMenu.InventoryLists.{}.{}", ln, arrName);
							return true;
						}
					}
				}
				for (const char* ln : kListNames) {
					RE::GFxValue clip;
					if (a_menu->craftingMenu.GetMember(ln, &clip) && TryExtractEntriesArray(clip, a_outEntriesArray, arrName)) {
						a_outListClip = clip;
						a_outPath = std::format("craftingMenu.{}.{}", ln, arrName);
						return true;
					}
				}
			}

			if (a_menu->view) {
				static constexpr const char* kRootPaths[] = {
					"_root.Menu.InventoryLists.CategoriesList",
					"_root.Menu.InventoryLists._CategoriesList",
					"_root.Menu.InventoryLists.CategoryList",
					"_root.Menu.CategoryList",
					"_root.Menu.CategoriesList",
				};
				for (const char* path : kRootPaths) {
					RE::GFxValue clip;
					if (a_menu->view->GetVariable(&clip, path) && TryExtractEntriesArray(clip, a_outEntriesArray, arrName)) {
						a_outListClip = clip;
						a_outPath = std::format("{}.{}", path, arrName);
						return true;
					}
				}
			}

			return false;
		}

		std::uint32_t GetSelectedCategoryFlag(
			const RE::GFxValue& a_catListClip,
			const RE::GFxValue& a_catEntriesArr)
		{
			if (a_catListClip.IsObject()) {
				RE::GFxValue selEntry;
				if (a_catListClip.GetMember("selectedEntry", &selEntry) && selEntry.IsObject()) {
					RE::GFxValue fv;
					if (selEntry.GetMember("flag", &fv) && fv.IsNumber()) {
						return static_cast<std::uint32_t>(fv.GetNumber());
					}
				}
				RE::GFxValue selIdxVal;
				if (a_catListClip.GetMember("iSelectedIndex", &selIdxVal) && selIdxVal.IsNumber() && a_catEntriesArr.IsArray()) {
					const double idx = selIdxVal.GetNumber();
					if (idx >= 0.0 && static_cast<std::uint32_t>(idx) < a_catEntriesArr.GetArraySize()) {
						RE::GFxValue elem;
						if (a_catEntriesArr.GetElement(static_cast<std::uint32_t>(idx), &elem) && elem.IsObject()) {
							RE::GFxValue fv;
							if (elem.GetMember("flag", &fv) && fv.IsNumber()) {
								return static_cast<std::uint32_t>(fv.GetNumber());
							}
						}
					}
				}
			}
			return kSentinelCatFlag;
		}

		void ApplyFilterMappingToArray(
			RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu,
			RE::GFxValue&                                        a_arr,
			std::uint32_t                                        a_activeCatFlag)
		{
			if (!a_arr.IsArray()) {
				return;
			}
			const std::uint32_t entrySize = a_arr.GetArraySize();
			for (std::uint32_t i = 0; i < entrySize; ++i) {
				RE::GFxValue item;
				if (!a_arr.GetElement(i, &item) || !item.IsObject()) {
					continue;
				}

				std::uint32_t menuIdx = i;
				RE::GFxValue  idxVal;
				if (item.GetMember("index", &idxVal) && idxVal.IsNumber()) {
					menuIdx = static_cast<std::uint32_t>(idxVal.GetNumber());
				}
				RE::FormID formID = 0;
                bool        isBlacklisted = false;
				bool        match = false;
				if (menuIdx < a_menu->ingredientEntries.size()) {
					auto* inv = a_menu->ingredientEntries[menuIdx].ingredient;
					auto* ing = inv && inv->object ? inv->object->As<RE::IngredientItem>() : nullptr;
					if (ing) {
						const auto fid = ing->GetFormID();
                        formID = fid;
						isBlacklisted = g_blacklistedSet.contains(fid);
						if (a_activeCatFlag == kCatFlagBestSingle) {
							match = g_bestSingleSet.contains(fid);
						} else if (a_activeCatFlag == kCatFlagBestGlobal) {
							match = g_bestGlobalSet.contains(fid);
						} else if (a_activeCatFlag == kCatFlagBlacklist) {
							match = isBlacklisted;
						}
					}
				}

				// Keep the vanilla flag with the actual Scaleform row. A rebuilt row
                // or a reordered list must never inherit another ingredient's value.
                RE::GFxValue flag, saved, last, owner, txt, original;
                if (!formID || !item.GetMember("filterFlag",&flag) || !flag.IsNumber()) continue;
                const bool same = item.GetMember("_apaOwner",&owner) && owner.IsNumber() &&
                    owner.GetNumber()==static_cast<double>(formID);
                if (same && item.GetMember("_apaLast",&last) && last.IsNumber() &&
                    flag.GetNumber()==last.GetNumber() && item.GetMember("_apaFlag",&saved) && saved.IsNumber())
                    flag=saved;
                if (!item.SetMember("_apaOwner",static_cast<double>(formID)) ||
                    !item.SetMember("_apaFlag",flag)) continue;
                if (item.GetMember("text",&txt) && txt.IsString() && txt.GetString()) {
                    std::string name=txt.GetString();
                    if (same && item.GetMember("_apaText",&original) && original.IsString() && original.GetString()
                        && name==std::string("[黑] ")+original.GetString()) name=original.GetString();
                    if (item.SetMember("_apaText",name.c_str())) {
                        if (isBlacklisted) name="[黑] "+name;
                        item.SetMember("text",name.c_str());
                    }
                }
                const auto mapped=IsOurCategoryFlag(a_activeCatFlag) ?
                    (match ? static_cast<double>(a_activeCatFlag) : 0.0) : flag.GetNumber();
                if (item.SetMember("_apaLast",mapped)) item.SetMember("filterFlag",mapped);
            }
        }

        void RedrawItemList(
			RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu,
			RE::GFxValue&                                        a_invLists)
		{
			if (a_invLists.IsObject()) {
				a_invLists.Invoke("InvalidateListData", nullptr, nullptr, 0);
			}
			if (a_menu->itemList.IsObject()) {
				a_menu->itemList.Invoke("InvalidateData", nullptr, nullptr, 0);
				a_menu->itemList.Invoke("UpdateList", nullptr, nullptr, 0);
			}
		}

		using Alchemy = RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu;
        bool AtReserve(Alchemy* menu, std::uint32_t flag)
        {
            const bool recommended = flag == kCatFlagBestSingle || flag == kCatFlagBestGlobal;
            const auto& rules = Config::Get().reserve;
            if (!recommended || rules.empty()) return false;
            for (auto index : menu->selectedIndexes) {
                if (index >= menu->ingredientEntries.size()) continue;
                auto* inv = menu->ingredientEntries[index].ingredient;
                if (!inv || !inv->object) continue;
                auto rule = rules.find(inv->object->GetFormID());
                if (rule != rules.end() && Reserve::Protected(recommended, inv->countDelta, rule->second))
                    return true;
            }
            return false;
        }

        bool HiddenSelection(Alchemy* menu, std::uint32_t flag)
        {
            if (flag != kCatFlagBestSingle && flag != kCatFlagBestGlobal) return false;
            const auto& visible=flag==kCatFlagBestSingle ? g_bestSingleSet : g_bestGlobalSet;
            for (auto i : menu->selectedIndexes) {
                if (i>=menu->ingredientEntries.size()) return true;
                auto* inv=menu->ingredientEntries[i].ingredient;
                if (!inv || !inv->object || !visible.contains(inv->object->GetFormID())) return true;
            }
            return false;
        }

        bool BlockCraft(Alchemy* menu)
        {
            if (!g_alchemyOpen || !g_alchemyReady) return false;
            const auto flag=g_lastActiveCatFlag.load();
            if (flag!=kCatFlagBestSingle && flag!=kCatFlagBestGlobal) return false;
            std::unique_lock lock(g_uiMutex,std::try_to_lock);
            if (!lock.owns_lock()) {
                RE::SendHUDMessage::ShowHUDMessage("推荐更新中，请稍后制作");
                return true;
            }
            const bool reserved=AtReserve(menu,flag);
            if (!reserved && !HiddenSelection(menu,flag)) return false;
            lock.unlock();
            logger::debug("Blocked craft reserve={} category={}",reserved,flag);
            RE::SendHUDMessage::ShowHUDMessage(reserved ? "已达药材保留量，请清除选材或切换普通分类" :
                "推荐已换组，请清除旧选材后再制作");
            return true;
        }

        using Callback = RE::FxDelegateHandler::CallbackFn;
        Callback* originalCraft=nullptr;
        void GuardCraft(const RE::FxDelegateArgs& args)
        {
            auto* menu=GetActiveAlchemyMenu();
            logger::debug("CraftButtonPress");
            if (menu && args.GetHandler()==menu && BlockCraft(menu)) return;
            if (originalCraft) originalCraft(args);
        }

        void BindCraft(Alchemy* menu)
        {
            auto* ui=RE::UI::GetSingleton();
            if (!ui) return;
            auto parent=ui->GetMenu<RE::CraftingMenu>();
            if (!parent || !parent->fxDelegate) return;
            for (auto& row : parent->fxDelegate->callbacks) {
                if (row.second.handler.get()!=menu) continue;
                const std::string_view name=row.first.c_str();
                logger::debug("Alchemy delegate {}",name);
                if (name=="CraftButtonPress" && row.second.callback &&
                    row.second.callback!=GuardCraft && (!originalCraft || originalCraft==row.second.callback)) {
                    originalCraft=row.second.callback;
                    row.second.callback=GuardCraft;
                }
            }
        }

        bool CompleteCategories(RE::GFxValue& rows)
        {
            if (!rows.IsArray() || rows.GetArraySize()<3) return false;
            for (unsigned i=0;i<3;++i) {
                RE::GFxValue row,flag;
                if (!rows.GetElement(i,&row) || !row.IsObject() ||
                    !row.GetMember("flag",&flag) || !flag.IsNumber() ||
                    flag.GetNumber()!=kCatFlagBestSingle+i) return false;
            }
            return true;
        }

        using ProcessEventFn = bool (*)(Alchemy*, RE::BSFixedString*);
        REL::Relocation<ProcessEventFn> originalEvent;
        bool OnAlchemyEvent(Alchemy* menu, RE::BSFixedString* event)
        {
            if (event && g_alchemyOpen && g_alchemyReady) {
                logger::debug("Alchemy input {}", event->c_str());
                auto* u = RE::UserEvents::GetSingleton();
                if (u && (*event == u->xButton || *event == "Craft") &&
                    BlockCraft(menu)) {
                    return true;
                }
            }
            return originalEvent(menu, event);
        }

        std::string KeyName()
        {
            const auto scan = Config::Get().blacklistHotkeyScanCode;
            if (!scan) return "未绑定";
            wchar_t key[64]{};
            char utf8[256]{};
            const auto bits = ((scan & 127u) << 16) | ((scan & 128u) ? (1u << 24) : 0u);
            if (GetKeyNameTextW(static_cast<LONG>(bits), key, 64) &&
                WideCharToMultiByte(CP_UTF8, 0, key, -1, utf8, 256, nullptr, nullptr))
                return utf8;
            return std::format("0x{:X}", scan);
        }

        void UpdateTopRightBanner(
			RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu,
			std::uint32_t                                        a_activeCatFlag)
		{
			if (!a_menu || !a_menu->craftingMenu.IsObject()) {
				return;
			}

			RE::GFxValue descClip;
			if (!a_menu->craftingMenu.GetMember("MenuDescription", &descClip) || !descClip.IsObject()) {
				RE::GFxValue holder;
				if (a_menu->craftingMenu.GetMember("MenuDescriptionHolder", &holder) && holder.IsObject()) {
					holder.GetMember("MenuDescription", &descClip);
				}
			}
			if (!descClip.IsObject()) {
				return;
			}

			if (Config::Get().debugLogging && !g_loggedBannerSchema) {
				g_loggedBannerSchema = true;
				LogGFxObjectSchema("MenuDescription", descClip);
			}

			if (g_originalMenuDescription.empty()) {
				RE::GFxValue origText;
				if (descClip.GetMember("text", &origText) && origText.IsString()) {
					const char* s = origText.GetString();
					if (s && s[0]) {
						g_originalMenuDescription = s;
					}
				}
			}

			std::string bannerText;
			if (a_activeCatFlag == kCatFlagBestSingle) {
				bannerText = g_bestSingleValue > 0
					? std::format("单瓶最贵 ｜ 预计 {} 金币", g_bestSingleValue)
					: std::string("单瓶最贵 ｜ 暂无可用已知组合");
			} else if (a_activeCatFlag == kCatFlagBestGlobal) {
				bannerText = g_bestGlobalRecipeValue > 0
					? std::format("单价 {} 金 × {} 瓶 ｜ 共 {} 瓶约 {} 金", g_bestGlobalRecipeValue,
						g_bestGlobalRecipeQty, g_bestGlobalTotalPotions, g_bestGlobalTotalGold)
					: std::string("整体最赚 ｜ 暂无可用已知组合");
			} else if (a_activeCatFlag == kCatFlagBlacklist) {
				bannerText = std::format("黑名单 ｜ 背包 {} / 共 {} 种（{}）", g_blacklistedSet.size(), Blacklist::Size(), Config::Get().blacklistHotkeyScanCode ? "按 " + KeyName() + " 切换" : "未绑定");
			} else if (!g_originalMenuDescription.empty()) {
				bannerText = g_originalMenuDescription;
			}

			// Vanilla can retain selected ingredients that the next filter hides.
            if (HiddenSelection(a_menu, a_activeCatFlag)) {
                const auto gold = a_activeCatFlag == kCatFlagBestGlobal ? g_bestGlobalRecipeValue : g_bestSingleValue;
                bannerText = gold ? std::format("新配方 {} 金 ｜ 请先清除旧选材", gold)
                                  : "暂无配方 ｜ 请先清除旧选材";
            }
            if (AtReserve(a_menu, a_activeCatFlag))
                bannerText = "已达保留量 ｜ 请清除已选材料，重新选材";
            if (!bannerText.empty()) {
				descClip.SetMember("text", bannerText.c_str());
			}
		}

		void ApplyActiveCategoryFilter(
			RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu,
			RE::GFxValue&                                        a_invLists,
			std::uint32_t                                        a_activeCatFlag)
		{
			ApplyFilterMappingToArray(a_menu, a_menu->entryList, a_activeCatFlag);
			if (a_menu->itemList.IsObject()) {
				RE::GFxValue itemEntries;
				if (a_menu->itemList.GetMember("EntriesA", &itemEntries) && itemEntries.IsArray()) {
					ApplyFilterMappingToArray(a_menu, itemEntries, a_activeCatFlag);
				}
			}
			if (a_menu->itemList.IsObject() && IsOurCategoryFlag(a_activeCatFlag)) {
                RE::GFxValue filter;
                if (a_menu->itemList.GetMember("_filterer",&filter) && filter.IsObject()) {
                    // Crafting resets the native item filter to All while leaving
                    // the custom category highlighted. Restore both before redraw.
                    RE::GFxValue current;
                    if (filter.GetMember("iItemFilter",&current) && current.IsNumber() &&
                        current.GetNumber()!=static_cast<double>(a_activeCatFlag)) {
                        RE::GFxValue key(static_cast<double>(a_activeCatFlag));
                        if (filter.HasMember("itemFilter")) filter.SetMember("itemFilter",key);
                        filter.SetMember("iItemFilter",key);
                        logger::debug("Restored alchemy filter {} -> {}",current.GetNumber(),a_activeCatFlag);
                    }
                }
            }
            RedrawItemList(a_menu, a_invLists);
			UpdateTopRightBanner(a_menu, a_activeCatFlag);
		}

		void RefreshAlchemyMenuLocked(RE::CraftingSubMenus::CraftingSubMenus::AlchemyMenu* a_menu)
		{
			if (!a_menu || !a_menu->view) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}

			RE::GFxValue catListClip;
			RE::GFxValue catEntriesArr;
			RE::GFxValue invLists;
			std::string  catPath;
			const bool   foundCats = FindCategoryList(a_menu, catListClip, catEntriesArr, invLists, catPath);

			if (Config::Get().debugLogging && !g_loggedSchema) {
                
                
				g_loggedSchema = true;
				logger::debug("[Schema] FindCategoryList found={} path='{}'", foundCats, catPath);
				if (foundCats && catEntriesArr.IsArray() && catEntriesArr.GetArraySize() > 0) {
					RE::GFxValue c0;
					catEntriesArr.GetElement(0, &c0);
					LogGFxObjectSchema("catEntries[0]", c0);
				}
				if (a_menu->entryList.IsArray() && a_menu->entryList.GetArraySize() > 0) {
					RE::GFxValue e0;
					a_menu->entryList.GetElement(0, &e0);
					LogGFxObjectSchema("entryList[0]", e0);
				}
			}

			if (!g_alchemyReady) BindCraft(a_menu);
            // 1. Gather non-blacklisted ingredients with count > 0 for the optimizer.
			std::vector<AlchemyOptimizer::IngredientInput> optInputs;
			std::vector<const RE::IngredientItem*>         optIngPtrs;
			g_blacklistedSet.clear();

			optInputs.reserve(a_menu->ingredientEntries.size());
			optIngPtrs.reserve(a_menu->ingredientEntries.size());

			for (std::uint32_t i = 0; i < a_menu->ingredientEntries.size(); ++i) {
				const auto& entry = a_menu->ingredientEntries[i];
				if (!entry.ingredient || !entry.ingredient->object || entry.ingredient->countDelta <= 0) {
					continue;
				}
				auto* ing = entry.ingredient->object->As<RE::IngredientItem>();
				if (!ing) {
					continue;
				}
				if (Blacklist::Contains(ing)) {
					g_blacklistedSet.insert(ing->GetFormID());
					continue;
				}

				AlchemyOptimizer::IngredientInput in;
				in.formID = ing->GetFormID();
				in.count = static_cast<std::uint32_t>(entry.ingredient->countDelta);
				const auto& reserves=Config::Get().reserve;
                if (const auto it=reserves.find(in.formID); it!=reserves.end()) {
                    in.count = Reserve::Available(entry.ingredient->countDelta, it->second);
                    if (!in.count) continue;
                }
                const auto gv = ing->GetGoldValue();
				in.baseValue = gv > 0 ? static_cast<std::uint32_t>(gv) : 0;

				const std::uint32_t maxSlots = (std::min)(4u, static_cast<std::uint32_t>(ing->effects.size()));
				const std::uint16_t knownFlags = ing->gamedata.knownEffectFlags;
				for (std::uint32_t slot = 0; slot < maxSlots; ++slot) {
					if ((knownFlags & (1u << slot)) == 0) {
						continue;
					}
					const RE::Effect* eff = ing->effects[slot];
					if (eff && eff->baseEffect) {
						const auto effID = reinterpret_cast<std::uint64_t>(eff->baseEffect);
						if (std::find(in.knownEffects.begin(), in.knownEffects.end(), effID) == in.knownEffects.end()) {
							in.knownEffects.push_back(effID);
						}
					}
				}

				optInputs.push_back(std::move(in));
				optIngPtrs.push_back(ing);
			}

			// 2. Solve both Single-Bottle Max Value and Global Inventory Max Profit using native evaluation.
			AlchemyOptimizer::OptimizationResult optRes;
			PotionValue::EvaluationContext       evalCtx;
			const auto                           t0 = std::chrono::steady_clock::now();

			if (evalCtx.Initialize(player, a_menu->playerHasPurityPerk, optIngPtrs)) {
				// If a suggested bottle was just made, remove it before trying
                // to reuse the rest. Stock is already net of reserve rules.
                if (!g_plan.empty()) {
                    auto& first = g_plan.front();
                    first.quantity -= AlchemyOptimizer::Consumed(first,g_previousStock,optInputs);
                }
                optRes = AlchemyOptimizer::Solve(
					optInputs,
					PotionValue::EvaluateIndices,
					&evalCtx,
					Config::Get().optimizerTimeBudgetMs, g_plan);
				evalCtx.Shutdown();
			}

			const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			logger::debug(
				"Solved in {:.2f}ms: ings={}, eval={}, kept={}, single={} ({} ings), globalTop={} total={} ({} potions), blacklist={}",
				ms, optInputs.size(), optRes.evaluatedRecipes, optRes.retainedRecipes,
				optRes.bestSingleValue, optRes.bestSingleFormIDs.size(),
				optRes.bestGlobalRecipeValue, optRes.bestGlobalTotalGold, optRes.bestGlobalTotalPotions,
				g_blacklistedSet.size());

			g_bestSingleSet.clear();
			g_bestSingleSet.insert(optRes.bestSingleFormIDs.begin(), optRes.bestSingleFormIDs.end());
			g_plan=std::move(optRes.plan);
            g_previousStock.clear();
            for (const auto& item : optInputs) g_previousStock.emplace(item.formID,item.count);
            g_bestGlobalSet.clear();
			g_bestGlobalSet.insert(optRes.bestGlobalFormIDs.begin(), optRes.bestGlobalFormIDs.end());
			g_bestSingleValue = optRes.bestSingleValue;
			g_bestGlobalRecipeValue = optRes.bestGlobalRecipeValue;
			g_bestGlobalRecipeQty = optRes.bestGlobalRecipeQty;
			g_bestGlobalTotalGold = optRes.bestGlobalTotalGold;
			g_bestGlobalTotalPotions = optRes.bestGlobalTotalPotions;

			// 3. Inject/update the 3 custom categories at indices 0, 1, 2 with exact vanilla schema and concise text.
			auto& view = a_menu->view;
			const bool injected=foundCats && CompleteCategories(catEntriesArr);
            if (!injected && foundCats && catEntriesArr.IsArray()) {
				const auto& cfg = Config::Get();

				std::vector<RE::GFxValue> kept;
				const std::uint32_t       oldSize = catEntriesArr.GetArraySize();
				kept.reserve(oldSize);
				for (std::uint32_t i = 0; i < oldSize; ++i) {
					RE::GFxValue elem;
					if (!catEntriesArr.GetElement(i, &elem) || !elem.IsObject()) {
						continue;
					}
					RE::GFxValue flagVal;
					if (elem.GetMember("flag", &flagVal) && flagVal.IsNumber()) {
						const auto f = static_cast<std::uint32_t>(flagVal.GetNumber());
						// Exact equality check! NEVER bitwise-mask against vanilla's 0xFFFFFFFF ("材料").
						if (IsOurCategoryFlag(f)) {
							continue;
						}
					}
					kept.push_back(std::move(elem));
				}

				catEntriesArr.ClearElements();

				auto pushCat = [&](const std::string& a_text, std::uint32_t a_flag) {
					RE::GFxValue obj;
					view->CreateObject(&obj);
					obj.SetMember("enabled", true);
					obj.SetMember("bDontHide", true);
					obj.SetMember("text", a_text.c_str());
					obj.SetMember("filterFlag", 1.0);
					obj.SetMember("flag", static_cast<double>(a_flag));
					obj.SetMember("savedItemIndex", 0.0);
					catEntriesArr.PushBack(obj);
				};

				pushCat(cfg.catBestSingle, kCatFlagBestSingle);
				pushCat(cfg.catBestGlobal, kCatFlagBestGlobal);
				pushCat(cfg.catBlacklist, kCatFlagBlacklist);

				for (auto& elem : kept) {
					catEntriesArr.PushBack(elem);
				}

				if (catListClip.IsObject()) {
					catListClip.Invoke("InvalidateData", nullptr, nullptr, 0);
					catListClip.Invoke("UpdateList", nullptr, nullptr, 0);
				}
			}

			// 4. Immediately apply filterFlag mapping for whichever category is currently selected.
			const std::uint32_t activeFlag = GetSelectedCategoryFlag(catListClip, catEntriesArr);
			g_lastActiveCatFlag = activeFlag;
			ApplyActiveCategoryFilter(a_menu, invLists, activeFlag);
			g_pendingFilterFrames = 4;
            g_alchemyReady.store(true);
		}

		void AdvanceMovieHook(RE::CraftingMenu* a_this, float a_interval, std::uint32_t a_currentTime)
		{
			g_origAdvanceMovie(a_this, a_interval, a_currentTime);

			if (!g_alchemyOpen.load() || !g_alchemyReady.load()) {
				return;
			}
			std::unique_lock lk(g_uiMutex, std::try_to_lock);
			if (!lk.owns_lock()) {
				return;
			}
			auto* menu = GetActiveAlchemyMenu();
			if (!menu || !menu->view) {
				return;
			}

			RE::GFxValue catListClip;
			RE::GFxValue catEntriesArr;
			RE::GFxValue invLists;
			std::string  catPath;
			if (!FindCategoryList(menu, catListClip, catEntriesArr, invLists, catPath)) {
				return;
			}

			const std::uint32_t activeFlag = GetSelectedCategoryFlag(catListClip, catEntriesArr);
			// Detect missing rows even if the movie still reports the previous selection.
            if (CompleteCategories(catEntriesArr)) {
                g_repairAttempted=false;
            } else if (!g_repairAttempted && catEntriesArr.IsArray() && catEntriesArr.GetArraySize()) {
                g_repairAttempted=true;
                logger::debug("Restoring categories after native list reset");
                RefreshAlchemyMenuLocked(menu);
                return;
            }
            if (Config::Get().debugLogging) {
                static std::vector<std::uint32_t> last;
                std::vector<std::uint32_t> selected(menu->selectedIndexes.begin(),menu->selectedIndexes.end());
                if (selected!=last) {
                    last=selected;
                    PotionValue::LogResultPotionParity(menu);
                }
            }
            // Let vanilla finish rebuilding the list after an inventory change.
            const bool settle = g_pendingFilterFrames && --g_pendingFilterFrames==0;
            if (activeFlag != g_lastActiveCatFlag || (settle && IsOurCategoryFlag(activeFlag))) {
				g_lastActiveCatFlag = activeFlag;
				logger::debug("Category changed -> flag={}", activeFlag);
				ApplyActiveCategoryFilter(menu, invLists, activeFlag);
			}
		}

		void ScheduleRefresh()
		{
			bool expected = false;
			if (!g_refreshQueued.compare_exchange_strong(expected, true)) {
				return;
			}
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddUITask([session = g_session.load()]() {
                    std::scoped_lock lk(g_uiMutex);
                    if (session != g_session.load()) return;
                    g_refreshQueued.store(false);
                    if (!g_alchemyOpen.load()) return;
                    if (auto* menu = GetActiveAlchemyMenu()) {
                        if (Config::Get().debugLogging) PotionValue::LogResultPotionParity(menu);
						RefreshAlchemyMenuLocked(menu);
					}
				});
			} else {
				g_refreshQueued.store(false);
			}
		}

		bool InputBlocked()
        {
            auto* ui = RE::UI::GetSingleton();
            auto* map = RE::ControlMap::GetSingleton();
            return !ui || !map || map->GetRuntimeData().textEntryCount > 0 ||
                ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME);
        }

        void HandleBlacklistToggle(std::uint64_t session)
		{
			std::scoped_lock lk(g_uiMutex);
			if (session != g_session.load() || !g_alchemyOpen || !g_alchemyReady || InputBlocked()) return;
            auto* menu = GetActiveAlchemyMenu();
			if (!menu || !menu->itemList.IsObject()) {
				return;
			}

			std::uint32_t menuIdx = static_cast<std::uint32_t>(-1);
			RE::GFxValue row, selected, owner, index;
            const bool hasIndex = menu->itemList.GetMember("iSelectedIndex", &selected) && selected.IsNumber();
            RE::GFxValue cats, rows, invLists, state;
            std::string path;
            if (FindCategoryList(menu,cats,rows,invLists,path) && invLists.IsObject() &&
                invLists.GetMember("iCurrentState",&state) && state.IsNumber()) {
                logger::debug("Hotkey state={} index={}",state.GetNumber(),hasIndex?selected.GetNumber():-1.0);
                if (state.GetNumber()!=2.0) return;
            }
            if (hasIndex && selected.GetNumber() < 0) return;
            const bool hasRow = menu->itemList.GetMember("selectedEntry", &row) && row.IsObject();
            if (hasRow && row.GetMember("_apaOwner", &owner) && owner.IsNumber()) {
                for (std::uint32_t i = 0; i < menu->ingredientEntries.size(); ++i) {
                    auto* entry = menu->ingredientEntries[i].ingredient;
                    if (entry && entry->object && entry->object->GetFormID() == owner.GetNumber()) {
                        menuIdx = i;
                        break;
                    }
                }
            } else if (hasRow && row.GetMember("index", &index) && index.IsNumber()) {
                const double n = index.GetNumber();
                if (!(n >= 0 && n < menu->ingredientEntries.size()) || std::floor(n) != n) return;
                menuIdx = static_cast<std::uint32_t>(n);
            } else if (hasIndex) {
                menuIdx = menu->currentIngredientIdx;
            }
            if (menuIdx >= menu->ingredientEntries.size()) return;
            auto* inv = menu->ingredientEntries[menuIdx].ingredient;
			auto* ing = inv && inv->object ? inv->object->As<RE::IngredientItem>() : nullptr;
			if (!ing) {
				return;
			}

			const auto result = Blacklist::Toggle(ing, GetBlacklistPath());
            if (result == Blacklist::Change::Failed) {
                RE::SendHUDMessage::ShowHUDMessage("黑名单保存失败，已撤销更改");
                return;
            }
            const bool added = result == Blacklist::Change::Added || result == Blacklist::Change::SessionAdded;
			const char* ingName = ing->GetName();
			if (!ingName || !ingName[0]) {
				ingName = "材料";
			}
			std::string msg = added
				? std::format("已将「{}」加入炼金黑名单", ingName)
				: std::format("已将「{}」移出炼金黑名单", ingName);
			if (result == Blacklist::Change::SessionAdded || result == Blacklist::Change::SessionRemoved)
                msg += "（仅本次运行）";
            RE::SendHUDMessage::ShowHUDMessage(msg.c_str());
			logger::debug("Blacklist toggled: {:08X} '{}' -> {}", ing->GetFormID(), ingName, added ? "ADDED" : "REMOVED");

			RefreshAlchemyMenuLocked(menu);
		}

		class MenuEventSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(
				const RE::MenuOpenCloseEvent*               a_event,
				RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!a_event || a_event->menuName != RE::CraftingMenu::MENU_NAME) {
					return RE::BSEventNotifyControl::kContinue;
				}
				++g_session;
                g_refreshQueued = false;
                g_alchemyOpen = false;
                if (a_event->opening) {
					g_alchemyReady.store(false);
					{
						std::scoped_lock lk(g_uiMutex);
						g_lastActiveCatFlag = kSentinelCatFlag;
                        g_repairAttempted = false;
						g_plan.clear(); g_previousStock.clear(); g_originalMenuDescription.clear();
					}
					if (GetActiveAlchemyMenu()) {
						g_alchemyOpen.store(true);
						ScheduleRefresh();
					}
				} else {
					g_alchemyOpen.store(false);
					g_alchemyReady.store(false);
					std::scoped_lock lk(g_uiMutex);
					g_lastActiveCatFlag = kSentinelCatFlag;
					g_plan.clear(); g_previousStock.clear(); g_originalMenuDescription.clear();
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class ContainerEventSink : public RE::BSTEventSink<RE::TESContainerChangedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(
				const RE::TESContainerChangedEvent*               a_event,
				RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				if (!g_alchemyOpen || !a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				constexpr RE::FormID kPlayerRefID = 0x14;
				if (a_event->oldContainer == kPlayerRefID || a_event->newContainer == kPlayerRefID) {
					ScheduleRefresh();
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class InputEventSink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(
				RE::InputEvent* const*                  a_events,
				RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!g_alchemyOpen || !a_events) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto hotkey = Config::Get().blacklistHotkeyScanCode;
				for (auto* ev = *a_events; ev; ev = ev->next) {
					if (ev->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) {
						continue;
					}
					if (ev->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
						continue;
					}
					auto* btn = ev->AsButtonEvent();
					if (!btn || !btn->IsDown()) {
						continue;
					}
					auto* idEv = btn->AsIDEvent();
					if (hotkey && idEv && idEv->GetIDCode() == hotkey && g_alchemyReady && !InputBlocked()) {
						if (auto* tasks = SKSE::GetTaskInterface()) {
							tasks->AddUITask([session = g_session.load()]() {
                                HandleBlacklistToggle(session);
							});
						}
						break;
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		MenuEventSink      g_menuSink;
		ContainerEventSink g_containerSink;
		InputEventSink     g_inputSink;
	}

	void ResetSession()
    {
        std::scoped_lock lk(g_uiMutex);
        ++g_session;
        g_alchemyOpen = false;
        g_alchemyReady = false;
        g_refreshQueued = false;
        g_pendingFilterFrames = 0;
        g_repairAttempted = false;
        g_lastActiveCatFlag = kSentinelCatFlag;
        g_plan.clear(); g_previousStock.clear(); g_originalMenuDescription.clear();
        PotionValue::ResetScratchPotion();
    }

    void Install()
	{
		REL::Relocation<std::uintptr_t> vtbl{ RE::CraftingMenu::VTABLE[0] };
		// The native keyboard path bypasses CraftButtonPress even without reserve rules.
        {
            REL::Relocation<std::uintptr_t> alchemy{ Alchemy::VTABLE[0] };
            originalEvent = alchemy.write_vfunc(0x05, OnAlchemyEvent);
        }
        g_origAdvanceMovie = vtbl.write_vfunc(0x05, AdvanceMovieHook);
		logger::info("Hooked CraftingMenu::AdvanceMovie (vfunc 0x05)");

		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink(&g_menuSink);
		}
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink(&g_containerSink);
		}
		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(&g_inputSink);
		}
	}
}

