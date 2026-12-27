#include "Optimizer.h"
#include <algorithm>
#include <chrono>
#include <iostream>
using namespace AlchemyOptimizer;
using Inputs=std::vector<IngredientInput>;
uint32_t bridge(const std::vector<size_t>& ids,void* ptr){
    auto& a=*static_cast<Inputs*>(ptr);
    if(ids.size()==3) return 100;
    return a[ids[0]].formID+a[ids[1]].formID==5 ? 40 : 0;
}
uint32_t dense(const std::vector<size_t>&,void*){return 10;}
int main(){
    Inputs a{{1,1,0,{1}},{2,1,0,{1,2}},{3,1,0,{2}}};
    int missed=0;
    do{
        auto r=Solve(a,bridge,&a);
        std::cout<<a[0].formID<<a[1].formID<<a[2].formID<<" expected=100 actual="<<r.bestSingleValue<<" batch="<<r.bestGlobalTotalGold<<"\n";
        missed+=r.bestSingleValue!=100 || r.bestGlobalTotalGold!=100;
    }while(std::next_permutation(a.begin(),a.end(),[](auto& x,auto& y){return x.formID<y.formID;}));
    for(unsigned n:{60,100,150,200}){
        Inputs stock;
        for(unsigned i=1;i<=n;++i) stock.push_back({i,1,0,{1}});
        for(int k=0;k<3;++k){
            auto t=std::chrono::steady_clock::now();
            auto r=Solve(stock,dense,nullptr,15);
            double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
            std::cout<<"n="<<n<<" evaluated="<<r.evaluatedRecipes<<" ms="<<ms<<"\n";
        }
    }
    return missed;
}
