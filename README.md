# AlchemyProfitAdvisor (v1.1.4)

A Skyrim Special Edition / Anniversary Edition SKSE64 plugin that recommends the highest-value 2- and 3-ingredient alchemy recipes **using only your currently unlocked ingredient effects** and **Skyrim's own native value calculation**.

一个《上古卷轴5：天际特别版 / 周年版》的 SKSE64 插件：仅基于玩家**当前已解锁的效果**，直接调用游戏**原生药水价值计算**，在炼金台原版界面中实时推荐最值钱的 2–3 材料配方。

---

## English

### Features

- **Single Best Potion (`单瓶最贵配方`)** — Finds the single highest-value 2- or 3-ingredient recipe available from your inventory.
- **Global Profit Optimizer (`整体最赚配方`)** — Plans across your whole ingredient inventory (time-budgeted approximate search with shadow-price iterations, local search, and remaining-plan reuse across consecutive crafts) to maximize total potion value rather than greedily spending rare ingredients on one bottle.
- **Native Value Calculation** — Uses Skyrim's own game settings, actor values, `Effect::SetMagnitude/SetDuration`, `BGSEntryPoint::HandleEntryPoint(kModAlchemyEffectiveness)`, and `MagicItem::CalculateTotalGoldValue`, with handling for `Physician`, `Benefactor`, `Poisoner`, and `Purity`. No hand-rolled potion value formula.
- **Ingredient Blacklist (`黑名单材料`)** — Hover an ingredient in the ingredient list and press **`B`** (configurable DirectInput scan code) to add/remove it from the persistent blacklist (`PluginName|LocalFormIDHex`, ESL/Light compatible).
- **Ingredient Reserve Rules** — Configure per-ingredient minimum reserve quantities in `AlchemyProfitAdvisor.ini`. Recommendations exclude reserved quantities, and crafting in the recommendation categories is blocked when hitting the reserve limit or using stale selections. Normal vanilla categories still allow manual crafting.
- **Vanilla Crafting Menu Integration** — Injects 3 categories into the left category column, swaps `filterFlag` cleanly without touching vanilla `0xFFFFFFFF`, displays a permanent single-line value banner in the top-right `MenuDescription`, and recovers categories after clearing selections with `F`.

### Requirements

- **Skyrim Special Edition / Anniversary Edition** (tested on **1.7.104.0**)
- **SKSE64** (matching your game runtime)
- **Address Library for SKSE Plugins** (All in One)

### Localization Note

- The three **left category names** can be customized in `AlchemyProfitAdvisor.ini` (keep them short to match vanilla Scaleform font sizing).
- The **top-right banner, `[黑]` blacklist prefix, and HUD toggle notifications** are currently hardcoded in Simplified Chinese. PRs or forks adding full English/i18n support are welcome!

### Installation

1. Install **SKSE64** and **Address Library for SKSE Plugins**.
2. Install `AlchemyProfitAdvisor-v1.1.4-SKSE.zip` using **Vortex** or **Mod Organizer 2**, OR extract it into your Skyrim `Data` folder so the files live at:
   - `Data/SKSE/Plugins/AlchemyProfitAdvisor.dll`
   - `Data/SKSE/Plugins/AlchemyProfitAdvisor.ini`
   - `Data/SKSE/Plugins/AlchemyProfitAdvisor_LICENSE.txt`
3. Launch Skyrim through `skse64_loader.exe`.

### Configuration (`AlchemyProfitAdvisor.ini`)

```ini
[General]
; Set to 1 to log detailed parity/UI debugging info
bDebugLogging=0
; DirectInput scan code for toggling blacklist (default 0x30 = B; set 0 to disable)
iBlacklistHotkeyScanCode=0x30
; Soft time budget (ms) for global profit search (enumeration/sorting may exceed)
fOptimizerTimeBudgetMs=15.0

[Categories]
; Keep labels short (5-6 CJK chars / concise English) to preserve vanilla font size
sCategoryBestSingle=单瓶最贵配方
sCategoryBestGlobal=整体最赚配方
sCategoryBlacklist=黑名单材料

; Optional per-ingredient reserve rule (PluginName|LocalFormIDHex=Count). Remove ';' to enable.
; Reserve.Skyrim.esm|0x2F44C=3
```

### Usage Notes

