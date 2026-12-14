#pragma once

#include <cstdint>
#include <string>

namespace ConditionSystem
{
    struct ProviderStrength
    {
        int providerPriority{ 0 };
        std::uint32_t pluginLoadOrder{ 0 };
        std::string providerFile;
        std::string sourceKey;
    };

    // Positive means left wins. Equal provider strength is resolved by stable
    // lexical keys so directory enumeration order never chooses a winner.
    inline int CompareProviderStrength(const ProviderStrength& left, const ProviderStrength& right, bool jsonPriorityFirst)
    {
        if (jsonPriorityFirst) {
            if (left.providerPriority != right.providerPriority)
                return left.providerPriority > right.providerPriority ? 1 : -1;
            if (left.pluginLoadOrder != right.pluginLoadOrder)
                return left.pluginLoadOrder > right.pluginLoadOrder ? 1 : -1;
        } else {
            if (left.pluginLoadOrder != right.pluginLoadOrder)
                return left.pluginLoadOrder > right.pluginLoadOrder ? 1 : -1;
            if (left.providerPriority != right.providerPriority)
                return left.providerPriority > right.providerPriority ? 1 : -1;
        }
        if (left.providerFile != right.providerFile)
            return left.providerFile < right.providerFile ? 1 : -1;
        if (left.sourceKey != right.sourceKey)
            return left.sourceKey < right.sourceKey ? 1 : -1;
        return 0;
    }
}
