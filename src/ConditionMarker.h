#pragma once
#include "ConditionCore.h"
#include <cstddef>

namespace ConditionSystem
{
    template <class Record>
    void SetConditionMarker(Record& record, RE::TESBoundObject* object)
    {
        if constexpr (requires { record.conditionThreshold; }) {
            if (record.size >= offsetof(Record, conditionThreshold) + sizeof(record.conditionThreshold))
                record.conditionThreshold = ConditionMarkerThreshold(object);
        }
    }
}
