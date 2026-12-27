#include "Optimizer.h"
#include <bit>
#include <iostream>
#include <array>
#include <algorithm>
using namespace AlchemyOptimizer;

struct Case {
    std::array<unsigned,16> expected{}, calls{}, values{};
    bool sorted = true;
};
std::uint32_t evaluate(const std::vector<std::size_t>& ids, void* ptr)
{
    auto& c = *static_cast<Case*>(ptr);
    if (!std::is_sorted(ids.begin(),ids.end())) c.sorted = false;
    unsigned mask = 0;
    for (auto i : ids) mask |= 1u << i;
    ++c.calls[mask];
    return c.values[mask];
}
int main()
{
    // Each of six edges may be absent, shared but worth zero, or positive.
    for (unsigned scenario=0; scenario<729; ++scenario) {
        Case c;
        std::vector<IngredientInput> stock(4);
        unsigned state=scenario;
        for (unsigned i=0; i<4; ++i) {
            stock[i].formID=i+1;
            stock[i].count=1;
            for (unsigned j=i+1; j<4; ++j) {
                const unsigned edge=(1u<<i)|(1u<<j);
                const auto kind=state%3;
                state/=3;
                if (!kind) continue;
                stock[i].knownEffects.push_back(edge);
                stock[j].knownEffects.push_back(edge);
                c.expected[edge]=1;
                c.values[edge]=kind==2 ? 40 : 0;
            }
        }
        unsigned single=0, batch=0;
        for (unsigned mask=1; mask<16; ++mask) {
            if (std::popcount(mask)==3) {
                unsigned edges=0;
                for (unsigned bit=1; bit<16; bit*=2)
                    if (mask&bit) edges+=c.expected[mask^bit];
                if (edges>=2) {
                    c.expected[mask]=1;
                    c.values[mask]=100;
                }
            }
            single=std::max(single,c.values[mask]);
            batch=std::max(batch,c.values[mask]+c.values[15^mask]);
        }
        const auto r=Solve(stock,evaluate,&c,100);
        if (!c.sorted || c.calls!=c.expected || single!=r.bestSingleValue || batch!=r.bestGlobalTotalGold) {
            std::cerr<<"Mismatch in scenario "<<scenario<<'\n';
            return 1;
        }
    }
    std::cout<<"[PASS] 729 graphs, exact candidate coverage, order, uniqueness and totals\n";
}
