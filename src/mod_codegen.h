#pragma once

#include "block_workspace.h"

#include <string>
#include <vector>

namespace absenscraft
{
    struct ModFile
    {
        std::string path;        // relative to the mod project root, forward slashes
        std::string content;     // file bytes (text or binary)
        std::string sourceFile;  // if set, copy this existing file instead of writing `content`
    };

    struct ModCompileResult
    {
        std::vector<ModFile> files;
        std::vector<std::string> warnings;
        std::vector<std::string> errors;
        bool Succeeded() const { return errors.empty() && !files.empty(); }
    };

    // Compiles every `define.block` block into a NeoForge mod's registration code and assets:
    //   src/main/java/<package>/GeneratedBlocks.java and GeneratedMod.java (the @Mod entry point),
    //   blockstates, block and item models, item definitions, loot tables, 16x16 textures and en_us.json.
    // Cube blocks use cube_all; plant blocks are crossed, non-solid and non-occluding.
    //
    // define.dimension + define.biome blocks write the dimension, its dimension type, each biome (climate-placed with
    // multi_noise) and a noise-settings file whose surface rule lays each biome's top and filler blocks. The terrain
    // shape reuses vanilla overworld noise: pass the text of vanilla's worldgen/noise_settings/overworld.json as
    // `vanillaNoiseSettings` (it is read from the user's own game files, not bundled). It is only required when a
    // dimension has linked biomes.
    ModCompileResult CompileModContent(const BlockWorkspace& workspace, const std::string& modId, const std::string& javaPackage,
                                       const std::string& vanillaNoiseSettings = {});

    // A 16x16 RGBA PNG: a flat colour with a small deterministic grain, so blocks are distinguishable without art.
    std::string MakeGrainPng(uint32_t rgba, uint32_t seed);

    // Encodes raw RGBA scanlines (each row prefixed by a 0 filter byte) as a PNG using stored deflate blocks.
    std::string EncodeRgbaPng(int width, int height, const std::string& rawWithFilterBytes);

    // define.creature: an articulated voxel-bodied mob. The model's materials are named "<group>|<material>"; the `rig` field
    // ("name|parent|px,py,pz|groups|role; ...") hangs the groups from one another. Writes the entity, model, renderer, palette
    // atlas and voxel CSV for one creature, and returns what the shared registry needs in `record`.
    struct CreatureRecord
    {
        std::string id, name, className;
        double width = 0.6, height = 1.8;
        bool loot = false;                          // has a loot table (drops)
        bool egg = false;                           // has a spawn egg
        int eggPrimary = 0, eggSecondary = 0;       // 0xRRGGBB
        std::vector<std::string> provokeBlocks;     // breaking one of these blocks near it makes a neutral creature hostile to the breaker
        std::string onDeath;                        // another creature spawned where this one dies (a mount that drops its rider)
        std::string summonId;                       // a boss's adds: another creature it keeps spawning around itself
    };
    // `extras` is the creature's define.creature_extras block, or null: drops, sounds and a spawn egg.
    void CompileCreature(const ProcedureBlock& block, const std::string& modId, const std::string& javaPackage, ModCompileResult& result,
                         CreatureRecord& record, const ProcedureBlock* extras = nullptr);
    // define.spawner: a rule that releases a creature when a player breaks certain blocks (graves, deep stone...).
    struct SpawnerRecord
    {
        std::string creature;
        std::vector<std::string> blocks;      // namespaced block ids
        bool atBlock = false;                 // spawn where the block was (a grave) rather than in open space nearby (an ambush)
        int chance = 1, depth = 0, light = 15, cooldownTicks = 0, nearby = 4;
        std::string dimension;                // namespaced, empty = anywhere
    };
    void CompileSpawner(const ProcedureBlock& block, const std::string& modId, ModCompileResult& result, SpawnerRecord& record);
    // define.ritual: using an item on a block summons a creature (an Old Key on a grave mound calls the gravedigger).
    struct RitualRecord
    {
        std::string item, creature, message, replace;   // creature may be empty when the ritual only transforms the block
        std::vector<std::string> blocks;      // namespaced block ids
        bool consume = false;                 // spend one of the item
        int cooldownTicks = 0, nearby = 1;
    };
    void CompileRitual(const ProcedureBlock& block, const std::string& modId, ModCompileResult& result, RitualRecord& record);
    // define.gate: using a block carries the player between a realm and the overworld at the same coordinates (a waystone).
    struct GateRecord
    {
        std::string block, item, realm, messageIn, messageOut;
    };
    void CompileGate(const ProcedureBlock& block, const std::string& modId, ModCompileResult& result, GateRecord& record);
    // GeneratedGates.java: one RightClickBlock listener holding every gate.
    void EmitGates(const std::vector<GateRecord>& gates, const std::string& javaPackage, ModCompileResult& result);
    // GeneratedRituals.java: one RightClickBlock listener holding every ritual.
    void EmitRituals(const std::vector<RitualRecord>& rituals, const std::vector<CreatureRecord>& creatures, const std::string& javaPackage, ModCompileResult& result);
    // GeneratedSpawners.java: one BreakBlockEvent listener holding every rule.
    void EmitSpawners(const std::vector<SpawnerRecord>& spawners, const std::vector<CreatureRecord>& creatures, const std::string& javaPackage,
                      ModCompileResult& result);
    // GeneratedCreatures.java (entity types and attributes) and GeneratedCreaturesClient.java (layers and renderers).
    void EmitCreatureRegistry(const std::vector<CreatureRecord>& creatures, const std::string& modId, const std::string& javaPackage,
                              ModCompileResult& result);
}
