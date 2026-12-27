#include "Optimizer.h"
#include <algorithm>
#include <array>
#include <iostream>
#include <random>
using namespace AlchemyOptimizer;
using Stock=std::vector<IngredientInput>;
struct Data {
    Stock items;
    std::array<unsigned,4096> price{};
};
unsigned eval(const std::vector<std::size_t>& ids, void* ptr) {
    auto& d=*static_cast<Data*>(ptr);
    unsigned mask=0;
    for(auto i:ids) mask|=1u<<d.items[i].formID;
    return d.price[mask];
}
bool valid(const Data& d,const OptimizationResult& r) {
    std::array<unsigned,12> stock{};
    for(auto& item:d.items) stock[item.formID]=item.count;
    std::uint64_t sum=0;
    unsigned bottles=0;
    for(auto& p:r.plan){
        unsigned mask=0;
        if(!p.quantity || p.formIDs.size()<2 || p.formIDs.size()>3) return false;
        for(auto id:p.formIDs){
            if(id>=12 || (mask&(1u<<id)) || stock[id]<p.quantity) return false;
            stock[id]-=p.quantity;
            mask|=1u<<id;
        }
        sum+=d.price[mask]*p.quantity;
        bottles+=p.quantity;
    }
    return sum==r.bestGlobalTotalGold && bottles==r.bestGlobalTotalPotions;
}
int main(){
    PlanEntry used{{1,2,3},3};
    std::unordered_map<unsigned,unsigned> stock{{1,7},{2,3},{3,4}};
    Stock now{{3,2},{1,5},{2,1}};
    if(Consumed(used,stock,now)!=2) return 5;
    now.pop_back();
    if(Consumed(used,stock,now)!=2) return 6;
    now[0].count=4;
    if(Consumed(used,stock,now)!=0) return 7;
    if(Consumed(used,stock,{})!=3 || Consumed(used,{},now)) return 8;
    std::cout<<"[PASS] net stock changes, reordering, partial decrease and exhaustion\n";
    std::mt19937 gen(113);
    unsigned gains=0, refined=0;
    for(unsigned k=0;k<100;++k){
        Data d;
        for(unsigned i=0;i<12;i++) d.items.push_back({i,1u+unsigned(gen()%5),1,{1}});
        for(auto& v:d.price) v=1+gen()%1000;
        auto r=Solve(d.items,eval,&d,100);
        if(!valid(d,r)) return 1;
        for(unsigned j=0;j<5 && !r.plan.empty();j++){
            auto floor=r.bestGlobalTotalGold-r.bestGlobalRecipeValue;
            for(auto id:r.bestGlobalFormIDs)
                for(auto& item:d.items) if(item.formID==id) --item.count;
            --r.plan.front().quantity;
            std::reverse(d.items.begin(),d.items.end());
            if(j==0) {
                auto fresh=Solve(d.items,eval,&d,100);
                auto warm=Solve(d.items,eval,&d,100,r.plan);
                if(!valid(d,warm) || warm.bestGlobalTotalGold<floor ||
                    warm.bestGlobalTotalGold<fresh.bestGlobalTotalGold) return 9;
                if(warm.bestGlobalTotalGold>floor && warm.bestGlobalTotalGold>fresh.bestGlobalTotalGold)
                    ++refined;
            }
            auto cold=Solve(d.items,eval,&d,0);
            r=Solve(d.items,eval,&d,0,r.plan);
            if(!valid(d,r) || r.bestGlobalTotalGold<floor ||
                r.bestGlobalTotalGold<cold.bestGlobalTotalGold ||
                r.bestSingleValue!=cold.bestSingleValue) return 2;
            gains+=r.bestGlobalTotalGold>cold.bestGlobalTotalGold;
        }
        d.items.erase(d.items.begin());
        for(auto& v:d.price) v=1+gen()%500;
        if(!valid(d,Solve(d.items,eval,&d,0,r.plan))) return 3;
    }
    std::cout<<"[PASS] 100 inventories x 5 crafts, reorder, exclusion and repricing. "
             <<gains<<" improvements vs cold greedy with exhausted budget\n";
    std::cout<<"[PASS] "<<refined<<" cases beating both unmodified remainder and fresh search\n";
    if(!refined) return 10;
    Stock sparse(513);
    sparse[0]={1,1,1,{1}}; sparse[1]={2,1,1,{1,2}}; sparse[512]={3,1,1,{2}};
    auto r=Solve(sparse,[](auto& ids,void*)->unsigned{return ids.size()==3?100:0;},nullptr);
    return r.bestSingleValue==100 && r.evaluatedRecipes==3 ? 0 : 4;
}
