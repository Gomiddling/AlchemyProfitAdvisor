#include "Reserve.h"
#include <iostream>
#ifdef _WIN32
#include "Storage.h"
#endif
int main()
{
    static_assert(Reserve::Available(-1, 3)==0);
    static_assert(Reserve::Available(5, 3)==2);
    static_assert(Reserve::Available(3, 3)==0);
    static_assert(Reserve::Available(2, 3)==0);
    static_assert(!Reserve::Protected(false, 3, 3));
    static_assert(!Reserve::Protected(true, 1, 0));
    static_assert(Reserve::Protected(true, 3, 3));
    static_assert(Reserve::Protected(true, 2, 3));
    static_assert(!Reserve::Protected(true, 4, 3));
    std::cout<<"[PASS] reserve boundaries and category scope\n";
#ifdef _WIN32
    auto path = std::filesystem::current_path() / ("apa-test-" + std::to_string(GetCurrentProcessId()) + ".txt");
    if (std::filesystem::exists(path)) return 1;
    if (!Storage::Replace(path,"first") || !Storage::Replace(path,"second")) return 2;
    HANDLE lock = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if (lock == INVALID_HANDLE_VALUE) return 3;
    bool changed = Storage::Replace(path,"broken");
    CloseHandle(lock);
    std::string data;
    std::ifstream(path) >> data;
    if (changed || data != "second") return 4;
    std::filesystem::remove(path);
    std::cout<<"[PASS] atomic replace, locked destination preserves previous file\n";
#endif
}
