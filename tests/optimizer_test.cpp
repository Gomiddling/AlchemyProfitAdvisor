#include "Optimizer.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace
{
	struct MockTable
	{
		std::map<std::vector<std::size_t>, std::uint32_t> values;
	};

	std::uint32_t MockEval(const std::vector<std::size_t>& a_indices, void* a_userData)
	{
		auto* table = static_cast<MockTable*>(a_userData);
		auto  it = table->values.find(a_indices);
		return it != table->values.end() ? it->second : 0;
	}

	void TestUserExample1500vs1900()
	{
		// User's exact example:
		//   A+B+C = 1500
		//   A+D   = 1000
		//   B+C   = 900
		// Counts: A=1, B=1, C=1, D=1
		// Best single: A+B+C (1500)
		// Best global: {A+D, B+C} (1900) -> top recipe shown is A+D (1000)
		std::vector<AlchemyOptimizer::IngredientInput> ings{
			{ 0x01, 1, 0, { 1, 2 } },  // A
			{ 0x02, 1, 0, { 1, 3 } },  // B
			{ 0x03, 1, 0, { 3 } },     // C
			{ 0x04, 1, 0, { 2 } },     // D
		};

		MockTable table;
		table.values[{ 0, 1 }] = 400;      // A+B
		table.values[{ 0, 3 }] = 1000;     // A+D
		table.values[{ 1, 2 }] = 900;      // B+C
		table.values[{ 0, 1, 2 }] = 1500;  // A+B+C

		const auto res = AlchemyOptimizer::Solve(ings, MockEval, &table);
		assert(res.bestSingleValue == 1500);
		assert((res.bestSingleFormIDs == std::vector<std::uint32_t>{ 0x01, 0x02, 0x03 }));
		assert(res.bestGlobalTotalGold == 1900);
		assert(res.bestGlobalTotalPotions == 2);
		assert(res.bestGlobalRecipeValue == 1000);
		assert((res.bestGlobalFormIDs == std::vector<std::uint32_t>{ 0x01, 0x04 }));
		std::cout << "[PASS] TestUserExample1500vs1900\n";
	}

	void TestDominancePruningSavesThirdIngredient()
	{
		// A+B = 800, A+B+C = 800 (adding C gives zero extra value) -> must pick A+B!
		std::vector<AlchemyOptimizer::IngredientInput> ings{
			{ 0x10, 2, 0, { 10 } },
			{ 0x11, 2, 0, { 10 } },
			{ 0x12, 2, 0, { 10 } },
		};
		MockTable table;
		table.values[{ 0, 1 }] = 800;
		table.values[{ 0, 2 }] = 600;
		table.values[{ 1, 2 }] = 500;
		table.values[{ 0, 1, 2 }] = 800;

		const auto res = AlchemyOptimizer::Solve(ings, MockEval, &table);
		assert(res.bestSingleValue == 800);
		assert((res.bestSingleFormIDs == std::vector<std::uint32_t>{ 0x10, 0x11 }));
		assert(res.bestGlobalTotalGold == 1900);
		assert(res.bestGlobalTotalPotions == 3);
		std::cout << "[PASS] TestDominancePruningSavesThirdIngredient\n";
	}

	void TestBridgeTriple()
	{
		// A shares eff1 with C, B shares eff2 with C, A and B share NO effect.
		// C is the bridge: A+C=500, B+C=500, A+B+C=1200.
		std::vector<AlchemyOptimizer::IngredientInput> ings{
			{ 0x20, 1, 0, { 1 } },     // A
			{ 0x21, 1, 0, { 2 } },     // B
			{ 0x22, 1, 0, { 1, 2 } },  // C (index 2, highest index)
		};
		MockTable table;
		table.values[{ 0, 2 }] = 500;
		table.values[{ 1, 2 }] = 500;
		table.values[{ 0, 1, 2 }] = 1200;

		const auto res = AlchemyOptimizer::Solve(ings, MockEval, &table);
		assert(res.bestSingleValue == 1200);
		assert((res.bestSingleFormIDs == std::vector<std::uint32_t>{ 0x20, 0x21, 0x22 }));
		assert(res.bestGlobalTotalGold == 1200);
		std::cout << "[PASS] TestBridgeTriple\n";
	}

	void TestBlacklistAndZeroCountExcluded()
	{
		// Only 1 active ingredient -> no recipes
		std::vector<AlchemyOptimizer::IngredientInput> ings{
			{ 0x30, 5, 0, { 1 } },
			{ 0x31, 0, 0, { 1 } },
		};
		MockTable table;
		table.values[{ 0, 1 }] = 999;

		const auto res = AlchemyOptimizer::Solve(ings, MockEval, &table);
		assert(res.bestSingleFormIDs.empty());
		assert(res.bestGlobalFormIDs.empty());
		assert(res.bestSingleValue == 0);
		assert(res.bestGlobalTotalGold == 0);
		std::cout << "[PASS] TestBlacklistAndZeroCountExcluded\n";
	}

	void TestMultiQuantityGlobalTradeoff()
	{
		// Two copies each of A,B,C,D.
		// A+B+C = 1400, A+D = 900, B+C = 850.
		// Greedy by value makes 2x (A+B+C) = 2800.
		// Optimal makes 2x (A+D) + 2x (B+C) = 3500.
		std::vector<AlchemyOptimizer::IngredientInput> ings{
			{ 0x40, 2, 0, { 1, 2 } },
			{ 0x41, 2, 0, { 1, 3 } },
			{ 0x42, 2, 0, { 3 } },
			{ 0x43, 2, 0, { 2 } },
		};
		MockTable table;
		table.values[{ 0, 1 }] = 300;
		table.values[{ 0, 3 }] = 900;
		table.values[{ 1, 2 }] = 850;
		table.values[{ 0, 1, 2 }] = 1400;

		const auto res = AlchemyOptimizer::Solve(ings, MockEval, &table);
		assert(res.bestSingleValue == 1400);
		assert(res.bestGlobalTotalGold == 3500);
		assert(res.bestGlobalTotalPotions == 4);
		assert(res.bestGlobalRecipeValue == 900);
		std::cout << "[PASS] TestMultiQuantityGlobalTradeoff\n";
	}
	void TestTieBreakPrefersStockAndCheapnessAndQty()
	{
		// Three recipes tied at 1000 gold:
		//   {0, 1}: minCount=1, baseSum=30 (rare!)
		//   {0, 2}: minCount=5, baseSum=25
		//   {0, 3}: minCount=5, baseSum=10 (cheapest + high stock -> must win!)
		std::vector<AlchemyOptimizer::IngredientInput> ings{
			{ 0x50, 10, 5, { 1 } },
			{ 0x51, 1, 25, { 1 } },
			{ 0x52, 5, 20, { 1 } },
			{ 0x53, 5, 5, { 1 } },
		};
		MockTable table;
		table.values[{ 0, 1 }] = 1000;
		table.values[{ 0, 2 }] = 1000;
		table.values[{ 0, 3 }] = 1000;

		const auto res = AlchemyOptimizer::Solve(ings, MockEval, &table);
		assert(res.bestSingleValue == 1000);
		assert((res.bestSingleFormIDs == std::vector<std::uint32_t>{ 0x50, 0x53 }));
		assert(res.bestGlobalRecipeQty == 5);
		assert(res.bestGlobalTotalPotions == 10);
		std::cout << "[PASS] TestTieBreakPrefersStockAndCheapnessAndQty\n";
	}
}