- **Value basis:** Predicted value matches the alchemy table preview gold value (merchant speech/barter prices, vendor gold limits, and ingredient purchase costs are not factored in).
- **Consecutive crafting:** If the recommended group changes after crafting a bottle, press **`F`** to clear the old selection before picking the new recipe. Both keyboard (`R`) and mouse crafting are guarded in the two recommendation categories.
- **Compatibility notes:** Tested on vanilla Chinese UI (`1.7.104.0`). **SkyUI**, **gamepad**, and **starting a new game directly from the main menu** have not yet been verified in-game.

### Building & Standalone Tests

The optimizer, enumeration, continuity, guard, persistence, and benchmark tests have **no Skyrim/CommonLib dependency**. On Windows with Visual Studio 2022 and CMake 3.21+:

```powershell
cmake -S . -B build-test -G "Visual Studio 17 2022" -A x64 -DBUILD_SKSE_PLUGIN=OFF
cmake --build build-test --config Release
ctest --test-dir build-test -C Release --output-on-failure
```

To build `AlchemyProfitAdvisor.dll`, provide `CommonLibSSE-NG` and its dependencies (`spdlog`, `DirectXTK`, `rapidcsv`) under `extern/` or pass:
- `-DAPA_EXTERN=<path-to-extern>`
- `-DCMAKE_PREFIX_PATH=<path-to-extern/prefix>`
- `-DRAPIDCSV_INCLUDE_DIRS=<path-to-rapidcsv/src>`
- *(For offline builds)* `FETCHCONTENT_SOURCE_DIR_COMMONLIB_SHARED` and `FETCHCONTENT_SOURCE_DIR_HDE64`.

### License

Released under the [MIT License](LICENSE).

---

## 中文说明

### 功能简介

- **单瓶最贵配方**：基于当前背包药材及已解锁效果，推荐单瓶价值最高的 2–3 材料组合。
- **整体最赚配方**：在整批库存范围内做限时近似规划（结合价值贪心、密度贪心、影子价格迭代、局部搜索以及连续制作方案复用），避免把稀有药材浪费在单瓶上，追求多瓶总收益更高。
- **原生价值计算**：不手写药水价值公式，直接读取游戏 GMST / 角色属性并调用原生 `Effect::SetMagnitude/SetDuration`、`BGSEntryPoint::HandleEntryPoint(kModAlchemyEffectiveness)` 与 `MagicItem::CalculateTotalGoldValue`，已适配医师、增益、毒师与净化（Purity）天赋。
- **黑名单排除（`黑名单材料`）**：在右侧材料栏选中药材后按 **`B`** 键即可加入/移出黑名单（自动按 `PluginName|LocalFormIDHex` 持久化保存，兼容 ESL 轻量插件）。
- **材料保留量（Reserve）**：可在 `AlchemyProfitAdvisor.ini` 中按插件名和本地 ID 指定保留数量。推荐会自动扣除保留量；在推荐分类下触及保留边界或仍选中旧配方时，会同时拦截键盘 `R` 和鼠标点击制作（切回原版普通分类仍可手动制作）。
- **原版界面无缝集成**：左侧分类字体大小统一，右上角常驻单行估价横幅，按 `F` 清空选材后自动恢复分类。

### 环境要求

- **Skyrim Special Edition / Anniversary Edition**（已在 **1.7.104.0** 原版中文界面完成实测）
- **SKSE64**（与游戏版本匹配）
- **Address Library for SKSE Plugins**（All in One）

### 本地化说明

- 左侧三个分类名称可在 `AlchemyProfitAdvisor.ini` 中自行修改（建议保持简短，避免触发原版 Scaleform 自动缩字）。
- 右上角横幅、`[黑]` 黑名单前缀与 HUD 提示当前内置简体中文，欢迎通过 PR 或 Fork 补充多语言支持。

### 安装方式

1. 安装 **SKSE64** 与 **Address Library for SKSE Plugins**。
2. 使用 **Vortex** / **Mod Organizer 2** 直接安装 `AlchemyProfitAdvisor-v1.1.4-SKSE.zip`，或手动解压至游戏 `Data` 目录（确保位于 `Data/SKSE/Plugins/` 下）。
3. 通过 `skse64_loader.exe` 启动游戏。

### 使用提示

- 估价基准为**炼金台成品预览价值**，不含商人议价倍率、商人金币上限及购买成本。
- 连续制作后若推荐换组，请先按 **`F`** 清空旧选材再选新配方；两个推荐分类下均已启用键盘与鼠标防误做拦截。
- 当前未完成 **SkyUI**、**手柄** 以及 **主菜单直接开新档** 的实机验证；超大模组库存下 `15 ms` 为搜索软预算，枚举与排序仍可能耗时更久。

### 开源协议

本项目基于 [MIT License](LICENSE) 开源。
