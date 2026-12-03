#include "engine_block_catalog.h"

#include <algorithm>
#include <utility>

namespace absenscraft
{
EngineBlockCatalog::EngineBlockCatalog()
{
    Set({1,"Stone",0x8a929dff,true,false});
    Set({2,"Dirt",0x795548ff,true,false});
    Set({3,"Grass",0x72a458ff,true,false});
    Set({4,"Wood",0x986b42ff,true,false});
}

bool EngineBlockCatalog::Set(EngineBlockDefinition definition)
{
    if(definition.id==0||definition.name.empty()) return false;
    const auto existing=std::find_if(definitions_.begin(),definitions_.end(),[&](const EngineBlockDefinition& item){return item.id==definition.id;});
    if(existing==definitions_.end()) definitions_.push_back(std::move(definition));
    else *existing=std::move(definition);
    std::sort(definitions_.begin(),definitions_.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    return true;
}

const EngineBlockDefinition* EngineBlockCatalog::Find(BlockId id) const
{
    const auto found=std::lower_bound(definitions_.begin(),definitions_.end(),id,
        [](const EngineBlockDefinition& item,BlockId key){return item.id<key;});
    return found==definitions_.end()||found->id!=id?nullptr:&*found;
}

void EngineBlockCatalog::Clear()
{
    definitions_.clear();
}
}
