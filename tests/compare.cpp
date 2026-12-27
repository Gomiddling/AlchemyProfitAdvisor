#include "Optimizer.h"
#include <iostream>
#include <random>
#include <array>
using namespace AlchemyOptimizer;
using Prices=std::array<unsigned,4096>;
unsigned eval(const std::vector<std::size_t>& ids,void* ptr){
    unsigned mask=0;
    for(auto i:ids) mask|=1u<<i;
    return (*static_cast<Prices*>(ptr))[mask];
}
int main(){
    std::mt19937 gen(113);
    std::cout<<"case,single,total\n";
    for(unsigned k=0;k<500;k++){
        Prices prices;
        std::vector<IngredientInput> items;
        for(unsigned i=0;i<12;i++) items.push_back({i,1u+unsigned(gen()%5),1,{1}});
        for(auto& p:prices) p=1+gen()%1000;
        auto r=Solve(items,eval,&prices,15);
        std::cout<<k<<","<<r.bestSingleValue<<","<<r.bestGlobalTotalGold<<"\n";
    }
}
