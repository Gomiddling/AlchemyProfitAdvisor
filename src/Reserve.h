#pragma once
#include <cstdint>
namespace Reserve {
    constexpr std::uint32_t Available(std::int32_t count, std::uint32_t keep)
    {
        return count > 0 && static_cast<std::uint32_t>(count) > keep ?
            static_cast<std::uint32_t>(count) - keep : 0;
    }
    constexpr bool Protected(bool recommended, std::int32_t count, std::uint32_t keep)
    {
        return recommended && keep != 0 && !Available(count, keep);
    }
}
