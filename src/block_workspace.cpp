#include "block_workspace.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace absenscraft
{
    static uint32_t BlockColor(uint8_t r, uint8_t g, uint8_t b)
    {
        return 0xff000000u | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(g) << 8) | r;
    }

    const ProcedureBlockDefinition* ProcedureDefinitions(size_t& count)
    {
        static const char* comparisonOps[] = {"<", ">", "==", "!=", "<=", ">="};
        static const char* booleanValues[] = {"true", "false"};
        static const char* timeValues[] = {"day", "noon", "sunset", "night"};
        static const char* blockShapes[] = {"cube", "plant", "stairs", "slab", "fence", "log"};
        static const char* blockSounds[] = {"stone", "wood", "gravel", "grass", "mud", "glass", "sand", "metal"};
        static const ProcedureBlockDefinition definitions[] = {
            {"event.player_join", "When a player joins", "when a player joins", "Events", ProcedureShape::Hat, BlockColor(201,162,39), false, true},
            {"event.server_start", "When the server starts", "when the server starts", "Events", ProcedureShape::Hat, BlockColor(201,162,39), false, true},
            {"variable.set", "Set a variable", "set %1 to %2", "Variables", ProcedureShape::Statement, BlockColor(47,161,152), true, true, nullptr, 2,
                {{ProcedureArgKind::FieldText,"variable",nullptr,nullptr,0,"Count"},{ProcedureArgKind::FieldNumber,"value",nullptr,nullptr,0,"0"}}},
            {"action.print", "Print text", "print %1", "Text", ProcedureShape::Statement, BlockColor(120,124,134), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"text",nullptr,nullptr,0,"Game Over"}}},
            {"action.send_message", "Send a message to the player", "send message %1", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"message",nullptr,nullptr,0,"Hello, player!"}}},
            {"action.give_item", "Give an item to the player", "give item %1", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"item",nullptr,nullptr,0,"minecraft:stone"}}},
            {"action.set_time", "Set the world time", "set world time %1", "World", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldDropdown,"time",nullptr,timeValues,4,"day"}}},
            {"action.set_weather", "Set the world weather", "set world weather %1", "World", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"weather",nullptr,nullptr,0,"clear"}}},
            {"action.set_block", "Set a block", "set block %1 %2 %3 to %4", "World", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 4,
                {{ProcedureArgKind::FieldNumber,"x",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"y",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"z",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldText,"block",nullptr,nullptr,0,"minecraft:stone"}}},
            {"action.fill", "Fill blocks", "fill %1 %2 %3 size %4 %5 %6 with %7", "World", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 7,
                {{ProcedureArgKind::FieldNumber,"x",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"y",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"z",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"sx",nullptr,nullptr,0,"1"},{ProcedureArgKind::FieldNumber,"sy",nullptr,nullptr,0,"1"},{ProcedureArgKind::FieldNumber,"sz",nullptr,nullptr,0,"1"},{ProcedureArgKind::FieldText,"block",nullptr,nullptr,0,"minecraft:stone"}}},
            {"action.move_player", "Move the player", "move player to %1 %2 %3 facing %4 %5", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 5,
                {{ProcedureArgKind::FieldNumber,"x",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"y",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"z",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"yaw",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"pitch",nullptr,nullptr,0,"0"}}},
            {"action.save_place", "Save the player's place", "save place %1", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"name",nullptr,nullptr,0,"Exit"}}},
            {"action.go_to_place", "Go to a saved place", "go to place %1", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"name",nullptr,nullptr,0,"Exit"}}},
            {"action.run_event", "Run an action", "run action %1", "Control", ProcedureShape::Statement, BlockColor(208,118,64), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"action",nullptr,nullptr,0,"build_overworld"}}},
            {"action.set_sanity", "Set the sanity rule", "sanity in realm %1 drain %2", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 2,
                {{ProcedureArgKind::FieldDropdown,"in_realm",nullptr,booleanValues,2,"false"},{ProcedureArgKind::FieldNumber,"drain",nullptr,nullptr,0,"0"}}},
            {"action.lose_sanity", "Lose sanity", "lose sanity %1", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldNumber,"amount",nullptr,nullptr,0,"1.5"}}},
            {"event.every_second", "Every second", "every second", "Events", ProcedureShape::Hat, BlockColor(201,162,39), false, true},
            {"variable.change", "Change a variable", "change %1 by %2", "Variables", ProcedureShape::Statement, BlockColor(47,161,152), true, true, nullptr, 2,
                {{ProcedureArgKind::FieldText,"variable",nullptr,nullptr,0,"Count"},{ProcedureArgKind::FieldNumber,"amount",nullptr,nullptr,0,"1"}}},
            {"variable.divide", "Set a variable to another divided by a number", "set %1 to %2 / %3", "Variables", ProcedureShape::Statement, BlockColor(47,161,152), true, true, nullptr, 3,
                {{ProcedureArgKind::FieldText,"variable",nullptr,nullptr,0,"Percent"},{ProcedureArgKind::FieldText,"source",nullptr,nullptr,0,"Count"},{ProcedureArgKind::FieldNumber,"divisor",nullptr,nullptr,0,"10"}}},
            {"action.effect", "Give a status effect", "give effect %1 for %2 s level %3", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 3,
                {{ProcedureArgKind::FieldText,"effect",nullptr,nullptr,0,"minecraft:slowness"},{ProcedureArgKind::FieldNumber,"seconds",nullptr,nullptr,0,"5"},{ProcedureArgKind::FieldNumber,"amplifier",nullptr,nullptr,0,"0"}}},
            {"condition.chance", "Random chance", "random chance of %1 percent", "Logic", ProcedureShape::Value, BlockColor(74,144,217), false, false, "Boolean", 1,
                {{ProcedureArgKind::FieldNumber,"percent",nullptr,nullptr,0,"10"}}},
            {"action.play_sound", "Play a sound to the player", "play sound %1 volume %2 pitch %3", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 3,
                {{ProcedureArgKind::FieldText,"sound",nullptr,nullptr,0,"minecraft:ambient.cave"},{ProcedureArgKind::FieldNumber,"volume",nullptr,nullptr,0,"1"},{ProcedureArgKind::FieldNumber,"pitch",nullptr,nullptr,0,"1"}}},
            {"action.particle", "Show particles around the player", "show %1 particles x%2 spread %3", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 3,
                {{ProcedureArgKind::FieldText,"particle",nullptr,nullptr,0,"minecraft:ash"},{ProcedureArgKind::FieldNumber,"count",nullptr,nullptr,0,"10"},{ProcedureArgKind::FieldNumber,"spread",nullptr,nullptr,0,"3"}}},
            {"action.summon_nearby", "Summon an entity near the player (anywhere with room)", "summon %1 %2 blocks away if there is room, unless one is within %3 blocks, in a group of %4", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 4,
                {{ProcedureArgKind::FieldText,"entity",nullptr,nullptr,0,"minecraft:zombie"},{ProcedureArgKind::FieldNumber,"distance",nullptr,nullptr,0,"12"},{ProcedureArgKind::FieldNumber,"clear",nullptr,nullptr,0,"64"},
                 {ProcedureArgKind::FieldNumber,"count",nullptr,nullptr,0,"1"}}},
            {"action.summon_behind", "Summon an entity behind the player", "summon %1 %2 blocks behind, unless one is within %3 blocks (outdoors only)", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 3,
                {{ProcedureArgKind::FieldText,"entity",nullptr,nullptr,0,"minecraft:zombie"},{ProcedureArgKind::FieldNumber,"distance",nullptr,nullptr,0,"14"},{ProcedureArgKind::FieldNumber,"clear",nullptr,nullptr,0,"40"}}},
            {"action.title", "Show a title on screen", "show title %1 with subtitle %2", "Text", ProcedureShape::Statement, BlockColor(120,124,134), true, true, nullptr, 2,
                {{ProcedureArgKind::FieldText,"title",nullptr,nullptr,0,"Title"},{ProcedureArgKind::FieldText,"subtitle",nullptr,nullptr,0,""}}},
            {"action.show_variable", "Show a variable above the hotbar", "show %1 as %2", "Text", ProcedureShape::Statement, BlockColor(120,124,134), true, true, nullptr, 2,
                {{ProcedureArgKind::FieldText,"variable",nullptr,nullptr,0,"Count"},{ProcedureArgKind::FieldText,"label",nullptr,nullptr,0,"Count"}}},
            {"condition.in_dimension", "Player is (not) in a dimension", "dimension %1 negate %2", "Logic", ProcedureShape::Value, BlockColor(74,144,217), false, false, "Boolean", 2,
                {{ProcedureArgKind::FieldText,"dimension",nullptr,nullptr,0,"minecraft:overworld"},{ProcedureArgKind::FieldDropdown,"negate",nullptr,booleanValues,2,"false"}}},
            {"condition.light_at_most", "Light level is at most", "light level at most %1", "Logic", ProcedureShape::Value, BlockColor(74,144,217), false, false, "Boolean", 1,
                {{ProcedureArgKind::FieldNumber,"level",nullptr,nullptr,0,"4"}}},
            {"condition.light_at_least", "Light level is at least", "light level at least %1", "Logic", ProcedureShape::Value, BlockColor(74,144,217), false, false, "Boolean", 1,
                {{ProcedureArgKind::FieldNumber,"level",nullptr,nullptr,0,"12"}}},
            {"define.block", "Define a block", "define block %1 named %2 shape %3 sound %4 strength %5 resist %6 light %7 color %8 texture %9 base %10 end texture %11", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 11,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_block"},{ProcedureArgKind::FieldText,"name",nullptr,nullptr,0,"New Block"},
                 {ProcedureArgKind::FieldDropdown,"shape",nullptr,blockShapes,6,"cube"},{ProcedureArgKind::FieldDropdown,"sound",nullptr,blockSounds,8,"stone"},
                 {ProcedureArgKind::FieldNumber,"strength",nullptr,nullptr,0,"2"},{ProcedureArgKind::FieldNumber,"resistance",nullptr,nullptr,0,"6"},
                 {ProcedureArgKind::FieldNumber,"light",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldText,"color",nullptr,nullptr,0,"808080"},
                 {ProcedureArgKind::FieldText,"texture",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"base",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"texture_top",nullptr,nullptr,0,""}}},
            {"define.dimension", "Define a dimension", "define dimension %1 sky %2 fog %3 cloud %4 ambient %5 fog from %6 to %7 water %8 clock %9 timelines %10", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 10,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_realm"},{ProcedureArgKind::FieldText,"sky_color",nullptr,nullptr,0,"9ca6ae"},
                 {ProcedureArgKind::FieldText,"fog_color",nullptr,nullptr,0,"b8c0c6"},{ProcedureArgKind::FieldText,"cloud_color",nullptr,nullptr,0,"ccc8d0d4"},
                 {ProcedureArgKind::FieldText,"ambient_color",nullptr,nullptr,0,"1c1f22"},{ProcedureArgKind::FieldNumber,"fog_start",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldNumber,"fog_end",nullptr,nullptr,0,"100"},{ProcedureArgKind::FieldText,"water_color",nullptr,nullptr,0,"3a4a3e"},{ProcedureArgKind::FieldText,"clock",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"timelines",nullptr,nullptr,0,""}}},
            {"action.enter_dimension", "Move the player to a dimension", "go to dimension %1 at %2 %3 %4", "Player", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 4,
                {{ProcedureArgKind::FieldText,"dimension",nullptr,nullptr,0,"minecraft:overworld"},{ProcedureArgKind::FieldNumber,"x",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldNumber,"y",nullptr,nullptr,0,"100"},{ProcedureArgKind::FieldNumber,"z",nullptr,nullptr,0,"0"}}},
            {"define.timeline", "Define a day-cycle timeline", "define timeline %1 on clock %2 repeating every %3 ticks markers %4 tracks %5", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 5,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_timeline"},{ProcedureArgKind::FieldText,"clock",nullptr,nullptr,0,"new_realm"},
                 {ProcedureArgKind::FieldNumber,"period",nullptr,nullptr,0,"24000"},{ProcedureArgKind::FieldText,"markers",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"tracks",nullptr,nullptr,0,""}}},
            {"define.creature", "Define a voxel creature", "define creature %1 named %2 model %3 rig %4 health %5 speed %6 damage %7 size %8 behavior %9 detail model %10 parts %11 skin %12", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 12,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_creature"},{ProcedureArgKind::FieldText,"name",nullptr,nullptr,0,"New Creature"},
                 {ProcedureArgKind::FieldText,"model",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"rig",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldNumber,"health",nullptr,nullptr,0,"20"},{ProcedureArgKind::FieldNumber,"speed",nullptr,nullptr,0,"0.25"},
                 {ProcedureArgKind::FieldNumber,"damage",nullptr,nullptr,0,"3"},{ProcedureArgKind::FieldText,"size",nullptr,nullptr,0,"0.6x1.8"},
                 {ProcedureArgKind::FieldText,"behavior",nullptr,nullptr,0,"chase"},
                 {ProcedureArgKind::FieldText,"detail_model",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"parts",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"skin",nullptr,nullptr,0,""}}},
            {"define.creature_extras", "Define a creature's drops, sounds and spawn egg", "define extras of creature %1 drops %2 ambient %3 hurt %4 death %5 step %6 voice pitch %7 egg colours %8 retreats from light %9 hover %10 touch score %11 touch effect %12 particle trail %13 on death spawn %14 digs graves %15 angered by breaking %16 trigger radius %17 sets the target on fire for %18 s boss bar colour %19 enraged below health percent %20 summons adds (creature:count:seconds) %21 slams (radius:damage:seconds) %22", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 22,
                {{ProcedureArgKind::FieldText,"creature",nullptr,nullptr,0,"new_creature"},{ProcedureArgKind::FieldText,"drops",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"ambient",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"hurt",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"death",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"step",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldNumber,"pitch",nullptr,nullptr,0,"1"},{ProcedureArgKind::FieldText,"egg",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldNumber,"avoid_light",nullptr,nullptr,0,"16"},{ProcedureArgKind::FieldNumber,"hover",nullptr,nullptr,0,"0.6"},
                 {ProcedureArgKind::FieldText,"touch_score",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"touch_effect",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"trail",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"on_death",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"dig",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"provoke_blocks",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldNumber,"trigger_radius",nullptr,nullptr,0,"8"},{ProcedureArgKind::FieldNumber,"ignite",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldText,"boss",nullptr,nullptr,0,""},{ProcedureArgKind::FieldNumber,"phase2",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldText,"summon",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"slam",nullptr,nullptr,0,""}}},
            {"define.gate", "Define a gate between worlds", "define gate: using %1 (holding %2, or empty) crosses to the realm %3; says %4 going in, %5 coming out", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 5,
                {{ProcedureArgKind::FieldText,"block",nullptr,nullptr,0,"gate_stone"},{ProcedureArgKind::FieldText,"item",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"realm",nullptr,nullptr,0,"new_realm"},{ProcedureArgKind::FieldText,"message_in",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"message_out",nullptr,nullptr,0,""}}},
            {"define.ritual", "Define a ritual that summons", "define ritual: use %1 on %2 to summon %3, spend it %4 (0 or 1), cooldown %5 s, at most %6 nearby, message %7, turning the block into %8 (optional)", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 8,
                {{ProcedureArgKind::FieldText,"item",nullptr,nullptr,0,"minecraft:stick"},{ProcedureArgKind::FieldText,"blocks",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"creature",nullptr,nullptr,0,"new_creature"},{ProcedureArgKind::FieldNumber,"consume",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldNumber,"cooldown",nullptr,nullptr,0,"300"},{ProcedureArgKind::FieldNumber,"nearby",nullptr,nullptr,0,"1"},
                 {ProcedureArgKind::FieldText,"message",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"replace",nullptr,nullptr,0,""}}},
            {"define.spawner", "Define a break-triggered spawn", "define spawner of %1 when breaking %2 placed %3 chance 1 in %4 deeper than %5 light at most %6 in %7 cooldown %8 s nearby limit %9", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 9,
                {{ProcedureArgKind::FieldText,"creature",nullptr,nullptr,0,"new_creature"},{ProcedureArgKind::FieldText,"blocks",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"place",nullptr,nullptr,0,"near"},{ProcedureArgKind::FieldNumber,"chance",nullptr,nullptr,0,"1"},
                 {ProcedureArgKind::FieldNumber,"depth",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"light",nullptr,nullptr,0,"15"},
                 {ProcedureArgKind::FieldText,"dimension",nullptr,nullptr,0,""},{ProcedureArgKind::FieldNumber,"cooldown",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldNumber,"nearby",nullptr,nullptr,0,"4"}}},
            {"define.item", "Define a simple item", "define item %1 named %2 colour %3 texture %4 tooltip lines %5", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 5,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_item"},{ProcedureArgKind::FieldText,"name",nullptr,nullptr,0,"New Item"},
                 {ProcedureArgKind::FieldText,"color",nullptr,nullptr,0,"b0b0b0"},{ProcedureArgKind::FieldText,"texture",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"lore",nullptr,nullptr,0,""}}},
            {"define.biome", "Define a biome inside a dimension", "define biome %1 in dimension %2 fog %3 water %4 top %5 under %6 continent %7 to %8 erosion %9 to %10 features %11 road %12 road width %13", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 13,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_biome"},{ProcedureArgKind::FieldText,"dimension",nullptr,nullptr,0,"new_realm"},
                 {ProcedureArgKind::FieldText,"fog_color",nullptr,nullptr,0,"b8c0c6"},{ProcedureArgKind::FieldText,"water_color",nullptr,nullptr,0,"3a4a3e"},
                 {ProcedureArgKind::FieldText,"top_block",nullptr,nullptr,0,"minecraft:grass_block"},{ProcedureArgKind::FieldText,"filler_block",nullptr,nullptr,0,"minecraft:dirt"},
                 {ProcedureArgKind::FieldNumber,"continent_min",nullptr,nullptr,0,"-1.2"},{ProcedureArgKind::FieldNumber,"continent_max",nullptr,nullptr,0,"1.2"},
                 {ProcedureArgKind::FieldNumber,"erosion_min",nullptr,nullptr,0,"-1"},{ProcedureArgKind::FieldNumber,"erosion_max",nullptr,nullptr,0,"1"},
                 {ProcedureArgKind::FieldText,"features",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"road",nullptr,nullptr,0,""},{ProcedureArgKind::FieldNumber,"road_width",nullptr,nullptr,0,"0.045"}}},
            {"define.lake", "Define a pool of water or other fluid", "define lake %1 of %2 rimmed with %3 one in %4 chunks", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 4,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_lake"},{ProcedureArgKind::FieldText,"fluid",nullptr,nullptr,0,"minecraft:water"},
                 {ProcedureArgKind::FieldText,"barrier",nullptr,nullptr,0,"minecraft:stone"},{ProcedureArgKind::FieldNumber,"rarity",nullptr,nullptr,0,"8"}}},
            {"define.patch", "Define a plant patch", "define patch %1 of %2 per chunk %3 rarity 1 in %4 spread %5 on %6", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 6,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_patch"},{ProcedureArgKind::FieldText,"block",nullptr,nullptr,0,"minecraft:short_grass"},
                 {ProcedureArgKind::FieldNumber,"count",nullptr,nullptr,0,"16"},{ProcedureArgKind::FieldNumber,"rarity",nullptr,nullptr,0,"1"},
                 {ProcedureArgKind::FieldNumber,"spread",nullptr,nullptr,0,"5"},{ProcedureArgKind::FieldText,"ground",nullptr,nullptr,0,"minecraft:grass_block"}}},
            {"define.structure", "Define a structure from a voxel model", "define structure %1 from model %2 palette %3 in biomes %4 every %5 apart %6 min sink %7 terrain %8 set %9 weight %10 avoid %11 heightmap %12", "Definitions", ProcedureShape::Hat, BlockColor(150,96,176), false, false, nullptr, 12,
                {{ProcedureArgKind::FieldText,"id",nullptr,nullptr,0,"new_structure"},{ProcedureArgKind::FieldText,"model",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldText,"palette",nullptr,nullptr,0,"Stone=minecraft:stone"},{ProcedureArgKind::FieldText,"biomes",nullptr,nullptr,0,""},
                 {ProcedureArgKind::FieldNumber,"spacing",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldNumber,"separation",nullptr,nullptr,0,"0"},
                 {ProcedureArgKind::FieldNumber,"sink",nullptr,nullptr,0,"0"},{ProcedureArgKind::FieldText,"adapt",nullptr,nullptr,0,"beard_thin"},{ProcedureArgKind::FieldText,"set",nullptr,nullptr,0,""},{ProcedureArgKind::FieldNumber,"weight",nullptr,nullptr,0,"1"},{ProcedureArgKind::FieldText,"avoid",nullptr,nullptr,0,""},{ProcedureArgKind::FieldText,"heightmap",nullptr,nullptr,0,"WORLD_SURFACE_WG"}}},
            {"action.place_structure", "Place a structure", "place structure %1 at %2 %3 %4", "World", ProcedureShape::Statement, BlockColor(61,126,191), true, true, nullptr, 4,
                {{ProcedureArgKind::FieldText,"structure",nullptr,nullptr,0,"new_structure"},{ProcedureArgKind::FieldText,"x",nullptr,nullptr,0,"~"},
                 {ProcedureArgKind::FieldText,"y",nullptr,nullptr,0,"~"},{ProcedureArgKind::FieldText,"z",nullptr,nullptr,0,"~"}}},
            {"event.action", "When an action runs", "when action %1", "Events", ProcedureShape::Hat, BlockColor(201,162,39), false, true, nullptr, 1,
                {{ProcedureArgKind::FieldText,"action",nullptr,nullptr,0,"use_sigil"}}},
            {"control.wait", "Wait for ticks", "wait %1 ticks", "Control", ProcedureShape::Statement, BlockColor(208,118,64), true, true, nullptr, 1,
                {{ProcedureArgKind::FieldNumber,"ticks",nullptr,nullptr,0,"20"}}},
            {"control.repeat", "Repeat actions", "repeat %1 times %2", "Control", ProcedureShape::CWrap, BlockColor(208,118,64), true, true, nullptr, 2,
                {{ProcedureArgKind::FieldNumber,"times",nullptr,nullptr,0,"10"},{ProcedureArgKind::InputStatement,"DO"}}},
            {"logic.if", "If a condition is true", "if %1 %2", "Logic", ProcedureShape::CWrap, BlockColor(74,144,217), true, true, nullptr, 2,
                {{ProcedureArgKind::InputValue,"COND","Boolean"},{ProcedureArgKind::InputStatement,"DO"}}},
            {"math.compare", "Compare two values", "%1 %2 %3", "Logic", ProcedureShape::Value, BlockColor(74,144,217), false, false, "Boolean", 3,
                {{ProcedureArgKind::InputValue,"A","Number"},{ProcedureArgKind::FieldDropdown,"operator",nullptr,comparisonOps,6,">"},{ProcedureArgKind::InputValue,"B","Number"}}},
            {"math.number", "Number", "%1", "Values", ProcedureShape::Value, BlockColor(86,163,108), false, false, "Number", 1,
                {{ProcedureArgKind::FieldNumber,"number",nullptr,nullptr,0,"0"}}},
            {"logic.boolean", "Boolean", "%1", "Values", ProcedureShape::Value, BlockColor(86,163,108), false, false, "Boolean", 1,
                {{ProcedureArgKind::FieldDropdown,"value",nullptr,booleanValues,2,"true"}}},
            {"variable.get", "Variable value", "%1", "Variables", ProcedureShape::Value, BlockColor(47,161,152), false, false, "Any", 1,
                {{ProcedureArgKind::FieldText,"variable",nullptr,nullptr,0,"Count"}}},
        };
        count = sizeof(definitions) / sizeof(definitions[0]);
        return definitions;
    }

    const ProcedureBlockDefinition* FindProcedureDefinition(const std::string& type)
    {
        size_t count = 0;
        const auto* definitions = ProcedureDefinitions(count);
        for (size_t i = 0; i < count; ++i) if (type == definitions[i].type) return &definitions[i];
        return nullptr;
    }

    BlockWorkspace::BlockWorkspace()
    {
        Add("logic.if", "if Count > 256");
        const std::string condition = blocks_[0].id;
        Add("variable.set", "Set a variable", static_cast<size_t>(-1), condition, "DO");
        Add("action.print", "Print text", static_cast<size_t>(-1), condition, "DO");
        Add("math.compare", "Compare two values");
        const std::string compare = blocks_.back().id;
        Add("variable.get", "Variable value");
        const std::string variable = blocks_.back().id;
        Add("math.number", "Number");
        const std::string number = blocks_.back().id;
        ConnectInput(condition, "COND", compare);
        ConnectInput(compare, "A", variable);
        ConnectInput(compare, "B", number);
        blocks_[1].fields["variable"] = "Count";
        blocks_[1].fields["value"] = 0;
        blocks_[2].fields["text"] = "Game Over";
        blocks_[4].fields["variable"] = "Count";
        blocks_[5].fields["number"] = 256;
    }

    void BlockWorkspace::Add(const std::string& type, const std::string& label, size_t position, std::string parentId, std::string input)
    {
        if (type.empty() || label.empty()) throw std::runtime_error("Block type and label are required.");
        ProcedureBlock block;
        block.id = "block-" + std::to_string(nextId_++); block.type = type; block.label = label;
        block.x = 32.0f + static_cast<float>(blocks_.size() % 4) * 220.0f;
        block.y = 32.0f + static_cast<float>(blocks_.size() / 4) * 90.0f;
        if (const auto* definition = FindProcedureDefinition(type))
            for (int arg = 0; arg < definition->argumentCount; ++arg) {
                const auto& field = definition->arguments[arg];
                if (!field.name || !field.defaultValue) continue;
                if (field.kind == ProcedureArgKind::FieldNumber) {
                    try { block.fields[field.name] = std::stod(field.defaultValue); }
                    catch (...) { block.fields[field.name] = field.defaultValue; }
                } else if (field.kind == ProcedureArgKind::FieldText || field.kind == ProcedureArgKind::FieldDropdown)
                    block.fields[field.name] = field.defaultValue;
            }
        std::string attachAfter;
        if (!parentId.empty() && !input.empty())
        {
            auto parent = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& candidate) { return candidate.id == parentId; });
            if (parent != blocks_.end())
            {
                const auto existing = parent->inputs.find(input);
                if (existing != parent->inputs.end())
                {
                    attachAfter = existing->second;
                    for (size_t guard = 0; guard < blocks_.size(); ++guard)
                    {
                        auto tail = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& candidate) { return candidate.id == attachAfter; });
                        if (tail == blocks_.end() || tail->nextId.empty()) break;
                        attachAfter = tail->nextId;
                    }
                }
            }
        }
        if (position > blocks_.size()) position = blocks_.size();
        blocks_.insert(blocks_.begin() + static_cast<std::ptrdiff_t>(position), std::move(block));
        if (!attachAfter.empty()) ConnectNext(attachAfter, blocks_[position].id);
        else if (!parentId.empty() && !input.empty()) ConnectInput(parentId, input, blocks_[position].id);
        ++revision_;
    }

    bool BlockWorkspace::Remove(const std::string& id)
    {
        for (auto it = blocks_.begin(); it != blocks_.end(); ++it)
            if (it->id == id)
            {
                for (auto& block : blocks_)
                {
                    if (block.nextId == id) block.nextId = it->nextId;
                    for (auto input = block.inputs.begin(); input != block.inputs.end();)
                        if (input->second == id) input = block.inputs.erase(input); else ++input;
                }
                blocks_.erase(it); ++revision_; return true;
            }
        return false;
    }

    JsonValue BlockWorkspace::CopySubtree(const std::string& id) const
    {
        std::unordered_set<std::string> included;
        std::vector<std::string> pending{id};
        while(!pending.empty()) {
            std::string current=std::move(pending.back());pending.pop_back();
            if(current.empty()||!included.insert(current).second)continue;
            const auto block=std::find_if(blocks_.begin(),blocks_.end(),[&](const auto& item){return item.id==current;});
            if(block==blocks_.end())continue;
            if(!block->nextId.empty())pending.push_back(block->nextId);
            for(const auto& input:block->inputs)if(!input.second.empty())pending.push_back(input.second);
        }
        if(!included.count(id))return JsonValue::Object{};
        JsonValue::Array copied;
        for(const auto& block:blocks_)if(included.count(block.id)) {
            JsonValue::Object inputs;for(const auto& input:block.inputs)if(included.count(input.second))inputs[input.first]=input.second;
            copied.emplace_back(JsonValue::Object{{"id",block.id},{"type",block.type},{"label",block.label},{"fields",block.fields},
                {"next",!block.nextId.empty()&&included.count(block.nextId)?JsonValue(block.nextId):JsonValue(nullptr)},
                {"inputs",std::move(inputs)},{"x",block.x},{"y",block.y}});
        }
        return JsonValue::Object{{"format","absenscraft-procedure-subtree"},{"root",id},{"blocks",std::move(copied)}};
    }

    std::string BlockWorkspace::PasteSubtree(const JsonValue& clipboard,float x,float y)
    {
        if(!clipboard.AsObject()||!clipboard.Find("format")||clipboard.Find("format")->StringOr()!="absenscraft-procedure-subtree")return {};
        const JsonValue* items=clipboard.Find("blocks");const std::string root=clipboard.Find("root")?clipboard.Find("root")->StringOr():std::string{};
        if(!items||!items->AsArray()||items->AsArray()->empty()||blocks_.size()+items->AsArray()->size()>10000)return {};
        if(items->AsArray()->size()>10000)return {};
        const auto& source=*items->AsArray();
        float baseX=source.front().Find("x")?static_cast<float>(source.front().Find("x")->NumberOr()):0.0f;
        float baseY=source.front().Find("y")?static_cast<float>(source.front().Find("y")->NumberOr()):0.0f;
        for(const auto& item:source)if(item.Find("id")&&item.Find("id")->StringOr()==root){baseX=static_cast<float>(item.Find("x")?item.Find("x")->NumberOr():0.0);baseY=static_cast<float>(item.Find("y")?item.Find("y")->NumberOr():0.0);break;}
        std::unordered_map<std::string,std::string> remap;
        for(const auto& item:source) {
            const std::string oldId=item.Find("id")?item.Find("id")->StringOr():std::string{};
            const std::string type=item.Find("type")?item.Find("type")->StringOr():std::string{};
            const std::string label=item.Find("label")?item.Find("label")->StringOr():std::string{};
            if(oldId.empty()||type.empty()||label.empty())return {};
            ProcedureBlock block;block.id="block-"+std::to_string(nextId_++);block.type=type;block.label=label;
            if(const auto* fields=item.Find("fields");fields&&fields->AsObject())block.fields=*fields->AsObject();
            block.x=x+(static_cast<float>(item.Find("x")?item.Find("x")->NumberOr():baseX)-baseX);block.y=y+(static_cast<float>(item.Find("y")?item.Find("y")->NumberOr():baseY)-baseY);
            remap[oldId]=block.id;blocks_.push_back(std::move(block));
        }
        for(size_t i=0;i<source.size();++i) {
            const auto& item=source[i];auto& block=blocks_[blocks_.size()-source.size()+i];
            if(const JsonValue* next=item.Find("next")){const auto it=remap.find(next->StringOr());if(it!=remap.end())block.nextId=it->second;}
            if(const JsonValue* inputs=item.Find("inputs");inputs&&inputs->AsObject())for(const auto& input:*inputs->AsObject()){const auto it=remap.find(input.second.StringOr());if(it!=remap.end())block.inputs[input.first]=it->second;}
        }
        ++revision_;const auto result=remap.find(root);return result==remap.end()?std::string{}:result->second;
    }

    bool BlockWorkspace::RemoveSubtree(const std::string& id)
    {
        const JsonValue copied=CopySubtree(id);const JsonValue* items=copied.Find("blocks");
        if(!items||!items->AsArray()||items->AsArray()->empty())return false;
        std::unordered_set<std::string> removed;
        for(const auto& item:*items->AsArray())if(const JsonValue* value=item.Find("id"))removed.insert(value->StringOr());
        for(auto& parent:blocks_) {
            if(removed.count(parent.id))continue;
            if(removed.count(parent.nextId))parent.nextId.clear();
            for(auto input=parent.inputs.begin();input!=parent.inputs.end();)if(removed.count(input->second))input=parent.inputs.erase(input);else ++input;
        }
        blocks_.erase(std::remove_if(blocks_.begin(),blocks_.end(),[&](const auto& block){return removed.count(block.id)!=0;}),blocks_.end());
        ++revision_;return true;
    }

    bool BlockWorkspace::Detach(const std::string& id, float x, float y)
    {
        auto block = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& candidate) { return candidate.id == id; });
        if (block == blocks_.end()) return false;
        bool detached = false;
        for (auto& parent : blocks_)
        {
            if (parent.nextId == id) { parent.nextId.clear(); detached = true; }
            for (auto input = parent.inputs.begin(); input != parent.inputs.end();)
                if (input->second == id) { input = parent.inputs.erase(input); detached = true; }
                else ++input;
        }
        block->x = x; block->y = y;
        if (detached) ++revision_;
        return true;
    }

    bool BlockWorkspace::ConnectNext(const std::string& sourceId, const std::string& targetId)
    {
        auto source = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& block) { return block.id == sourceId; });
        auto target = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& block) { return block.id == targetId; });
        if (source == blocks_.end() || target == blocks_.end() || source == target) return false;
        const auto* sourceDef = FindProcedureDefinition(source->type);
        const auto* targetDef = FindProcedureDefinition(target->type);
        if ((sourceDef && !sourceDef->next) || (targetDef && !targetDef->previous)) return false;
        if (!source->nextId.empty() && source->nextId != targetId) return false;
        std::unordered_set<std::string> visited;
        std::vector<std::string> pending{targetId};
        while (!pending.empty()) {
            const std::string id = std::move(pending.back()); pending.pop_back();
            if (id == sourceId) return false;
            if (!visited.insert(id).second) continue;
            const auto node = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& block) { return block.id == id; });
            if (node == blocks_.end()) continue;
            if (!node->nextId.empty()) pending.push_back(node->nextId);
            for (const auto& input : node->inputs) if (!input.second.empty()) pending.push_back(input.second);
        }
        for (const auto& block : blocks_) {
            if (block.id != sourceId && block.nextId == targetId) return false;
            for (const auto& input : block.inputs) if (input.second == targetId) return false;
        }
        source->nextId = targetId; ++revision_; return true;
    }

    bool BlockWorkspace::ConnectInput(const std::string& parentId, const std::string& input, const std::string& childId)
    {
        auto parent = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& block) { return block.id == parentId; });
        auto child = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& block) { return block.id == childId; });
        if (parent == blocks_.end() || child == blocks_.end() || parent == child || input.empty()) return false;
        const ProcedureArgDefinition* inputDef = nullptr;
        if (const auto* parentDef = FindProcedureDefinition(parent->type)) {
            for (int i = 0; i < parentDef->argumentCount; ++i)
                if (parentDef->arguments[i].name && input == parentDef->arguments[i].name) { inputDef = &parentDef->arguments[i]; break; }
            if (!inputDef || (inputDef->kind != ProcedureArgKind::InputValue && inputDef->kind != ProcedureArgKind::InputStatement)) return false;
        }
        const auto existing = parent->inputs.find(input);
        if (existing != parent->inputs.end() && !existing->second.empty() && existing->second != childId) return false;
        const auto* childDef = FindProcedureDefinition(child->type);
        if (inputDef) {
            if (inputDef->kind == ProcedureArgKind::InputStatement && childDef && (!childDef->previous || childDef->output)) return false;
            if (inputDef->kind == ProcedureArgKind::InputValue && childDef && (!childDef->output || (inputDef->check && std::string(childDef->output) != "Any" && std::string(childDef->output) != inputDef->check))) return false;
        }
        std::unordered_set<std::string> visited;
        std::vector<std::string> pending{childId};
        while (!pending.empty()) {
            const std::string id = std::move(pending.back()); pending.pop_back();
            if (id == parentId) return false;
            if (!visited.insert(id).second) continue;
            const auto node = std::find_if(blocks_.begin(), blocks_.end(), [&](const auto& block) { return block.id == id; });
            if (node == blocks_.end()) continue;
            if (!node->nextId.empty()) pending.push_back(node->nextId);
            for (const auto& nested : node->inputs) if (!nested.second.empty()) pending.push_back(nested.second);
        }
        for (const auto& block : blocks_) {
            if (block.nextId == childId) return false;
            for (const auto& nested : block.inputs)
                if (nested.second == childId && !(block.id == parentId && nested.first == input)) return false;
        }
        parent->inputs[input] = childId; ++revision_; return true;
    }

    JsonValue BlockWorkspace::ToJson() const
    {
        JsonValue::Array blocks;
        for (const auto& block : blocks_)
        {
            JsonValue::Object inputs;
            for (const auto& input : block.inputs) inputs[input.first] = input.second;
            blocks.emplace_back(JsonValue::Object{{"id", block.id}, {"type", block.type}, {"label", block.label}, {"fields", block.fields},
                {"next", block.nextId.empty() ? JsonValue(nullptr) : JsonValue(block.nextId)}, {"inputs", std::move(inputs)}, {"x", block.x}, {"y", block.y}});
        }
        return JsonValue::Object{{"format", "absenscraft-procedure"}, {"version", 3}, {"view", JsonValue::Object{{"panX", panX_}, {"panY", panY_}, {"zoom", zoom_}}}, {"blocks", std::move(blocks)}};
    }

    BlockWorkspace BlockWorkspace::FromJson(const JsonValue& json)
    {
        if (json.Find("format") == nullptr || json.Find("format")->StringOr() != "absenscraft-procedure")
            throw std::runtime_error("This is not an AbsensCraft procedure workspace.");
        if (!json.Find("version") || (json.Find("version")->NumberOr() != 1 && json.Find("version")->NumberOr() != 2 && json.Find("version")->NumberOr() != 3))
            throw std::runtime_error("Unsupported procedure workspace version.");
        const int version = static_cast<int>(json.Find("version")->NumberOr());
        BlockWorkspace result;
        result.blocks_.clear();
        result.nextId_ = 1;
        if (version >= 3) {
            const JsonValue* view = json.Find("view");
            if (view && !view->AsObject()) throw std::runtime_error("Workspace view must be a JSON object.");
            if (view) {
                result.panX_ = static_cast<float>(view->Find("panX") ? view->Find("panX")->NumberOr() : 0.0);
                result.panY_ = static_cast<float>(view->Find("panY") ? view->Find("panY")->NumberOr() : 0.0);
                result.zoom_ = std::clamp(static_cast<float>(view->Find("zoom") ? view->Find("zoom")->NumberOr(1.0) : 1.0f), 0.4f, 2.5f);
            }
        }
        const JsonValue* list = json.Find("blocks");
        if (!list || !list->AsArray() || list->AsArray()->size() > 10000)
            throw std::runtime_error("Workspace blocks must be an array with at most 10,000 blocks.");
        for (const auto& item : *list->AsArray())
        {
            const std::string id = item.Find("id") ? item.Find("id")->StringOr() : std::string{};
            const std::string type = item.Find("type") ? item.Find("type")->StringOr() : std::string{};
            const std::string label = item.Find("label") ? item.Find("label")->StringOr() : std::string{};
            if (id.empty() || type.empty() || label.empty()) throw std::runtime_error("Every block needs a non-empty id, type, and label.");
            JsonValue::Object fields;
            if (const JsonValue* value = item.Find("fields"))
            {
                const auto* object = value->AsObject();
                if (!object) throw std::runtime_error("Block fields must be a JSON object.");
                fields = *object;
            }
            ProcedureBlock block;
            block.id = id; block.type = type; block.label = label; block.fields = std::move(fields);
            if (version >= 2)
            {
                if (const JsonValue* next = item.Find("next")) block.nextId = next->StringOr();
                if (const JsonValue* inputs = item.Find("inputs"))
                {
                    if (!inputs->AsObject()) throw std::runtime_error("Block inputs must be a JSON object.");
                    for (const auto& input : *inputs->AsObject()) block.inputs[input.first] = input.second.StringOr();
                }
                block.x = static_cast<float>(item.Find("x") ? item.Find("x")->NumberOr() : 32.0);
                block.y = static_cast<float>(item.Find("y") ? item.Find("y")->NumberOr() : 32.0);
            }
            result.blocks_.push_back(std::move(block));
            if (id.rfind("block-", 0) == 0)
            {
                try { result.nextId_ = std::max(result.nextId_, std::stoull(id.substr(6)) + 1); } catch (...) {}
            }
        }
        if (version == 1)
            for (size_t i = 0; i + 1 < result.blocks_.size(); ++i) result.blocks_[i].nextId = result.blocks_[i + 1].id;
        return result;
    }

    void BlockWorkspace::Save(const std::filesystem::path& path) const
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("Could not open procedure workspace for writing.");
        output << WriteJson(ToJson(), true) << '\n';
        if (!output) throw std::runtime_error("Could not write procedure workspace.");
    }

    BlockWorkspace BlockWorkspace::Load(const std::filesystem::path& path)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("Could not open procedure workspace.");
        std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (contents.size() > 8 * 1024 * 1024) throw std::runtime_error("Procedure workspace exceeds the 8 MiB limit.");
        return FromJson(ParseJson(contents));
    }
}
