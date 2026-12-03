#include "engine_scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace absenscraft
{
namespace
{
    constexpr uint32_t SceneFileVersion=2;
    constexpr uint64_t MaxSceneObjects=1'000'000;
    constexpr uint64_t MaxWorldBlocks=32'000'000;

    void WriteBytes(std::ostream& out,const char* bytes,size_t count)
    {
        out.write(bytes,static_cast<std::streamsize>(count));
        if(!out) throw std::runtime_error("Could not write scene file.");
    }

    void ReadBytes(std::istream& in,char* bytes,size_t count)
    {
        in.read(bytes,static_cast<std::streamsize>(count));
        if(!in) throw std::runtime_error("Scene file is truncated or unreadable.");
    }

    void WriteU8(std::ostream& out,uint8_t value) { const char byte=static_cast<char>(value); WriteBytes(out,&byte,1); }
    uint8_t ReadU8(std::istream& in) { char byte=0; ReadBytes(in,&byte,1); return static_cast<uint8_t>(byte); }

    void WriteU16(std::ostream& out,uint16_t value)
    {
        const char bytes[2]={static_cast<char>(value&0xff),static_cast<char>((value>>8)&0xff)};
        WriteBytes(out,bytes,sizeof(bytes));
    }

    uint16_t ReadU16(std::istream& in)
    {
        char bytes[2]{}; ReadBytes(in,bytes,sizeof(bytes));
        return static_cast<uint16_t>(static_cast<uint8_t>(bytes[0])|(static_cast<uint16_t>(static_cast<uint8_t>(bytes[1]))<<8));
    }

    void WriteU32(std::ostream& out,uint32_t value)
    {
        char bytes[4]{};
        for(unsigned i=0;i<4;++i) bytes[i]=static_cast<char>((value>>(i*8))&0xff);
        WriteBytes(out,bytes,sizeof(bytes));
    }

    uint32_t ReadU32(std::istream& in)
    {
        char bytes[4]{}; ReadBytes(in,bytes,sizeof(bytes));
        uint32_t value=0;
        for(unsigned i=0;i<4;++i) value|=static_cast<uint32_t>(static_cast<uint8_t>(bytes[i]))<<(i*8);
        return value;
    }

    void WriteU64(std::ostream& out,uint64_t value)
    {
        char bytes[8]{};
        for(unsigned i=0;i<8;++i) bytes[i]=static_cast<char>((value>>(i*8))&0xff);
        WriteBytes(out,bytes,sizeof(bytes));
    }

    uint64_t ReadU64(std::istream& in)
    {
        char bytes[8]{}; ReadBytes(in,bytes,sizeof(bytes));
        uint64_t value=0;
        for(unsigned i=0;i<8;++i) value|=static_cast<uint64_t>(static_cast<uint8_t>(bytes[i]))<<(i*8);
        return value;
    }

    void WriteFloat(std::ostream& out,float value)
    {
        uint32_t bits=0; std::memcpy(&bits,&value,sizeof(bits)); WriteU32(out,bits);
    }

    float ReadFloat(std::istream& in)
    {
        const uint32_t bits=ReadU32(in); float value=0; std::memcpy(&value,&bits,sizeof(value)); return value;
    }

    void WriteString(std::ostream& out,const std::string& value)
    {
        if(value.size()>1024*1024) throw std::runtime_error("Scene string exceeds the 1 MiB limit.");
        WriteU32(out,static_cast<uint32_t>(value.size()));
        WriteBytes(out,value.data(),value.size());
    }

    std::string ReadString(std::istream& in)
    {
        const uint32_t length=ReadU32(in);
        if(length>1024*1024) throw std::runtime_error("Scene string exceeds the 1 MiB limit.");
        std::string value(length,'\0');
        if(length) ReadBytes(in,value.data(),length);
        return value;
    }

    bool ValidTransform(const EngineTransform& transform)
    {
        for(float value:transform.position) if(!std::isfinite(value)) return false;
        for(float value:transform.scale) if(!std::isfinite(value)||std::abs(value)<1e-6f) return false;
        float lengthSquared=0.0f;
        for(float value:transform.rotation)
        {
            if(!std::isfinite(value)) return false;
            lengthSquared+=value*value;
        }
        return lengthSquared>=1e-12f;
    }

    EngineTransform ReadTransform(std::istream& in)
    {
        EngineTransform transform;
        for(float& value:transform.position) value=ReadFloat(in);
        for(float& value:transform.rotation) value=ReadFloat(in);
        for(float& value:transform.scale) value=ReadFloat(in);
        if(!ValidTransform(transform)) throw std::runtime_error("Scene contains an invalid object transform.");
        float lengthSquared=0.0f;
        for(float value:transform.rotation) lengthSquared+=value*value;
        const float inverseLength=1.0f/std::sqrt(lengthSquared);
        for(float& value:transform.rotation) value*=inverseLength;
        return transform;
    }
}

EngineScene::EngineScene(std::string name)
    : name_(name.empty()?"Untitled Scene":std::move(name))
{
}

EngineScene EngineScene::Load(const std::filesystem::path& path)
{
    std::ifstream in(path,std::ios::binary);
    if(!in) throw std::runtime_error("Could not open scene file.");
    char magic[4]{}; ReadBytes(in,magic,sizeof(magic));
    if(std::string(magic,sizeof(magic))!="ACSC") throw std::runtime_error("Scene file signature is invalid.");
    if(ReadU32(in)!=SceneFileVersion) throw std::runtime_error("Scene file version is unsupported.");
    EngineScene scene(ReadString(in));
    if(scene.name_.empty()) throw std::runtime_error("Scene name must not be empty.");
    scene.blocks_.Clear();
    const uint32_t definitionCount=ReadU32(in);
    if(definitionCount>std::numeric_limits<BlockId>::max()) throw std::runtime_error("Scene block definition count exceeds the ID range.");
    for(uint32_t i=0;i<definitionCount;++i)
    {
        EngineBlockDefinition definition;
        definition.id=ReadU16(in);
        definition.name=ReadString(in);
        definition.rgba=ReadU32(in);
        const uint8_t flags=ReadU8(in);
        if((flags&~uint8_t{3})!=0) throw std::runtime_error("Scene block definition has unsupported flags.");
        definition.solid=(flags&1)!=0;
        definition.transparent=(flags&2)!=0;
        if(scene.blocks_.Find(definition.id)||!scene.blocks_.Set(std::move(definition)))
            throw std::runtime_error("Scene contains a duplicate or invalid block definition.");
    }
    const uint64_t objectCount=ReadU64(in);
    if(objectCount>MaxSceneObjects) throw std::runtime_error("Scene object count exceeds the safety limit.");
    std::set<EngineObjectId> ids;
    EngineObjectId maximumObjectId=0;
    for(uint64_t i=0;i<objectCount;++i)
    {
        EngineObject object;
        object.id=ReadU64(in);
        object.name=ReadString(in);
        const uint8_t enabled=ReadU8(in);
        if(enabled>1) throw std::runtime_error("Scene contains an invalid enabled flag.");
        object.enabled=enabled!=0;
        object.transform=ReadTransform(in);
        if(object.id==0||object.name.empty()||!ids.insert(object.id).second)
            throw std::runtime_error("Scene contains an invalid or duplicate object ID/name.");
        maximumObjectId=std::max(maximumObjectId,object.id);
        scene.objects_.push_back(std::move(object));
    }
    scene.nextObjectId_=maximumObjectId==std::numeric_limits<EngineObjectId>::max()?0:maximumObjectId+1;

    const uint64_t blockCount=ReadU64(in);
    if(blockCount>MaxWorldBlocks) throw std::runtime_error("Scene voxel count exceeds the 32-million-block safety limit.");
    for(uint64_t i=0;i<blockCount;++i)
    {
        WorldPosition position{static_cast<int32_t>(ReadU32(in)),static_cast<int32_t>(ReadU32(in)),static_cast<int32_t>(ReadU32(in))};
        const BlockId block=ReadU16(in);
        if(block==0||!scene.blocks_.Find(block)||scene.world_.GetBlock(position)!=0)
            throw std::runtime_error("Scene contains an empty or duplicate voxel record.");
        scene.world_.SetBlock(position,block);
    }
    char trailing=0;
    if(in.read(&trailing,1)) throw std::runtime_error("Scene file has unexpected trailing data.");
    if(!in.eof()) throw std::runtime_error("Could not finish reading scene file.");
    scene.revision_=1;
    return scene;
}

void EngineScene::Save(const std::filesystem::path& path) const
{
    if(name_.empty()||name_.size()>1024*1024) throw std::runtime_error("Scene name is empty or too long.");
    if(objects_.size()>MaxSceneObjects) throw std::runtime_error("Scene object count exceeds the safety limit.");
    const std::vector<WorldBlock> blocks=world_.OccupiedBlocks();
    if(blocks.size()>MaxWorldBlocks) throw std::runtime_error("Scene voxel count exceeds the 32-million-block safety limit.");
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    if(!out) throw std::runtime_error("Could not open scene file for writing.");
    WriteBytes(out,"ACSC",4); WriteU32(out,SceneFileVersion); WriteString(out,name_);
    WriteU32(out,static_cast<uint32_t>(blocks_.Definitions().size()));
    for(const EngineBlockDefinition& definition:blocks_.Definitions())
    {
        if(definition.id==0||definition.name.empty()) throw std::runtime_error("Scene contains an invalid block definition.");
        WriteU16(out,definition.id); WriteString(out,definition.name); WriteU32(out,definition.rgba);
        WriteU8(out,static_cast<uint8_t>((definition.solid?1:0)|(definition.transparent?2:0)));
    }
    WriteU64(out,static_cast<uint64_t>(objects_.size()));
    for(const EngineObject& object:objects_)
    {
        if(object.id==0||object.name.empty()||!ValidTransform(object.transform))
            throw std::runtime_error("Scene contains an invalid object; it cannot be saved.");
        WriteU64(out,object.id); WriteString(out,object.name); WriteU8(out,object.enabled?1:0);
        for(float value:object.transform.position) WriteFloat(out,value);
        for(float value:object.transform.rotation) WriteFloat(out,value);
        for(float value:object.transform.scale) WriteFloat(out,value);
    }
    WriteU64(out,static_cast<uint64_t>(blocks.size()));
    for(const WorldBlock& block:blocks)
    {
        if(!blocks_.Find(block.block)) throw std::runtime_error("Scene voxel references a block missing from its catalog.");
        WriteU32(out,static_cast<uint32_t>(block.position.x));
        WriteU32(out,static_cast<uint32_t>(block.position.y));
        WriteU32(out,static_cast<uint32_t>(block.position.z));
        WriteU16(out,block.block);
    }
    out.flush();
    if(!out) throw std::runtime_error("Could not finish writing scene file.");
}

EngineObjectId EngineScene::CreateObject(std::string name)
{
    if(name.empty()||nextObjectId_==0) return 0;
    const EngineObjectId id=nextObjectId_++;
    objects_.push_back({id,std::move(name),{},true});
    ++revision_;
    return id;
}

SceneResult EngineScene::DestroyObject(EngineObjectId id)
{
    const auto found=std::find_if(objects_.begin(),objects_.end(),[id](const EngineObject& object){return object.id==id;});
    if(found==objects_.end()) return {false,"ObjectNotFound","No scene object has that ID."};
    objects_.erase(found);
    ++revision_;
    return {true,"Ok","Scene object removed."};
}

SceneResult EngineScene::SetTransform(EngineObjectId id,EngineTransform transform)
{
    EngineObject* object=FindMutableObject(id);
    if(!object) return {false,"ObjectNotFound","No scene object has that ID."};
    for(float value:transform.position)
        if(!std::isfinite(value)) return {false,"InvalidTransform","Position values must be finite."};
    for(float value:transform.scale)
        if(!std::isfinite(value)||std::abs(value)<1e-6f) return {false,"InvalidTransform","Scale values must be finite and nonzero."};
    float rotationLengthSquared=0.0f;
    for(float value:transform.rotation)
    {
        if(!std::isfinite(value)) return {false,"InvalidTransform","Rotation values must be finite."};
        rotationLengthSquared+=value*value;
    }
    if(rotationLengthSquared<1e-12f) return {false,"InvalidTransform","Rotation quaternion must have nonzero length."};
    const float inverseLength=1.0f/std::sqrt(rotationLengthSquared);
    for(float& value:transform.rotation) value*=inverseLength;
    object->transform=transform;
    ++revision_;
    return {true,"Ok","Scene object transform updated."};
}

SceneResult EngineScene::SetEnabled(EngineObjectId id,bool enabled)
{
    EngineObject* object=FindMutableObject(id);
    if(!object) return {false,"ObjectNotFound","No scene object has that ID."};
    if(object->enabled==enabled) return {true,"Ok","Scene object state is unchanged."};
    object->enabled=enabled;
    ++revision_;
    return {true,"Ok",enabled?"Scene object enabled.":"Scene object disabled."};
}

const EngineObject* EngineScene::FindObject(EngineObjectId id) const
{
    const auto found=std::find_if(objects_.begin(),objects_.end(),[id](const EngineObject& object){return object.id==id;});
    return found==objects_.end()?nullptr:&*found;
}

EngineObject* EngineScene::FindMutableObject(EngineObjectId id)
{
    const auto found=std::find_if(objects_.begin(),objects_.end(),[id](const EngineObject& object){return object.id==id;});
    return found==objects_.end()?nullptr:&*found;
}

void EngineScene::SetName(std::string name)
{
    if(name.empty()||name_==name) return;
    name_=std::move(name);
    ++revision_;
}

void EngineScene::Clear()
{
    objects_.clear();
    world_=VoxelWorld{};
    ++revision_;
}
}
