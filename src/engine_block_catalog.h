#pragma once

#include "voxel_engine.h"

#include <cstdint>
#include <string>
#include <vector>

namespace absenscraft
{
    struct EngineBlockDefinition
    {
        BlockId id = 0;
        std::string name;
        uint32_t rgba = 0x8a929dff;
        bool solid = true;
        bool transparent = false;
    };

    class EngineBlockCatalog
    {
    public:
        EngineBlockCatalog();

        bool Set(EngineBlockDefinition definition);
        const EngineBlockDefinition* Find(BlockId id) const;
        const std::vector<EngineBlockDefinition>& Definitions() const { return definitions_; }
        void Clear();

    private:
        std::vector<EngineBlockDefinition> definitions_;
    };
}
