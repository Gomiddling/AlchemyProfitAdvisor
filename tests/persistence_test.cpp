// Test production persistence code with just the game form registry stubbed.
#include <cstdint>
#include <vector>
#include <string>
#include <iostream>
namespace logger {
    template<class... T> void info(T&&...) {}
    template<class... T> void error(T&&...) {}
}
namespace RE {
    using FormID = std::uint32_t;
    struct File {
        const char* fileName="Sample.esl";
        bool IsLight() const { return true; }
    };
    struct TESForm {
        FormID GetFormID() const { return 0xfe001abc; }
        static TESForm* LookupByID(FormID id) {
            static TESForm f;
            return id == f.GetFormID() ? &f : nullptr;
        }
        File* GetFile(int) { static File f; return &f; }
    };
    struct IngredientItem : TESForm {};
    struct TESDataHandler {
        static TESDataHandler* GetSingleton() { static TESDataHandler h; return &h; }
        TESForm* LookupForm(FormID id, const std::string& name) {
            return id==0xabc && name=="sample.esl" ? TESForm::LookupByID(0xfe001abc) : nullptr;
        }
    };
}
#include "../src/Config.cpp"
#include "../src/Blacklist.cpp"
int main() {
    using namespace Blacklist;
    RE::IngredientItem herb;
    auto file = std::filesystem::current_path() / ("apa-config-" + std::to_string(GetCurrentProcessId()) + ".txt");
    if (std::filesystem::exists(file)) return 1;
    std::ofstream(file)<<"Reserve.sample.esl | 0xABC = 3\nbDebugLogging=1\nfOptimizerTimeBudgetMs=nan\niBlacklistHotkeyScanCode=0x22\n";
    Config::Load(file);
    auto& cfg=Config::Get();
    if (cfg.reserve.at(herb.GetFormID())!=3 || !cfg.debugLogging ||
        cfg.optimizerTimeBudgetMs!=15 || cfg.blacklistHotkeyScanCode!=0x22) return 2;
    std::ofstream(file)<<"Reserve.sample.esl|ABC=3\nReserve.sample.esl|ABC=0\n"
        <<"Reserve.sample.esl|+ABC=1\nReserve.sample.esl|-FFFFF544=1\n"
        <<"iBlacklistHotkeyScanCode=+0x22\niBlacklistHotkeyScanCode=-0xffffffde\n";
    Config::Load(file);
    if(!cfg.reserve.empty() || cfg.blacklistHotkeyScanCode!=0x30) return 9;
    std::cout<<"[PASS] zero cancels reserve, signed IDs and hotkeys rejected\n";
    std::ofstream(file)<<"sample.esl|0xABCgarbage\nsample.esl|0x1000000\n";
    Load(file);
    if (Size()!=0 || Toggle(&herb,file)!=Change::Added) return 3;
    Load(file);
    if (!Contains(&herb) || Size()!=1) return 4;
    HANDLE lock=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if (lock==INVALID_HANDLE_VALUE) return 5;
    auto result=Toggle(&herb,file);
    CloseHandle(lock);
    if (result!=Change::Failed || !Contains(&herb) || Size()!=1) return 6;
    Load(file);
    if (!Contains(&herb) || Toggle(&herb,file)!=Change::Removed) return 7;
    Load(file);
    if (Contains(&herb) || Size()) return 8;
    std::filesystem::remove(file);
    std::cout<<"[PASS] config, invalid IDs, simulated ESL, reload and rollback\n";
}
