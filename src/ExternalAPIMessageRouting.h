#pragma once

#include <cstdint>

namespace ConditionSystem::ExternalAPI
{
    inline constexpr std::uint32_t kDurabilityRequest = 'CDRI';
    inline constexpr std::uint32_t kDurabilityResponse = 'CDRO';
    inline constexpr std::uint32_t kAnimationRequest = 'CSAI';
    inline constexpr std::uint32_t kAnimationResponse = 'CSAO';

    struct ResponseRoute
    {
        std::uint32_t messageType{ 0 };
        const char* receiver{ nullptr };
    };

    inline bool ResolveResponseRoute(std::uint32_t requestType, const char* sender, ResponseRoute& route)
    {
        if (!sender || sender[0] == '\0') return false;
        if (requestType == kDurabilityRequest) route.messageType = kDurabilityResponse;
        else if (requestType == kAnimationRequest) route.messageType = kAnimationResponse;
        else return false;
        route.receiver = sender;
        return true;
    }
}