void TestChains()
{
    // All path weights in {1,2,3,4,5}. Independent exhaustive reference.
    for (unsigned code=0;code<625;++code) {
        std::vector<AlchemyOptimizer::IngredientInput> a;
        MockTable m;
        unsigned v=code;
        for (unsigned i=0;i<5;++i) {
            a.push_back({i+1,1,0,{i+1,i+2}});
            if (i) { m.values[{i-1,i}]=1+v%5; v/=5; }
        }
        unsigned best=0;
        for(unsigned mask=0;mask<16;++mask) {
            if(mask & (mask<<1)) continue;
            unsigned sum=0;
            for(unsigned j=0;j<4;++j) if(mask&(1u<<j)) sum+=m.values.at({j,j+1});
            if(sum>best) best=sum;
        }
        assert(AlchemyOptimizer::Solve(a,MockEval,&m,150).bestGlobalTotalGold==best);
        if(code==0) {
            m.values={{{0,1},65},{{1,2},134},{{2,3},128},{{3,4},58}};
            assert(AlchemyOptimizer::Solve(a,MockEval,&m,150).bestGlobalTotalGold==193);
        }
    }
    std::cout<<"[PASS] 626 chain cases\n";
}

void TestComponents()
{
    std::vector<AlchemyOptimizer::IngredientInput> a{
        {1,4,1,{1}}, {2,4,1,{2}}, {3,4,1,{1,2}},
        {4,1,1,{3,4}}, {5,1,1,{3}}, {6,1,1,{4}},
        {7,2,1,{5}}, {8,2,1,{5}}, {9,2,1,{5}}
    };
    MockTable m;
    m.values={{{0,2},20},{{1,2},30},{{0,1,2},100},
              {{3,4},20},{{3,5},30},{{3,4,5},100},
              {{6,7},80},{{6,8},60},{{7,8},50}};
    auto r=AlchemyOptimizer::Solve(a,MockEval,&m,150);
    assert((r.bestSingleFormIDs==std::vector<std::uint32_t>{1,2,3}));
    assert(r.bestGlobalTotalGold==690 && r.bestGlobalTotalPotions==8);
    assert(r.bestGlobalRecipeQty==4);
    std::cout<<"[PASS] independent groups and bridge tie\n";
}

int main()
{
	TestComponents(); TestChains();
    TestUserExample1500vs1900();
	TestDominancePruningSavesThirdIngredient();
	TestBridgeTriple();
	TestBlacklistAndZeroCountExcluded();
	TestMultiQuantityGlobalTradeoff();
	TestTieBreakPrefersStockAndCheapnessAndQty();
	std::cout << "All optimizer tests passed.\n";
	return 0;
}
