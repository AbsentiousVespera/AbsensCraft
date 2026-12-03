// define.creature: an articulated, voxel-bodied mob. The voxel model supplies the anatomy, the rig field says how its groups
// hang from one another, and this file writes the NeoForge entity, model, renderer, palette atlas and voxel data.
#include "mod_codegen.h"

#include "voxel_model.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace absenscraft
{
namespace
{
std::string FieldText(const ProcedureBlock& block, const char* name, const std::string& fallback = {})
{
    const auto it = block.fields.find(name);
    if (it == block.fields.end()) return fallback;
    if (const auto* value = std::get_if<std::string>(&it->second.value)) return *value;
    if (const auto* value = std::get_if<double>(&it->second.value))
    {
        std::ostringstream text;
        text.precision(15);
        text << *value;
        return text.str();
    }
    return fallback;
}

bool IsId(const std::string& id)
{
    if (id.empty() || id.size() > 48 || !std::islower(static_cast<unsigned char>(id.front()))) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::islower(c) || std::isdigit(c) || c == '_'; });
}

bool ReadNumber(const std::string& raw, double& value, double low, double high)
{
    char* end = nullptr;
    value = std::strtod(raw.c_str(), &end);
    return end && *end == '\0' && !raw.empty() && value >= low && value <= high;
}

std::string Trim(const std::string& value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

std::vector<std::string> Split(const std::string& text, char separator)
{
    std::vector<std::string> parts;
    std::string current;
    std::stringstream stream(text);
    while (std::getline(stream, current, separator)) parts.push_back(Trim(current));
    return parts;
}

std::string Pascal(const std::string& id)
{
    std::string result;
    bool upper = true;
    for (char c : id)
    {
        if (c == '_') { upper = true; continue; }
        result.push_back(upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
        upper = false;
    }
    return result;
}

std::string Num(double value)
{
    std::ostringstream text;
    text << value;
    std::string result = text.str();
    if (result.find('.') == std::string::npos && result.find('e') == std::string::npos) result += ".0";
    return result + "F";
}

std::string Fill(std::string text, const std::map<std::string, std::string>& values)
{
    for (const auto& [key, value] : values)
    {
        const std::string token = "@" + key + "@";
        for (size_t at = text.find(token); at != std::string::npos; at = text.find(token, at + value.size())) text.replace(at, token.size(), value);
    }
    return text;
}

struct RigPart
{
    std::string name, parent, role;
    double px = 0, py = 0, pz = 0;
    std::vector<std::string> groups;
};

bool GroupMatches(const std::string& pattern, const std::string& group)
{
    if (!pattern.empty() && pattern.back() == '*') return group.compare(0, pattern.size() - 1, pattern, 0, pattern.size() - 1) == 0;
    return pattern == group;
}

const std::set<std::string>& Roles()
{
    static const std::set<std::string> roles{"body", "head", "arm_l", "arm_r", "forearm_l", "forearm_r", "hand_l", "hand_r", "leg_l", "leg_r", "sway", "head_low", "static"};
    return roles;
}

// The animation each role gets. The pose carries the creature's posture; animation only unsettles the joints.
std::string AnimationFor(const RigPart& part)
{
    const std::string field = "this.p_" + part.name;
    if (part.role == "body") return "        " + field + ".xRot = 0.035F + Mth.sin(idle) * 0.015F;\n        " + field + ".zRot = 0.025F + Mth.sin(idle + 0.7F) * 0.018F;\n";
    if (part.role == "head") return "        " + field + ".yRot = state.yRot * Mth.DEG_TO_RAD;\n        " + field + ".xRot = state.xRot * Mth.DEG_TO_RAD - 0.08F;\n";
    if (part.role == "head_low") return "        " + field + ".yRot = state.yRot * Mth.DEG_TO_RAD;\n        " + field + ".xRot = state.xRot * Mth.DEG_TO_RAD + 0.32F;\n";
    if (part.role == "arm_l") return "        " + field + ".xRot = Mth.cos(gait) * 0.35F * stride + Mth.sin(idle) * 0.025F;\n        " + field + ".zRot = -0.035F;\n";
    if (part.role == "arm_r") return "        " + field + ".xRot = -0.04F - Mth.cos(gait) * 0.30F * stride + Mth.sin(idle + 1.2F) * 0.025F;\n        " + field + ".zRot = 0.045F;\n";
    if (part.role == "forearm_l") return "        " + field + ".xRot = -0.025F + Mth.sin(idle + 0.9F) * 0.035F;\n";
    if (part.role == "forearm_r") return "        " + field + ".xRot = 0.04F + Mth.sin(idle + 1.7F) * 0.035F;\n";
    if (part.role == "hand_l") return "        " + field + ".xRot = Mth.sin(idle + 0.3F) * 0.04F;\n";
    if (part.role == "hand_r") return "        " + field + ".xRot = Mth.sin(idle + 1.1F) * 0.035F;\n";
    if (part.role == "sway") return "        " + field + ".xRot = Mth.sin(idle * 1.7F + " + Num(static_cast<double>(part.name.size())) + ") * 0.05F + stride * 0.25F;\n        " + field + ".zRot = Mth.sin(idle * 1.3F + 1.0F) * 0.03F;\n";
    if (part.role == "leg_l") return "        " + field + ".xRot = -Mth.cos(gait) * 0.7F * stride;\n";
    if (part.role == "leg_r") return "        " + field + ".xRot = Mth.cos(gait) * 0.7F * stride;\n";
    return {};
}

const char* StalkGoal = R"JAVA(
    private static final class StalkUnseenGoal extends Goal {
        private static final double LOOK_CONE = 0.12;
        private final @CLASS@ creature;
        private int nextAttackTick;

        private StalkUnseenGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
        }

        @Override
        public boolean canUse() {
            return this.creature.getTarget() instanceof Player player && player.isAlive();
        }

        @Override
        public boolean canContinueToUse() {
            return this.canUse();
        }

        @Override
        public boolean requiresUpdateEveryTick() {
            return true;
        }

        @Override
        public void tick() {
            if (!(this.creature.getTarget() instanceof Player player)) {
                return;
            }

            this.creature.getLookControl().setLookAt(player, 30.0F, 30.0F);
            boolean watched = this.creature.isLookingAtMe(player, LOOK_CONE, false, false, this.creature.getEyeY());
            if (watched) {
                this.creature.getNavigation().stop();
                Vec3 velocity = this.creature.getDeltaMovement();
                this.creature.setDeltaMovement(0.0, velocity.y, 0.0);
                return;
            }

            if (this.creature.tickCount % 8 == 0) {
                this.creature.getNavigation().moveTo(player, 1.22);
            }
            if (this.creature.distanceToSqr(player) <= 3.2 && this.creature.tickCount >= this.nextAttackTick) {
                if (this.creature.level() instanceof ServerLevel serverLevel) {
                    this.creature.swing(InteractionHand.MAIN_HAND);
                    this.creature.doHurtTarget(serverLevel, player);
                    this.nextAttackTick = this.creature.tickCount + 24;
                }
            }
        }

        @Override
        public void stop() {
            this.creature.getNavigation().stop();
            this.creature.setTarget(null);
        }
    }
)JAVA";

const char* EntityTemplate = R"JAVA(// Generated by AbsensCraft from define.creature "@ID@". Edit the procedure, not this file.
package @PKG@;

import java.util.EnumSet;

import net.minecraft.core.BlockPos;
import net.minecraft.core.particles.BlockParticleOption;
import net.minecraft.core.particles.ParticleTypes;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.resources.Identifier;
import net.minecraft.world.phys.AABB;
import net.neoforged.neoforge.event.level.block.BreakBlockEvent;
import net.minecraft.server.level.ServerLevel;
import net.minecraft.server.level.ServerPlayer;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.effect.MobEffectInstance;
import net.minecraft.world.entity.EntityType;
import net.minecraft.world.entity.ai.control.FlyingMoveControl;
import net.minecraft.world.entity.ai.goal.WaterAvoidingRandomFlyingGoal;
import net.minecraft.world.entity.ai.navigation.FlyingPathNavigation;
import net.minecraft.world.entity.ai.navigation.PathNavigation;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.entity.ai.attributes.AttributeSupplier;
import net.minecraft.world.entity.ai.attributes.Attributes;
import net.minecraft.world.entity.ai.goal.FloatGoal;
import net.minecraft.world.entity.ai.goal.Goal;
import net.minecraft.world.entity.ai.goal.MeleeAttackGoal;
import net.minecraft.world.entity.ai.goal.RandomLookAroundGoal;
import net.minecraft.world.entity.ai.goal.WaterAvoidingRandomStrollGoal;
import net.minecraft.world.entity.ai.goal.target.HurtByTargetGoal;
import net.minecraft.world.entity.ai.goal.target.NearestAttackableTargetGoal;
import net.minecraft.world.entity.monster.Monster;
import net.minecraft.world.entity.player.Player;
import net.minecraft.world.level.Level;
import net.minecraft.world.phys.Vec3;

public final class @CLASS@ extends Monster {
    public @CLASS@(EntityType<? extends Monster> type, Level level) {
        super(type, level);
@CTOR@    }

    public static AttributeSupplier.Builder createAttributes() {
        return Monster.createMonsterAttributes()
                .add(Attributes.MAX_HEALTH, @HEALTH@)
                .add(Attributes.MOVEMENT_SPEED, @SPEED@)
                .add(Attributes.ATTACK_DAMAGE, @DAMAGE@)
                .add(Attributes.FOLLOW_RANGE, @FOLLOW@)
                .add(Attributes.KNOCKBACK_RESISTANCE, 0.2)@ATTRS@;
    }

    @Override
    protected void registerGoals() {
@GOALS@    }
@EXTRA@}
)JAVA";

const char* ModelTemplate = R"JAVA(// Generated by AbsensCraft from define.creature "@ID@". Edit the procedure, not this file.
package @PKG@;

import net.minecraft.client.model.EntityModel;
import net.minecraft.client.model.geom.ModelLayerLocation;
import net.minecraft.client.model.geom.ModelPart;
import net.minecraft.client.model.geom.PartPose;
import net.minecraft.client.model.geom.builders.CubeListBuilder;
import net.minecraft.client.model.geom.builders.LayerDefinition;
import net.minecraft.client.model.geom.builders.MeshDefinition;
import net.minecraft.client.model.geom.builders.PartDefinition;
import net.minecraft.client.renderer.entity.state.LivingEntityRenderState;
import net.minecraft.resources.Identifier;
import net.minecraft.util.Mth;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

public final class @CLASS@Model extends EntityModel<LivingEntityRenderState> {
    private static final String VOXEL_DATA = "/assets/@MOD@/models/entity/@ID@_voxels.csv";
    private static final int ATLAS_SIZE = 128;
    private static final int MAX_MERGED_VOXEL_EDGE = 4;

    public static final ModelLayerLocation LAYER = new ModelLayerLocation(
            Identifier.fromNamespaceAndPath("@MOD@", "@ID@"), "main");

@FIELDS@
    public @CLASS@Model(ModelPart root) {
        super(root);
@BIND@    }

    public static LayerDefinition createBodyLayer() {
        MeshDefinition mesh = new MeshDefinition();
        PartDefinition root = mesh.getRoot();
        List<Voxel> voxels = loadVoxels();

@BUILD@
        return LayerDefinition.create(mesh, ATLAS_SIZE, ATLAS_SIZE);
    }

    /** Adds every voxel of the named groups (a trailing * matches a prefix) as merged boxes, one child per material. */
    private static void addVoxelGroups(PartDefinition part, String[] groups, List<Voxel> all, float pivotX, float pivotY, float pivotZ) {
        for (boolean fine : new boolean[] {false, true}) {
            float s = fine ? 0.5F : 1.0F;      // fine voxels (cloth and other detail) are half a unit on an edge
            for (Material material : Material.values()) {
                Set<Cell> cells = new HashSet<>();
                for (Voxel voxel : all) {
                    if (voxel.fine == fine && voxel.material == material && matches(groups, voxel.group)) {
                        cells.add(new Cell(voxel.x, voxel.y, voxel.z));
                    }
                }
                if (cells.isEmpty()) {
                    continue;
                }
                CubeListBuilder cubes = CubeListBuilder.create();
                for (Box box : mergeVoxels(cells)) {
                    cubes.texOffs(material.u, material.v).addBox(box.x * s - pivotX, pivotY - (box.y + box.height) * s, box.z * s - pivotZ,
                            box.width * s, box.height * s, box.depth * s);
                }
                part.addOrReplaceChild("voxels_" + material.label + (fine ? "_fine" : ""), cubes, PartPose.ZERO);
            }
        }
    }

    private static boolean matches(String[] patterns, String group) {
        for (String pattern : patterns) {
            if (pattern.endsWith("*") ? group.startsWith(pattern.substring(0, pattern.length() - 1)) : pattern.equals(group)) {
                return true;
            }
        }
        return false;
    }

    /** Greedily collapses adjacent same-material voxels into boxes no larger than four voxels on an edge. */
    private static List<Box> mergeVoxels(Set<Cell> input) {
        Set<Cell> remaining = new HashSet<>(input);
        List<Cell> ordered = new ArrayList<>(input);
        ordered.sort(Comparator.comparingInt(Cell::y).thenComparingInt(Cell::x).thenComparingInt(Cell::z));
        List<Box> boxes = new ArrayList<>();
        for (Cell seed : ordered) {
            if (!remaining.contains(seed)) {
                continue;
            }
            int width = 1;
            while (width < MAX_MERGED_VOXEL_EDGE && remaining.contains(new Cell(seed.x + width, seed.y, seed.z))) {
                width++;
            }
            int height = 1;
            while (height < MAX_MERGED_VOXEL_EDGE && layerExists(remaining, seed, width, 1, 0, height, 0)) {
                height++;
            }
            int depth = 1;
            while (depth < MAX_MERGED_VOXEL_EDGE && slabExists(remaining, seed, width, height, depth)) {
                depth++;
            }
            for (int dx = 0; dx < width; dx++) {
                for (int dy = 0; dy < height; dy++) {
                    for (int dz = 0; dz < depth; dz++) {
                        remaining.remove(new Cell(seed.x + dx, seed.y + dy, seed.z + dz));
                    }
                }
            }
            boxes.add(new Box(seed.x, seed.y, seed.z, width, height, depth));
        }
        return boxes;
    }

    private static boolean layerExists(Set<Cell> cells, Cell seed, int width, int rows, int xOffset, int yOffset, int zOffset) {
        for (int dx = 0; dx < width; dx++) {
            for (int dy = 0; dy < rows; dy++) {
                if (!cells.contains(new Cell(seed.x + dx + xOffset, seed.y + dy + yOffset, seed.z + zOffset))) {
                    return false;
                }
            }
        }
        return true;
    }

    private static boolean slabExists(Set<Cell> cells, Cell seed, int width, int height, int depth) {
        for (int dy = 0; dy < height; dy++) {
            if (!layerExists(cells, new Cell(seed.x, seed.y + dy, seed.z), width, 1, 0, 0, depth)) {
                return false;
            }
        }
        return true;
    }

    private static List<Voxel> loadVoxels() {
        InputStream stream = @CLASS@Model.class.getResourceAsStream(VOXEL_DATA);
        if (stream == null) {
            throw new IllegalStateException("Missing voxel data resource: " + VOXEL_DATA);
        }
        List<Voxel> voxels = new ArrayList<>();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(stream, StandardCharsets.UTF_8))) {
            String line = reader.readLine();
            if (!"group,x,y,z,material".equals(line)) {
                throw new IllegalStateException("Unexpected voxel data header: " + line);
            }
            while ((line = reader.readLine()) != null) {
                String[] fields = line.split(",", -1);
                if (fields.length != 5) {
                    throw new IllegalStateException("Malformed voxel row: " + line);
                }
                voxels.add(new Voxel(fields[0], fields[0].startsWith("fine_"), Integer.parseInt(fields[1]), Integer.parseInt(fields[2]),
                        Integer.parseInt(fields[3]), Material.valueOf(fields[4].toUpperCase())));
            }
        } catch (IOException | NumberFormatException exception) {
            throw new IllegalStateException("Could not load voxel data", exception);
        }
        if (voxels.isEmpty()) {
            throw new IllegalStateException("Voxel data is empty");
        }
        return voxels;
    }

    @Override
    public void setupAnim(LivingEntityRenderState state) {
        super.setupAnim(state);
        float gait = state.walkAnimationPos * 0.6662F;
        float stride = state.walkAnimationSpeed;
        float idle = state.ageInTicks * 0.035F;

@ANIM@    }

    private enum Material {
@MATERIALS@;

        private final String label;
        private final int u;
        private final int v;

        Material(String label, int u, int v) {
            this.label = label;
            this.u = u;
            this.v = v;
        }
    }

    private record Voxel(String group, boolean fine, int x, int y, int z, Material material) {}
    private record Cell(int x, int y, int z) {}
    private record Box(int x, int y, int z, int width, int height, int depth) {}
}
)JAVA";

const char* RendererTemplate = R"JAVA(// Generated by AbsensCraft from define.creature "@ID@". Edit the procedure, not this file.
package @PKG@;

import net.minecraft.client.renderer.entity.EntityRendererProvider;
import net.minecraft.client.renderer.entity.MobRenderer;
import net.minecraft.client.renderer.entity.state.LivingEntityRenderState;
import net.minecraft.resources.Identifier;

public final class @CLASS@Renderer extends MobRenderer<@CLASS@, LivingEntityRenderState, @CLASS@Model> {
    private static final Identifier TEXTURE = Identifier.fromNamespaceAndPath("@MOD@", "textures/entity/@ID@.png");

    public @CLASS@Renderer(EntityRendererProvider.Context context) {
        super(context, new @CLASS@Model(context.bakeLayer(@CLASS@Model.LAYER)), @SHADOW@);
    }

    @Override
    public LivingEntityRenderState createRenderState() {
        return new LivingEntityRenderState();
    }

    @Override
    public Identifier getTextureLocation(LivingEntityRenderState state) {
        return TEXTURE;
    }
}
)JAVA";
}

namespace
{

const char* BoxModelTemplate = R"JAVA(// Generated by AbsensCraft from define.creature "@ID@" (box rig). Edit the procedure, not this file.
package @PKG@;

import net.minecraft.client.model.EntityModel;
import net.minecraft.client.model.geom.ModelLayerLocation;
import net.minecraft.client.model.geom.ModelPart;
import net.minecraft.client.model.geom.PartPose;
import net.minecraft.client.model.geom.builders.CubeListBuilder;
import net.minecraft.client.model.geom.builders.LayerDefinition;
import net.minecraft.client.model.geom.builders.MeshDefinition;
import net.minecraft.client.model.geom.builders.PartDefinition;
import net.minecraft.client.renderer.entity.state.LivingEntityRenderState;
import net.minecraft.resources.Identifier;
import net.minecraft.util.Mth;

public final class @CLASS@Model extends EntityModel<@CLASS@Model.State> {
    public static final ModelLayerLocation LAYER = new ModelLayerLocation(
            Identifier.fromNamespaceAndPath("@MOD@", "@ID@"), "main");

    /** The render state, extended with the swing progress the vanilla living state does not carry. */
    public static final class State extends LivingEntityRenderState {
        public float attackTime;
    }

@FIELDS@
    public @CLASS@Model(ModelPart root) {
        super(root);
@BIND@    }

    public static LayerDefinition createBodyLayer() {
        MeshDefinition mesh = new MeshDefinition();
        PartDefinition root = mesh.getRoot();

@BUILD@
        return LayerDefinition.create(mesh, @TEXW@, @TEXH@);
    }

    @Override
    public void setupAnim(State state) {
        super.setupAnim(state);
        float gait = state.walkAnimationPos * 0.6662F;
        float stride = Math.min(1.0F, state.walkAnimationSpeed * 1.6F);
        float idle = state.ageInTicks * 0.035F;
        float attack = Mth.sin(state.attackTime * Mth.PI);

@ANIM@    }
}
)JAVA";

const char* BoxRendererTemplate = R"JAVA(// Generated by AbsensCraft from define.creature "@ID@" (box rig). Edit the procedure, not this file.
package @PKG@;

import net.minecraft.client.renderer.entity.EntityRendererProvider;
import net.minecraft.client.renderer.entity.MobRenderer;
import net.minecraft.resources.Identifier;

public final class @CLASS@Renderer extends MobRenderer<@CLASS@, @CLASS@Model.State, @CLASS@Model> {
    private static final Identifier TEXTURE = Identifier.fromNamespaceAndPath("@MOD@", "textures/entity/@ID@.png");

    public @CLASS@Renderer(EntityRendererProvider.Context context) {
        super(context, new @CLASS@Model(context.bakeLayer(@CLASS@Model.LAYER)), @SHADOW@);
    }

    @Override
    public @CLASS@Model.State createRenderState() {
        return new @CLASS@Model.State();
    }

    @Override
    public void extractRenderState(@CLASS@ entity, @CLASS@Model.State state, float partialTick) {
        super.extractRenderState(entity, state, partialTick);
        state.attackTime = entity.getAttackAnim(partialTick);
    }

    @Override
    public Identifier getTextureLocation(@CLASS@Model.State state) {
        return TEXTURE;
    }
}
)JAVA";

struct BoxCube
{
    int u = 0, v = 0;
    double x = 0, y = 0, z = 0, w = 0, h = 0, d = 0;
};

struct BoxPart
{
    std::string name, parent, role;
    double ox = 0, oy = 0, oz = 0, rx = 0, ry = 0, rz = 0;        // pose offset (pixels) and rest rotation (degrees)
    std::vector<BoxCube> cubes;
};

const std::set<std::string>& BoxRoles()
{
    static const std::set<std::string> roles{"body", "head", "arm_l", "arm_r", "forearm_l", "forearm_r", "thigh_l", "thigh_r", "shin_l", "shin_r", "sway", "bob", "drift_arm_l", "drift_arm_r", "lantern", "jaw", "lance", "flap_l", "flap_r", "wiggle", "static"};
    return roles;
}

// Each role's motion is added to the part's rest rotation, so the pose carries the posture and animation only moves the joints.
std::string BoxAnimationFor(const BoxPart& part)
{
    const std::string f = "this.p_" + part.name;
    const auto rad = [](double degrees) { return Num(degrees * 3.14159265358979 / 180.0); };
    const std::string rx = rad(part.rx), rz = rad(part.rz);
    double phase = 0;                                  // each sway part moves on its own phase, from its name
    for (char ch : part.name) phase = std::fmod(phase * 1.7 + ch, 6.2831);
    if (part.role == "body") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle) * 0.02F + attack * 0.25F;\n        " + f + ".zRot = " + rz + " + Mth.sin(idle * 0.9F + 0.7F) * 0.02F;\n";
    if (part.role == "head") return "        " + f + ".yRot = state.yRot * Mth.DEG_TO_RAD;\n        " + f + ".xRot = " + rx + " + state.xRot * Mth.DEG_TO_RAD;\n";
    if (part.role == "arm_l") return "        " + f + ".xRot = " + rx + " + Mth.cos(gait) * 0.55F * stride + Mth.sin(idle) * 0.03F - attack * 1.3F;\n        " + f + ".zRot = " + rz + " + Mth.sin(idle + 0.4F) * 0.02F;\n";
    if (part.role == "arm_r") return "        " + f + ".xRot = " + rx + " - Mth.cos(gait) * 0.55F * stride + Mth.sin(idle + 1.2F) * 0.03F - attack * 1.3F;\n        " + f + ".zRot = " + rz + " - Mth.sin(idle + 0.9F) * 0.02F;\n";
    if (part.role == "forearm_l") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle + 0.9F) * 0.05F - attack * 0.5F;\n";
    if (part.role == "forearm_r") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle + 1.7F) * 0.05F - attack * 0.5F;\n";
    if (part.role == "thigh_l") return "        " + f + ".xRot = " + rx + " - Mth.cos(gait) * 0.75F * stride;\n";
    if (part.role == "thigh_r") return "        " + f + ".xRot = " + rx + " + Mth.cos(gait) * 0.75F * stride;\n";
    if (part.role == "shin_l") return "        " + f + ".xRot = " + rx + " + Math.max(0.0F, Mth.cos(gait + 1.2F)) * 0.6F * stride;\n";
    if (part.role == "shin_r") return "        " + f + ".xRot = " + rx + " + Math.max(0.0F, -Mth.cos(gait + 1.2F)) * 0.6F * stride;\n";
    if (part.role == "sway") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle * 1.7F + " + Num(phase) + ") * 0.06F + stride * 0.3F;\n        " + f + ".zRot = " + rz + " + Mth.sin(idle * 1.3F + " + Num(phase * 0.7) + ") * 0.04F;\n";
    // A hovering body: bobs up and down, leans into its drift, and rears back a little when it reaches.
    if (part.role == "bob") return "        " + f + ".y = " + Num(part.oy) + " + Mth.sin(state.ageInTicks * 0.09F) * 1.3F;\n        " + f + ".xRot = " + rx + " + stride * 0.3F + Mth.sin(idle) * 0.02F - attack * 0.2F;\n";
    if (part.role == "drift_arm_l") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle * 1.3F + 0.5F) * 0.1F - attack * 1.5F;\n        " + f + ".zRot = " + rz + " + Mth.sin(idle * 1.1F) * 0.06F;\n";
    if (part.role == "drift_arm_r") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle * 1.3F + 1.9F) * 0.1F - attack * 1.5F;\n        " + f + ".zRot = " + rz + " - Mth.sin(idle * 1.1F + 0.8F) * 0.06F;\n";
    // A carried lance: held up at rest, it lowers toward the target as the mount gallops and thrusts on an attack.
    if (part.role == "lance") return "        " + f + ".xRot = " + rx + " + stride * 0.95F + attack * 0.4F + Mth.sin(idle) * 0.015F;\n";
    // Wings beat and bodies wriggle: steady motion only, never a flash. Each part flaps or wriggles on its own phase.
    if (part.role == "flap_l") return "        " + f + ".zRot = " + rz + " + Mth.sin(state.ageInTicks * 0.7F + " + Num(phase) + ") * 0.55F;\n";
    if (part.role == "flap_r") return "        " + f + ".zRot = " + rz + " - Mth.sin(state.ageInTicks * 0.7F + " + Num(phase) + ") * 0.55F;\n";
    if (part.role == "wiggle") return "        " + f + ".yRot = " + Num(part.ry * 3.14159265358979 / 180.0) + " + Mth.sin(state.ageInTicks * 0.25F + " + Num(phase) + ") * 0.25F + stride * Mth.sin(gait + " + Num(phase) + ") * 0.3F;\n";
    if (part.role == "jaw") return "        " + f + ".xRot = " + rx + " + Mth.sin(idle * 0.8F) * 0.04F + attack * 0.7F + stride * 0.12F;\n";
    if (part.role == "lantern") return "        " + f + ".zRot = " + rz + " + Mth.sin(state.ageInTicks * 0.11F) * 0.16F + stride * 0.15F;\n        " + f + ".xRot = " + rx + " + Mth.sin(state.ageInTicks * 0.08F + 1.0F) * 0.09F;\n";
    return {};
}

// parts: name|parent|ox,oy,oz|rx,ry,rz|u,v:x,y,z,w,h,d[+u,v:x,y,z,w,h,d]|role ; ...   (vanilla model coordinates: y runs down, feet at y = 24)
bool CompileBoxParts(const ProcedureBlock& block, const std::string& partsText, const std::string& modId, const std::string& javaPackage,
                     ModCompileResult& result, const std::string& id, const std::string& clazz, const std::function<void(const std::string&)>& fail)
{
    std::vector<BoxPart> parts;
    std::set<std::string> names;
    for (const std::string& entry : Split(partsText, ';'))
    {
        if (entry.empty()) continue;
        const auto cells = Split(entry, '|');
        if (cells.size() != 6) { fail("has a part that is not 'name|parent|ox,oy,oz|rx,ry,rz|cubes|role': " + entry); return false; }
        BoxPart part;
        part.name = cells[0];
        part.parent = cells[1];
        part.role = cells[5];
        if (!IsId(part.name)) { fail("has a part with a bad name: " + entry); return false; }
        if (!names.insert(part.name).second) { fail("repeats the part '" + part.name + "'."); return false; }
        if (part.parent != "-" && !names.count(part.parent)) { fail("has a part '" + part.name + "' whose parent '" + part.parent + "' is not listed before it."); return false; }
        if (!BoxRoles().count(part.role)) { fail("has a part role '" + part.role + "' that is not body, head, arm_l, arm_r, forearm_l, forearm_r, thigh_l, thigh_r, shin_l, shin_r, sway, bob, drift_arm_l, drift_arm_r, lantern, jaw, lance, flap_l, flap_r, wiggle or static."); return false; }
        const auto offset = Split(cells[2], ','), rotation = Split(cells[3], ',');
        if (offset.size() != 3 || rotation.size() != 3 || !ReadNumber(offset[0], part.ox, -512, 512) || !ReadNumber(offset[1], part.oy, -512, 512) || !ReadNumber(offset[2], part.oz, -512, 512) ||
            !ReadNumber(rotation[0], part.rx, -360, 360) || !ReadNumber(rotation[1], part.ry, -360, 360) || !ReadNumber(rotation[2], part.rz, -360, 360))
        { fail("has a part with a bad offset or rotation: " + entry); return false; }
        for (const std::string& cubeText : Split(cells[4], '+'))
        {
            if (cubeText.empty()) continue;
            const auto halves = Split(cubeText, ':');
            if (halves.size() != 2) { fail("has a cube that is not 'u,v:x,y,z,w,h,d': " + cubeText); return false; }
            const auto uv = Split(halves[0], ','), box = Split(halves[1], ',');
            BoxCube cube;
            double u = 0, v = 0;
            if (uv.size() != 2 || box.size() != 6 || !ReadNumber(uv[0], u, 0, 1024) || !ReadNumber(uv[1], v, 0, 1024) || !ReadNumber(box[0], cube.x, -512, 512) ||
                !ReadNumber(box[1], cube.y, -512, 512) || !ReadNumber(box[2], cube.z, -512, 512) || !ReadNumber(box[3], cube.w, 0, 256) ||
                !ReadNumber(box[4], cube.h, 0, 256) || !ReadNumber(box[5], cube.d, 0, 256))
            { fail("has a cube with bad numbers: " + cubeText); return false; }
            cube.u = static_cast<int>(u);
            cube.v = static_cast<int>(v);
            part.cubes.push_back(cube);
        }
        parts.push_back(std::move(part));
    }
    if (parts.empty()) { fail("has no parts."); return false; }
    double texW = 64, texH = 64;
    {
        // The model's texture size is the skin's own size, read from its PNG header (an optional texture_size field overrides it).
        std::ifstream header(std::filesystem::u8path(FieldText(block, "skin")), std::ios::binary);
        unsigned char bytes[24] = {};
        if (header.read(reinterpret_cast<char*>(bytes), 24) && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G')
        {
            texW = static_cast<double>((bytes[16] << 24) | (bytes[17] << 16) | (bytes[18] << 8) | bytes[19]);
            texH = static_cast<double>((bytes[20] << 24) | (bytes[21] << 16) | (bytes[22] << 8) | bytes[23]);
        }
    }
    if (block.fields.count("texture_size"))
    {
        const auto texSize = Split(FieldText(block, "texture_size", "64x64"), 'x');
        if (texSize.size() != 2 || !ReadNumber(texSize[0], texW, 16, 1024) || !ReadNumber(texSize[1], texH, 16, 1024)) { fail("needs a texture_size like 64x64."); return false; }
    }
    if (texW < 16 || texW > 1024 || texH < 16 || texH > 1024) { fail("has a skin whose size is outside 16 to 1024 pixels."); return false; }
    // Every cube's unfolded box must fit the texture, or its faces would sample outside it.
    for (const BoxPart& part : parts)
        for (const BoxCube& cube : part.cubes)
            if (cube.u + 2 * (cube.d + cube.w) > texW + 0.01 || cube.v + cube.d + cube.h > texH + 0.01)
            { fail("has a cube in '" + part.name + "' whose texture layout runs outside the " + std::to_string(static_cast<int>(texW)) + "x" + std::to_string(static_cast<int>(texH)) + " texture."); return false; }

    const std::string skin = FieldText(block, "skin");
    if (skin.empty() || !std::filesystem::is_regular_file(std::filesystem::u8path(skin))) { fail("needs a skin PNG file (the painted texture)."); return false; }
    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    const std::string javaRoot = "src/main/java/" + packagePath + "/";
    const std::string assets = "src/main/resources/assets/" + modId + "/";
    result.files.push_back({assets + "textures/entity/" + id + ".png", {}, skin});

    std::ostringstream fields, bind, build, anim;
    for (const BoxPart& part : parts) fields << "    private final ModelPart p_" << part.name << ";\n";
    for (const BoxPart& part : parts)
    {
        if (part.parent == "-") bind << "        this.p_" << part.name << " = root.getChild(\"" << part.name << "\");\n";
        else bind << "        this.p_" << part.name << " = this.p_" << part.parent << ".getChild(\"" << part.name << "\");\n";
        build << "        PartDefinition d_" << part.name << " = " << (part.parent == "-" ? std::string("root") : "d_" + part.parent) << ".addOrReplaceChild(\"" << part.name
              << "\", CubeListBuilder.create()";
        for (const BoxCube& cube : part.cubes)
            build << "\n                .texOffs(" << cube.u << ", " << cube.v << ").addBox(" << Num(cube.x) << ", " << Num(cube.y) << ", " << Num(cube.z) << ", "
                  << Num(cube.w) << ", " << Num(cube.h) << ", " << Num(cube.d) << ")";
        build << ",\n                PartPose.offsetAndRotation(" << Num(part.ox) << ", " << Num(part.oy) << ", " << Num(part.oz) << ", "
              << Num(part.rx * 3.14159265358979 / 180.0) << ", " << Num(part.ry * 3.14159265358979 / 180.0) << ", " << Num(part.rz * 3.14159265358979 / 180.0) << "));\n";
        anim << BoxAnimationFor(part);
    }
    const std::map<std::string, std::string> common{{"ID", id}, {"MOD", modId}, {"PKG", javaPackage}, {"CLASS", clazz}};
    auto values = common;
    values["FIELDS"] = fields.str();
    values["BIND"] = bind.str();
    values["BUILD"] = build.str();
    values["ANIM"] = anim.str();
    values["TEXW"] = std::to_string(static_cast<int>(texW));
    values["TEXH"] = std::to_string(static_cast<int>(texH));
    result.files.push_back({javaRoot + clazz + "Model.java", Fill(BoxModelTemplate, values), {}});
    return true;
}


struct DriftConfig
{
    int lightLimit = 12;                 // retreats from light at or above this level (16 = never)
    double hover = 0.6;                  // blocks above its target's feet
    bool hasScore = false, hasEffect = false;
    std::string scoreObjective;
    int scoreAmount = 0;
    std::string effect;
    int effectSeconds = 4, effectAmplifier = 0;
};


const char* ChargeMembers = R"JAVA(
    /** Walks toward its target; at range it winds up, then gallops in a straight line, hits hard, overshoots, wheels around slowly and tries again. */
    private static final class ChargeGoal extends Goal {
        private static final double CHARGE_RANGE = 24.0;
        private static final int WINDUP = 24;
        private static final int CHARGE_MAX = 45;
        private static final int RECOVER = 40;
        private final @CLASS@ creature;
        private int phase;
        private int timer;
        private Vec3 direction = Vec3.ZERO;
        private boolean hit;

        private ChargeGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
        }

        @Override
        public boolean canUse() {
            return this.creature.getTarget() instanceof Player player && player.isAlive();
        }

        @Override
        public boolean canContinueToUse() {
            return this.canUse();
        }

        @Override
        public boolean requiresUpdateEveryTick() {
            return true;
        }

        @Override
        public void start() {
            this.phase = 0;
            this.timer = 0;
        }

        /** Water and rain slow the mount. */
        private double modifier(double base) {
            if (this.creature.isInWater()) {
                return base * 0.5;
            }
            return this.creature.level().isRainingAt(this.creature.blockPosition()) ? base * 0.7 : base;
        }

        @Override
        public void tick() {
            if (!(this.creature.getTarget() instanceof Player player)) {
                return;
            }
            this.creature.getLookControl().setLookAt(player, 10.0F, 10.0F);
            double distance = this.creature.distanceTo(player);
            switch (this.phase) {
                case 0 -> {
                    this.creature.getNavigation().moveTo(player, this.modifier(1.0));
                    if (distance <= CHARGE_RANGE && distance >= 6.0 && this.creature.getSensing().hasLineOfSight(player)) {
                        Vec3 toward = player.position().subtract(this.creature.position());
                        this.direction = new Vec3(toward.x, 0.0, toward.z).normalize();
                        this.creature.getNavigation().stop();
                        this.phase = 1;
                        this.timer = WINDUP;
                    }
                }
                case 1 -> {
                    this.creature.getNavigation().stop();
                    if (--this.timer <= 0) {
                        this.phase = 2;
                        this.timer = CHARGE_MAX;
                        this.hit = false;
                    }
                }
                case 2 -> {
                    Vec3 aim = this.creature.position().add(this.direction.scale(16.0));
                    this.creature.getNavigation().moveTo(aim.x, aim.y, aim.z, this.modifier(1.8));
                    if (!this.hit && distance <= 2.6 && this.creature.level() instanceof ServerLevel serverLevel) {
                        this.hit = true;
                        this.creature.swing(InteractionHand.MAIN_HAND);
                        this.creature.doHurtTarget(serverLevel, player);
                        player.push(this.direction.x * 1.1, 0.35, this.direction.z * 1.1);
                        this.phase = 3;
                        this.timer = RECOVER;
                    } else if (--this.timer <= 0) {
                        this.phase = 3;
                        this.timer = RECOVER;
                    }
                }
                default -> {
                    this.creature.getNavigation().stop();
                    if (--this.timer <= 0) {
                        this.phase = 0;
                    }
                }
            }
        }

        @Override
        public void stop() {
            this.creature.getNavigation().stop();
        }
    }
)JAVA";


struct NeutralConfig
{
    bool dig = false;
    std::string mound, stone, cap;       // the blocks a dug grave is made of (a mound, a headstone two high, a cap)
    int maxNearby = 4;                   // graves it will leave within 16 blocks
    std::vector<std::string> provoke;    // breaking these near it makes it hostile to the breaker
};

const char* NeutralMembers = R"JAVA(
    private static final java.util.Set<String> PROVOKE = java.util.Set.of(@PROVOKE@);

    /** Breaking one of its blocks near it makes a neutral creature turn on whoever did it. */
    static void onBreak(BreakBlockEvent event) {
        if (PROVOKE.isEmpty() || !(event.getPlayer() instanceof ServerPlayer player) || event.isCanceled() || !(event.getLevel() instanceof ServerLevel level)) {
            return;
        }
        String id = BuiltInRegistries.BLOCK.getKey(event.getState().getBlock()).toString();
        if (!PROVOKE.contains(id)) {
            return;
        }
        for (@CLASS@ creature : level.getEntitiesOfClass(@CLASS@.class, new AABB(event.getPos()).inflate(24.0))) {
            creature.setTarget(player);
        }
    }
@DIG@)JAVA";

const char* DigGoal = R"JAVA(
    private static net.minecraft.world.level.block.state.BlockState stateOf(String id) {
        return BuiltInRegistries.BLOCK.getValue(Identifier.parse(id)).defaultBlockState();
    }

    /** In the dark, walks to a free spot nearby, digs for a few seconds, and leaves a grave mound with a headstone. */
    private static final class DigGraveGoal extends Goal {
        private static final int MAX_NEARBY = @MAXN@;
        private final @CLASS@ creature;
        private BlockPos spot;
        private int phase;
        private int timer;
        private int cooldown = 400 + (int) (Math.random() * 600);

        private DigGraveGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
        }

        @Override
        public boolean canUse() {
            if (this.creature.getTarget() != null || --this.cooldown > 0 || !(this.creature.level() instanceof ServerLevel level)) {
                return false;
            }
            this.cooldown = 200;
            if (level.getMaxLocalRawBrightness(this.creature.blockPosition()) > 9 || this.nearbyGraves(level) >= MAX_NEARBY) {
                return false;
            }
            this.spot = this.findSpot(level);
            return this.spot != null;
        }

        @Override
        public boolean canContinueToUse() {
            return this.phase != 0 && this.creature.getTarget() == null && this.spot != null;
        }

        private int nearbyGraves(ServerLevel level) {
            net.minecraft.world.level.block.state.BlockState mound = stateOf("@MOUND@");
            int count = 0;
            BlockPos origin = this.creature.blockPosition();
            for (BlockPos pos : BlockPos.betweenClosed(origin.offset(-16, -3, -16), origin.offset(16, 3, 16))) {
                if (level.getBlockState(pos).is(mound.getBlock())) {
                    count++;
                }
            }
            return count;
        }

        private BlockPos findSpot(ServerLevel level) {
            for (int attempt = 0; attempt < 14; attempt++) {
                BlockPos base = this.creature.blockPosition().offset(this.creature.getRandom().nextInt(17) - 8, 0, this.creature.getRandom().nextInt(17) - 8);
                for (int dy = 3; dy >= -3; dy--) {
                    BlockPos pos = base.above(dy);
                    if (level.getBlockState(pos.below()).isFaceSturdy(level, pos.below(), net.minecraft.core.Direction.UP)
                            && level.getFluidState(pos.below()).isEmpty() && this.roomFor(level, pos) && this.roomFor(level, pos.north())) {
                        return pos;
                    }
                }
            }
            return null;
        }

        private boolean roomFor(ServerLevel level, BlockPos pos) {
            return level.getBlockState(pos).isAir() && level.getBlockState(pos.above()).isAir() && level.getBlockState(pos.above(2)).isAir();
        }

        @Override
        public void start() {
            this.phase = 1;
            this.timer = 0;
            this.creature.getNavigation().moveTo(this.spot.getX() + 0.5, this.spot.getY(), this.spot.getZ() + 0.5, 0.9);
        }

        @Override
        public void tick() {
            if (this.spot == null || !(this.creature.level() instanceof ServerLevel level)) {
                return;
            }
            this.creature.getLookControl().setLookAt(this.spot.getX() + 0.5, this.spot.getY() + 0.3, this.spot.getZ() + 0.5);
            if (this.phase == 1) {
                if (this.creature.distanceToSqr(this.spot.getX() + 0.5, this.spot.getY(), this.spot.getZ() + 0.5) < 7.0 || this.creature.getNavigation().isDone()) {
                    this.phase = 2;
                    this.timer = 80;
                    this.creature.getNavigation().stop();
                }
                return;
            }
            if (--this.timer % 14 == 0) {
                this.creature.swing(InteractionHand.MAIN_HAND);
                level.sendParticles(new BlockParticleOption(ParticleTypes.BLOCK, net.minecraft.world.level.block.Blocks.DIRT.defaultBlockState()),
                        this.spot.getX() + 0.5, this.spot.getY() + 0.3, this.spot.getZ() + 0.5, 14, 0.35, 0.2, 0.35, 0.05);
                this.creature.playSound(BuiltInRegistries.SOUND_EVENT.getValue(Identifier.parse("minecraft:block.gravel.break")), 0.8F, 0.8F);
            }
            if (this.timer <= 0) {
                level.setBlock(this.spot, stateOf("@MOUND@"), 3);
                BlockPos stone = this.spot.north();
                level.setBlock(stone, stateOf("@STONE@"), 3);
                level.setBlock(stone.above(), stateOf("@STONE@"), 3);
                level.setBlock(stone.above(2), stateOf("@CAP@"), 3);
                this.phase = 0;
                this.cooldown = 3000 + (int) (Math.random() * 3000);
            }
        }

        @Override
        public void stop() {
            this.phase = 0;
            this.creature.getNavigation().stop();
        }
    }
)JAVA";


struct BehaviorExtras
{
    double radius = 8;                   // how close a player must be to trigger a lurker, a guard or a perched bird
    int lightLimit = 16;                 // a hunter retreats from light at or above this level (16 = never)
};

const char* LurkMembers = R"JAVA(
    /** Hides, invisible and still, until a player comes close; then it rises and attacks. It re-hides once the player is gone. */
    private static final class LurkGoal extends Goal {
        private static final double RADIUS = @RADIUS@;
        private final @CLASS@ creature;
        private boolean emerged;
        private int lost;
        private int nextAttack;

        private LurkGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
            this.creature.setInvisible(true);
        }

        @Override
        public boolean canUse() {
            return true;
        }

        @Override
        public boolean requiresUpdateEveryTick() {
            return true;
        }

        @Override
        public void tick() {
            Player near = this.creature.level().getNearestPlayer(this.creature, RADIUS);
            boolean valid = near != null && near.isAlive() && !near.isCreative() && !near.isSpectator();
            if (!this.emerged) {
                this.creature.setInvisible(true);
                this.creature.getNavigation().stop();
                if (this.creature.level() instanceof ServerLevel level && this.creature.tickCount % 25 == 0) {
                    level.sendParticles(ParticleTypes.BUBBLE, this.creature.getX(), this.creature.getY() + 0.2, this.creature.getZ(), 2, 0.3, 0.05, 0.3, 0.0);
                }
                if (valid) {
                    this.emerged = true;
                    this.lost = 0;
                    this.creature.setInvisible(false);
                    this.creature.setTarget(near);
                    if (this.creature.level() instanceof ServerLevel level) {
                        level.sendParticles(ParticleTypes.SPLASH, this.creature.getX(), this.creature.getY() + 0.6, this.creature.getZ(), 30, 0.4, 0.5, 0.4, 0.1);
                    }
                    this.creature.playAmbientSound();
                }
                return;
            }
            Player target = this.creature.getTarget() instanceof Player player && player.isAlive() ? player : null;
            if (target == null) {
                if (++this.lost > 200) {
                    this.emerged = false;
                }
                this.creature.getNavigation().stop();
                return;
            }
            this.lost = 0;
            this.creature.getLookControl().setLookAt(target, 30.0F, 30.0F);
            this.creature.getNavigation().moveTo(target, 1.15);
            if (this.creature.distanceToSqr(target) <= 3.4 && this.creature.tickCount >= this.nextAttack && this.creature.level() instanceof ServerLevel serverLevel) {
                this.creature.swing(InteractionHand.MAIN_HAND);
                this.creature.doHurtTarget(serverLevel, target);
                this.nextAttack = this.creature.tickCount + 24;
            }
        }
    }
)JAVA";

const char* GuardMembers = R"JAVA(
    /** Stands at its post like a statue; wakes when a player comes close (or is hurt), chases, and returns to its post when the player is gone. */
    private static final class GuardPostGoal extends Goal {
        private static final double RADIUS = @RADIUS@;
        private final @CLASS@ creature;
        private BlockPos post;

        private GuardPostGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE));
        }

        @Override
        public boolean canUse() {
            if (this.post == null) {
                this.post = this.creature.blockPosition();
            }
            if (this.creature.getTarget() == null) {
                Player near = this.creature.level().getNearestPlayer(this.creature, RADIUS);
                if (near != null && near.isAlive() && !near.isCreative() && !near.isSpectator()) {
                    this.creature.setTarget(near);
                    return false;
                }
                return true;
            }
            return false;
        }

        @Override
        public boolean canContinueToUse() {
            return this.creature.getTarget() == null;
        }

        @Override
        public void tick() {
            if (this.post != null && this.creature.distanceToSqr(this.post.getX() + 0.5, this.post.getY(), this.post.getZ() + 0.5) > 4.0) {
                this.creature.getNavigation().moveTo(this.post.getX() + 0.5, this.post.getY(), this.post.getZ() + 0.5, 0.8);
            } else {
                this.creature.getNavigation().stop();
            }
        }
    }
)JAVA";

const char* HuntMembers = R"JAVA(
    /** A fast tracker: runs a player down, but keeps away from light (a lit spot or a carried lantern or torch) and calls out as it goes. */
    private static final class HuntGoal extends Goal {
        private static final int LIGHT_LIMIT = @LIGHT@;
        private final @CLASS@ creature;
        private int nextAttack;
        private int nextCall;

        private HuntGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
        }

        @Override
        public boolean canUse() {
            return this.creature.getTarget() instanceof Player player && player.isAlive();
        }

        @Override
        public boolean canContinueToUse() {
            return this.canUse();
        }

        @Override
        public boolean requiresUpdateEveryTick() {
            return true;
        }

        private static boolean carriesLight(Player player) {
            for (ItemStack stack : new ItemStack[] {player.getMainHandItem(), player.getOffhandItem()}) {
                if (stack.is(Items.LANTERN) || stack.is(Items.SOUL_LANTERN) || stack.is(Items.TORCH) || stack.is(Items.SOUL_TORCH)) {
                    return true;
                }
            }
            return false;
        }

        @Override
        public void tick() {
            if (!(this.creature.getTarget() instanceof Player player)) {
                return;
            }
            this.creature.getLookControl().setLookAt(player, 30.0F, 30.0F);
            boolean lit = LIGHT_LIMIT < 16 && (carriesLight(player)
                    || this.creature.level().getMaxLocalRawBrightness(player.blockPosition()) >= LIGHT_LIMIT
                    || this.creature.level().getMaxLocalRawBrightness(this.creature.blockPosition()) >= LIGHT_LIMIT);
            if (lit) {
                Vec3 away = this.creature.position().subtract(player.position());
                Vec3 flat = new Vec3(away.x, 0.0, away.z);
                flat = flat.lengthSqr() < 1.0E-4 ? new Vec3(1.0, 0.0, 0.0) : flat.normalize();
                this.creature.getNavigation().moveTo(this.creature.getX() + flat.x * 10.0, this.creature.getY(), this.creature.getZ() + flat.z * 10.0, 1.2);
                return;
            }
            this.creature.getNavigation().moveTo(player, 1.3);
            if (this.creature.tickCount >= this.nextCall) {
                this.creature.playAmbientSound();
                this.nextCall = this.creature.tickCount + 160 + this.creature.getRandom().nextInt(120);
            }
            if (this.creature.distanceToSqr(player) <= 3.0 && this.creature.tickCount >= this.nextAttack && this.creature.level() instanceof ServerLevel serverLevel) {
                this.creature.swing(InteractionHand.MAIN_HAND);
                this.creature.doHurtTarget(serverLevel, player);
                this.nextAttack = this.creature.tickCount + 20;
            }
        }

        @Override
        public void stop() {
            this.creature.getNavigation().stop();
        }
    }
)JAVA";

const char* PerchMembers = R"JAVA(
    @Override
    protected PathNavigation createNavigation(Level level) {
        FlyingPathNavigation navigation = new FlyingPathNavigation(this, level);
        navigation.setCanOpenDoors(false);
        return navigation;
    }

    /** Rests at its perch; scatters into the air when a player comes close, circles away, then settles back. Harmless: it never attacks. */
    private static final class PerchGoal extends Goal {
        private static final double RADIUS = @RADIUS@;
        private static final double HOVER = @HOVER@;
        private final @CLASS@ creature;
        private BlockPos home;
        private int state;
        private int timer;
        private Vec3 away = Vec3.ZERO;

        private PerchGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
        }

        @Override
        public boolean canUse() {
            if (this.home == null) {
                this.home = this.creature.blockPosition();
            }
            return true;
        }

        @Override
        public boolean requiresUpdateEveryTick() {
            return true;
        }

        @Override
        public void tick() {
            Player near = this.creature.level().getNearestPlayer(this.creature, RADIUS);
            boolean close = near != null && near.isAlive() && !near.isCreative() && !near.isSpectator();
            if (this.state == 0 && close) {
                Vec3 flee = this.creature.position().subtract(near.position());
                flee = new Vec3(flee.x, 0.0, flee.z);
                flee = flee.lengthSqr() < 1.0E-4 ? new Vec3(1.0, 0.0, 0.0) : flee.normalize();
                this.away = new Vec3(this.home.getX() + flee.x * 14.0, this.home.getY() + 7.0 + this.creature.getRandom().nextInt(5),
                        this.home.getZ() + flee.z * 14.0);
                this.state = 1;
                this.timer = 120 + this.creature.getRandom().nextInt(80);
                this.creature.playAmbientSound();
            }
            if (this.state == 1) {
                this.creature.getMoveControl().setWantedPosition(this.away.x, this.away.y, this.away.z, 1.4);
                if (--this.timer <= 0) {
                    this.state = 2;
                }
            } else if (this.state == 2) {
                this.creature.getMoveControl().setWantedPosition(this.home.getX() + 0.5, this.home.getY() + HOVER, this.home.getZ() + 0.5, 1.0);
                if (close) {
                    this.state = 0;
                } else if (this.creature.distanceToSqr(this.home.getX() + 0.5, this.home.getY(), this.home.getZ() + 0.5) < 2.5) {
                    this.state = 0;
                }
            } else {
                this.creature.getMoveControl().setWantedPosition(this.home.getX() + 0.5, this.home.getY() + HOVER, this.home.getZ() + 0.5, 0.6);
            }
        }
    }
)JAVA";

const char* DriftMembers = R"JAVA(
    @Override
    protected PathNavigation createNavigation(Level level) {
        FlyingPathNavigation navigation = new FlyingPathNavigation(this, level);
        navigation.setCanOpenDoors(false);
        return navigation;
    }

    /** Drifts toward its target, keeps away from light (a lit spot or a carried lantern or torch), and touches when close. */
    private static final class DriftGoal extends Goal {
        private static final int LIGHT_LIMIT = @LIGHT@;
        private static final double HOVER = @HOVER@;
        private final @CLASS@ creature;
        private int nextTouchTick;

        private DriftGoal(@CLASS@ creature) {
            this.creature = creature;
            this.setFlags(EnumSet.of(Flag.MOVE, Flag.LOOK));
        }

        @Override
        public boolean canUse() {
            return this.creature.getTarget() instanceof Player player && player.isAlive();
        }

        @Override
        public boolean canContinueToUse() {
            return this.canUse();
        }

        @Override
        public boolean requiresUpdateEveryTick() {
            return true;
        }

        private static boolean carriesLight(Player player) {
            for (ItemStack stack : new ItemStack[] {player.getMainHandItem(), player.getOffhandItem()}) {
                if (stack.is(Items.LANTERN) || stack.is(Items.SOUL_LANTERN) || stack.is(Items.TORCH) || stack.is(Items.SOUL_TORCH)) {
                    return true;
                }
            }
            return false;
        }

        @Override
        public void tick() {
            if (!(this.creature.getTarget() instanceof Player player)) {
                return;
            }
            this.creature.getLookControl().setLookAt(player, 30.0F, 30.0F);
            boolean lit = carriesLight(player)
                    || this.creature.level().getMaxLocalRawBrightness(player.blockPosition()) >= LIGHT_LIMIT
                    || this.creature.level().getMaxLocalRawBrightness(this.creature.blockPosition()) >= LIGHT_LIMIT;
            if (lit) {
                Vec3 away = this.creature.position().subtract(player.position());
                Vec3 flat = new Vec3(away.x, 0.0, away.z);
                flat = flat.lengthSqr() < 1.0E-4 ? new Vec3(1.0, 0.0, 0.0) : flat.normalize();
                this.creature.getMoveControl().setWantedPosition(this.creature.getX() + flat.x * 6.0,
                        player.getY() + HOVER + 1.0, this.creature.getZ() + flat.z * 6.0, 1.1);
                return;
            }
            this.creature.getMoveControl().setWantedPosition(player.getX(), player.getY() + HOVER, player.getZ(), 1.0);
            if (this.creature.distanceToSqr(player) <= 5.5 && this.creature.tickCount >= this.nextTouchTick) {
                this.creature.swing(InteractionHand.MAIN_HAND);
                this.creature.touch(player);
                this.nextTouchTick = this.creature.tickCount + 50;
            }
        }

        @Override
        public void stop() {
            this.creature.getNavigation().stop();
        }
    }

    private void touch(Player player) {
        if (player instanceof ServerPlayer target && this.level() instanceof ServerLevel serverLevel) {
@TOUCH@        }
    }
)JAVA";

void WriteEntityAndRenderer(ModCompileResult& result, const std::map<std::string, std::string>& common, const std::string& javaRoot,
                            const std::string& clazz, const std::string& behaviour, double health, double speed, double damage, double width, bool stateful = false, const std::string& soundMembers = {}, const DriftConfig* drift = nullptr, const NeutralConfig* neutral = nullptr, const BehaviorExtras* more = nullptr)
{
    // Entity
    std::string goals, extra;
    if (behaviour == "stalk")
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new StalkUnseenGoal(this));\n"
                "        this.goalSelector.addGoal(2, new WaterAvoidingRandomStrollGoal(this, 0.6));\n"
                "        this.goalSelector.addGoal(3, new RandomLookAroundGoal(this));\n"
                "        // Acquire players even when unseen: losing sight is what lets it advance.\n"
                "        this.targetSelector.addGoal(1, new NearestAttackableTargetGoal<>(this, Player.class, false));\n";
        extra = Fill(StalkGoal, common);
    }
    else if (behaviour == "lurk" && more)
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new LurkGoal(this));\n"
                "        this.targetSelector.addGoal(1, new HurtByTargetGoal(this));\n";
        auto values = common;
        values["RADIUS"] = Num(more->radius).substr(0, Num(more->radius).size() - 1);
        extra = Fill(LurkMembers, values);
    }
    else if (behaviour == "guard" && more)
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new MeleeAttackGoal(this, 1.1, false));\n"
                "        this.goalSelector.addGoal(2, new GuardPostGoal(this));\n"
                "        this.goalSelector.addGoal(3, new RandomLookAroundGoal(this));\n"
                "        this.targetSelector.addGoal(1, new HurtByTargetGoal(this));\n";
        auto values = common;
        values["RADIUS"] = Num(more->radius).substr(0, Num(more->radius).size() - 1);
        extra = Fill(GuardMembers, values);
    }
    else if (behaviour == "hunt" && more)
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new HuntGoal(this));\n"
                "        this.goalSelector.addGoal(2, new WaterAvoidingRandomStrollGoal(this, 0.6));\n"
                "        this.goalSelector.addGoal(3, new RandomLookAroundGoal(this));\n"
                "        this.targetSelector.addGoal(1, new HurtByTargetGoal(this));\n"
                "        this.targetSelector.addGoal(2, new NearestAttackableTargetGoal<>(this, Player.class, true));\n";
        auto values = common;
        values["LIGHT"] = std::to_string(more->lightLimit);
        extra = Fill(HuntMembers, values);
    }
    else if (behaviour == "perch" && drift && more)
    {
        goals = "        this.goalSelector.addGoal(1, new PerchGoal(this));\n";
        auto values = common;
        values["RADIUS"] = Num(more->radius).substr(0, Num(more->radius).size() - 1);
        values["HOVER"] = Num(drift->hover).substr(0, Num(drift->hover).size() - 1);
        extra = Fill(PerchMembers, values);
    }
    else if (behaviour == "neutral" && neutral)
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new MeleeAttackGoal(this, 1.0, false));\n";
        if (neutral->dig) goals += "        this.goalSelector.addGoal(2, new DigGraveGoal(this));\n";
        goals += "        this.goalSelector.addGoal(3, new WaterAvoidingRandomStrollGoal(this, 0.5));\n"
                 "        this.goalSelector.addGoal(4, new RandomLookAroundGoal(this));\n"
                 "        this.targetSelector.addGoal(1, new HurtByTargetGoal(this));\n";
        auto neutralValues = common;
        std::string provoke;
        for (size_t i = 0; i < neutral->provoke.size(); ++i) provoke += std::string(i ? ", " : "") + "\"" + neutral->provoke[i] + "\"";
        neutralValues["PROVOKE"] = provoke;
        std::string dig;
        if (neutral->dig)
        {
            auto digValues = common;
            digValues["MAXN"] = std::to_string(neutral->maxNearby);
            digValues["MOUND"] = neutral->mound;
            digValues["STONE"] = neutral->stone;
            digValues["CAP"] = neutral->cap;
            dig = Fill(DigGoal, digValues);
            dig.erase(0, dig.find('\n') + 1);       // the raw string starts with a newline
        }
        neutralValues["DIG"] = dig;
        extra = Fill(NeutralMembers, neutralValues);
    }
    else if (behaviour == "charge")
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new ChargeGoal(this));\n"
                "        this.goalSelector.addGoal(2, new WaterAvoidingRandomStrollGoal(this, 0.6));\n"
                "        this.goalSelector.addGoal(3, new RandomLookAroundGoal(this));\n"
                "        this.targetSelector.addGoal(1, new HurtByTargetGoal(this));\n"
                "        this.targetSelector.addGoal(2, new NearestAttackableTargetGoal<>(this, Player.class, true));\n";
        extra = Fill(ChargeMembers, common);
    }
    else if (behaviour == "drift" && drift)
    {
        goals = "        this.goalSelector.addGoal(1, new DriftGoal(this));\n"
                "        this.goalSelector.addGoal(2, new WaterAvoidingRandomFlyingGoal(this, 1.0));\n"
                "        this.goalSelector.addGoal(3, new RandomLookAroundGoal(this));\n"
                "        this.targetSelector.addGoal(1, new NearestAttackableTargetGoal<>(this, Player.class, false));\n";
        std::string touch;
        if (drift->hasScore)
            touch += "            net.minecraft.server.ServerScoreboard scoreboard = serverLevel.getServer().getScoreboard();\n"
                     "            net.minecraft.world.scores.Objective objective = scoreboard.getObjective(\"" + drift->scoreObjective + "\");\n"
                     "            if (objective != null) {\n"
                     "                scoreboard.getOrCreatePlayerScore(target, objective).add(" + std::to_string(drift->scoreAmount) + ");\n"
                     "            }\n";
        if (drift->hasEffect)
            touch += "            BuiltInRegistries.MOB_EFFECT.get(Identifier.parse(\"" + drift->effect + "\"))\n"
                     "                    .ifPresent(effect -> target.addEffect(new MobEffectInstance(effect, " + std::to_string(drift->effectSeconds * 20) + ", " +
                     std::to_string(drift->effectAmplifier) + ")));\n";
        auto driftValues = common;
        driftValues["LIGHT"] = std::to_string(drift->lightLimit);
        driftValues["HOVER"] = Num(drift->hover).substr(0, Num(drift->hover).size() - 1);      // a Java double, not a float
        driftValues["TOUCH"] = touch;
        extra = Fill(DriftMembers, driftValues);
    }
    else
    {
        goals = "        this.goalSelector.addGoal(0, new FloatGoal(this));\n"
                "        this.goalSelector.addGoal(1, new MeleeAttackGoal(this, 1.0, false));\n"
                "        this.goalSelector.addGoal(2, new WaterAvoidingRandomStrollGoal(this, 0.8));\n"
                "        this.goalSelector.addGoal(3, new RandomLookAroundGoal(this));\n"
                "        this.targetSelector.addGoal(1, new HurtByTargetGoal(this));\n"
                "        this.targetSelector.addGoal(2, new NearestAttackableTargetGoal<>(this, Player.class, true));\n";
    }
    auto entityValues = common;
    entityValues["HEALTH"] = std::to_string(health);
    entityValues["SPEED"] = std::to_string(behaviour == "charge" ? speed * 0.55 : speed);     // a charger walks at about half its gallop
    entityValues["DAMAGE"] = std::to_string(damage);
    entityValues["FOLLOW"] = drift ? "32.0" : "28.0";
    entityValues["ATTRS"] = drift ? "\n                .add(Attributes.FLYING_SPEED, " + std::to_string(speed) + ")" : "";
    entityValues["CTOR"] = drift ? "        this.moveControl = new FlyingMoveControl(this, 10, true);\n        this.setNoGravity(true);\n" : "";
    entityValues["GOALS"] = goals;
    entityValues["EXTRA"] = soundMembers + extra;
    result.files.push_back({javaRoot + clazz + ".java", Fill(EntityTemplate, entityValues), {}});


    auto rendererValues = common;
    rendererValues["SHADOW"] = Num(std::max(0.3, width * 0.7));
    result.files.push_back({javaRoot + clazz + "Renderer.java", Fill(stateful ? BoxRendererTemplate : RendererTemplate, rendererValues), {}});
}

}

void CompileCreature(const ProcedureBlock& block, const std::string& modId, const std::string& javaPackage, ModCompileResult& result,
                     CreatureRecord& record, const ProcedureBlock* extras)
{
    const std::string id = FieldText(block, "id");
    const std::string where = "Creature definition " + block.id + " (" + id + ")";
    const auto fail = [&](const std::string& message) { result.errors.push_back(where + " " + message); };
    if (!IsId(id)) return fail("needs an id of lowercase letters, digits and '_'.");
    const std::string name = FieldText(block, "name");
    if (name.empty()) return fail("needs a display name.");
    const std::string modelPath = FieldText(block, "model");
    const std::string partsText = FieldText(block, "parts");
    if (modelPath.empty() && partsText.empty()) return fail("needs a voxel model file (.acvox) or a parts list.");

    double health = 20, speed = 0.25, damage = 3, width = 0.6, height = 1.8;
    if (!ReadNumber(FieldText(block, "health", "20"), health, 1.0, 1024.0)) return fail("needs health of 1 to 1024.");
    if (!ReadNumber(FieldText(block, "speed", "0.25"), speed, 0.05, 1.0)) return fail("needs a speed of 0.05 to 1.");
    if (!ReadNumber(FieldText(block, "damage", "3"), damage, 0.0, 100.0)) return fail("needs damage of 0 to 100.");
    {
        const auto size = Split(FieldText(block, "size", "0.6x1.8"), 'x');
        if (size.size() != 2 || !ReadNumber(size[0], width, 0.1, 16.0) || !ReadNumber(size[1], height, 0.1, 16.0)) return fail("needs a size like 0.78x2.3 (hitbox width x height in blocks).");
    }
    const std::string behaviour = FieldText(block, "behavior", "chase");
    if (behaviour != "stalk" && behaviour != "chase" && behaviour != "drift" && behaviour != "charge" && behaviour != "neutral" && behaviour != "lurk" && behaviour != "guard" && behaviour != "hunt" && behaviour != "perch")
        return fail("has an unsupported behavior (use stalk, chase, drift, charge, neutral, lurk, guard, hunt or perch).");

    // --- extras: drops, sounds, a spawn egg ---
    std::string soundMembers;
    std::string onDeathId;
    bool hasLoot = false, hasEgg = false;
    int eggPrimary = 0, eggSecondary = 0;
    if (extras)
    {
        const std::string dropsText = FieldText(*extras, "drops");
        if (!dropsText.empty())
        {
            JsonValue::Array pools;
            for (const std::string& drop : Split(dropsText, ','))
            {
                if (drop.empty()) continue;
                double dropChance = 1.0;
                std::string dropText = drop;
                if (const auto at = drop.find('@'); at != std::string::npos)
                {
                    if (!ReadNumber(drop.substr(at + 1), dropChance, 0.001, 1.0)) return fail("has a drop chance outside 0.001 to 1: " + drop);
                    dropText = drop.substr(0, at);
                }
                const auto lastColon = dropText.rfind(':');
                const auto dash = dropText.find('-', lastColon == std::string::npos ? 0 : lastColon);
                double low = 0, high = 0;
                std::string item = dropText;
                if (lastColon == std::string::npos || dash == std::string::npos) return fail("has a drop that is not 'item:min-max' (for example minecraft:bone:1-3): " + drop);
                item = dropText.substr(0, lastColon);
                if (!ReadNumber(dropText.substr(lastColon + 1, dash - lastColon - 1), low, 0, 64) || !ReadNumber(dropText.substr(dash + 1), high, 0, 64) || high < low)
                    return fail("has a drop with a bad count range: " + drop);
                if (item.find(':') == std::string::npos) item = "minecraft:" + item;
                using Obj = JsonValue::Object;
                using Arr = JsonValue::Array;
                Obj entry{{"type", "minecraft:item"}, {"name", item},
                    {"functions", Arr{JsonValue(Obj{{"function", "minecraft:set_count"}, {"count", Obj{{"type", "minecraft:uniform"}, {"min", low}, {"max", high}}}})}}};
                if (dropChance < 1.0) entry["conditions"] = Arr{JsonValue(Obj{{"condition", "minecraft:random_chance"}, {"chance", dropChance}})};
                pools.push_back(JsonValue(Obj{{"rolls", 1.0}, {"entries", Arr{JsonValue(std::move(entry))}}}));
            }
            result.files.push_back({"src/main/resources/data/" + modId + "/loot_table/entities/" + id + ".json",
                WriteJson(JsonValue(JsonValue::Object{{"type", "minecraft:entity"}, {"pools", std::move(pools)}}), true) + "\n", {}});
            hasLoot = true;
        }
        const auto soundCall = [&](const char* field, const std::string& signature, const std::string& body) -> bool
        {
            const std::string sound = FieldText(*extras, field);
            if (sound.empty()) return true;
            if (sound.find(':') == std::string::npos) { fail(std::string("has a ") + field + " sound that is not a namespaced id like minecraft:entity.zombie.hurt."); return false; }
            soundMembers += "\n    @Override\n    " + signature + " {\n        return " + body + "(\"" + sound + "\");\n    }\n";
            return true;
        };
        if (!soundCall("ambient", "protected net.minecraft.sounds.SoundEvent getAmbientSound()", "lookupSound")) return;
        if (!soundCall("hurt", "protected net.minecraft.sounds.SoundEvent getHurtSound(net.minecraft.world.damagesource.DamageSource source)", "lookupSound")) return;
        if (!soundCall("death", "protected net.minecraft.sounds.SoundEvent getDeathSound()", "lookupSound")) return;
        const std::string step = FieldText(*extras, "step");
        if (!step.empty())
        {
            if (step.find(':') == std::string::npos) return fail("has a step sound that is not a namespaced id.");
            soundMembers += "\n    @Override\n    protected void playStepSound(net.minecraft.core.BlockPos pos, net.minecraft.world.level.block.state.BlockState state) {\n"
                            "        this.playSound(lookupSound(\"" + step + "\"), 0.2F, 1.0F);\n    }\n";
        }
        double pitch = 1.0;
        if (!ReadNumber(FieldText(*extras, "pitch", "1"), pitch, 0.5, 2.0)) return fail("needs a voice pitch of 0.5 to 2.");
        if (pitch != 1.0) soundMembers += "\n    @Override\n    public float getVoicePitch() {\n        return super.getVoicePitch() * " + Num(pitch) + ";\n    }\n";
        if (!soundMembers.empty())
            soundMembers = "\n    private static net.minecraft.sounds.SoundEvent lookupSound(String id) {\n"
                           "        return net.minecraft.core.registries.BuiltInRegistries.SOUND_EVENT.getValue(net.minecraft.resources.Identifier.parse(id));\n    }\n" + soundMembers;
        // A particle trail (client side, only while moving): the first particle drifts at body height, the rest at the hooves.
        const std::string trailText = FieldText(*extras, "trail");
        if (!trailText.empty())
        {
            std::string calls;
            int index = 0;
            for (const std::string& particle : Split(trailText, ','))
            {
                if (particle.empty()) continue;
                if (particle.find(':') == std::string::npos) return fail("has a trail particle that is not a namespaced id like minecraft:ash.");
                calls += index == 0 ? "            if (this.random.nextInt(2) == 0) {\n                this.trail(\"" + particle + "\", 0.6, 0.35, 0.012);\n            }\n"
                                    : "            if (this.random.nextInt(5) == 0) {\n                this.trail(\"" + particle + "\", 0.5, 0.05, 0.02);\n            }\n";
                ++index;
            }
            soundMembers += "\n    @Override\n    public void aiStep() {\n        super.aiStep();\n"
                            "        if (this.level().isClientSide() && this.getDeltaMovement().horizontalDistanceSqr() > 0.004) {\n" + calls + "        }\n    }\n"
                            "\n    private void trail(String id, double spread, double height, double rise) {\n"
                            "        net.minecraft.core.particles.ParticleType<?> type = net.minecraft.core.registries.BuiltInRegistries.PARTICLE_TYPE.getValue(net.minecraft.resources.Identifier.parse(id));\n"
                            "        if (type instanceof net.minecraft.core.particles.SimpleParticleType simple) {\n"
                            "            this.level().addParticle(simple, this.getRandomX(spread), this.getY() + height + this.random.nextDouble() * 0.5, this.getRandomZ(spread), 0.0, rise, 0.0);\n"
                            "        }\n    }\n";
        }
        onDeathId = FieldText(*extras, "on_death");
        if (!onDeathId.empty())
        {
            if (!IsId(onDeathId)) return fail("has an on_death creature id that is not lowercase letters, digits and '_'.");
            std::string constant = onDeathId;
            for (char& ch : constant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            soundMembers += "\n    @Override\n    public void die(net.minecraft.world.damagesource.DamageSource source) {\n        super.die(source);\n"
                            "        if (this.level() instanceof ServerLevel serverLevel) {\n"
                            "            " + Pascal(onDeathId) + " next = GeneratedCreatures." + constant + ".get().spawn(serverLevel, this.blockPosition(), net.minecraft.world.entity.EntitySpawnReason.TRIGGERED);\n"
                            "            if (next != null) {\n"
                            "                next.setYRot(this.getYRot());\n"
                            "                if (source.getEntity() instanceof Player player) {\n                    next.setTarget(player);\n                }\n"
                            "                serverLevel.sendParticles(net.minecraft.core.particles.ParticleTypes.ASH, this.getX(), this.getY() + 1.0, this.getZ(), 40, 0.7, 0.8, 0.7, 0.05);\n"
                            "            }\n        }\n    }\n";
        }
        double igniteSeconds = 0;
        if (!ReadNumber(FieldText(*extras, "ignite", "0"), igniteSeconds, 0, 60)) return fail("needs ignite of 0 to 60 seconds.");
        if (igniteSeconds > 0)
            soundMembers += "\n    @Override\n    public boolean doHurtTarget(ServerLevel level, net.minecraft.world.entity.Entity target) {\n"
                            "        boolean hit = super.doHurtTarget(level, target);\n"
                            "        if (hit) {\n            target.igniteForSeconds(" + Num(igniteSeconds) + ");\n        }\n        return hit;\n    }\n";
        // --- a boss: a boss bar, an enraged second phase, summoned adds and a ground slam ---
        const std::string bossColour = FieldText(*extras, "boss");
        if (!bossColour.empty())
        {
            std::string colour = bossColour;
            for (char& ch : colour) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            if (colour != "PINK" && colour != "BLUE" && colour != "RED" && colour != "GREEN" && colour != "YELLOW" && colour != "PURPLE" && colour != "WHITE")
                return fail("needs a boss bar colour of pink, blue, red, green, yellow, purple or white.");
            double phase2 = 0;
            if (!ReadNumber(FieldText(*extras, "phase2", "0"), phase2, 0, 95)) return fail("needs an enraged-below health percent of 0 to 95 (0 = no second phase).");
            std::string summonCall, slamCall;
            double summonCount = 0, summonSeconds = 0, slamRadius = 0, slamDamage = 0, slamSeconds = 0;
            const std::string summonText = FieldText(*extras, "summon");
            std::string summonConstant;
            if (!summonText.empty())
            {
                const auto parts = Split(summonText, ':');
                if (parts.size() != 3 || !IsId(parts[0]) || !ReadNumber(parts[1], summonCount, 1, 8) || summonCount != static_cast<int>(summonCount) || !ReadNumber(parts[2], summonSeconds, 3, 300))
                    return fail("needs summon like grave_ghoul:3:20 (a creature id, 1-8 at a time, every 3-300 seconds).");
                record.summonId = parts[0];
                summonConstant = parts[0];
                for (char& ch : summonConstant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            const std::string slamText = FieldText(*extras, "slam");
            if (!slamText.empty())
            {
                const auto parts = Split(slamText, ':');
                if (parts.size() != 3 || !ReadNumber(parts[0], slamRadius, 2, 24) || !ReadNumber(parts[1], slamDamage, 0, 100) || !ReadNumber(parts[2], slamSeconds, 3, 300))
                    return fail("needs slam like 7:8:12 (radius 2-24 blocks, damage, every 3-300 seconds).");
            }
            std::string code =
                "\n    // ---- boss ----\n"
                "    private final net.minecraft.server.level.ServerBossEvent bossEvent = new net.minecraft.server.level.ServerBossEvent(java.util.UUID.randomUUID(), this.getDisplayName(),\n"
                "            net.minecraft.world.BossEvent.BossBarColor." + colour + ", net.minecraft.world.BossEvent.BossBarOverlay.NOTCHED_10);\n"
                "    private boolean enraged;\n"
                "    private int summonTimer = 120;\n"
                "    private int slamTimer = 200;\n"
                "\n    @Override\n    public void startSeenByPlayer(ServerPlayer player) {\n        super.startSeenByPlayer(player);\n        this.bossEvent.addPlayer(player);\n    }\n"
                "\n    @Override\n    public void stopSeenByPlayer(ServerPlayer player) {\n        super.stopSeenByPlayer(player);\n        this.bossEvent.removePlayer(player);\n    }\n"
                "\n    @Override\n    protected void customServerAiStep(ServerLevel level) {\n"
                "        super.customServerAiStep(level);\n"
                "        this.bossEvent.setProgress(this.getHealth() / this.getMaxHealth());\n"
                "        net.minecraft.world.entity.LivingEntity victim = this.getTarget();\n";
            if (phase2 > 0)
                code += "        if (!this.enraged && this.getHealth() <= this.getMaxHealth() * " + Num(phase2 / 100.0) + ") {\n"
                        "            this.enraged = true;\n"
                        "            net.minecraft.world.entity.ai.attributes.AttributeInstance speed = this.getAttribute(Attributes.MOVEMENT_SPEED);\n"
                        "            if (speed != null) {\n                speed.setBaseValue(speed.getBaseValue() * 1.35);\n            }\n"
                        "            this.bossEvent.setColor(net.minecraft.world.BossEvent.BossBarColor.RED);\n"
                        "            level.sendParticles(ParticleTypes.LARGE_SMOKE, this.getX(), this.getY() + this.getBbHeight() * 0.5, this.getZ(), 60, this.getBbWidth() * 0.5, this.getBbHeight() * 0.4, this.getBbWidth() * 0.5, 0.05);\n"
                        "            this.playAmbientSound();\n"
                        "            this.summonTimer = 0;\n"
                        "        }\n";
            code += "        if (victim != null && victim.isAlive()) {\n";
            if (!summonText.empty())
                code += "            if (--this.summonTimer <= 0) {\n"
                        "                this.summonTimer = " + std::to_string(static_cast<int>(summonSeconds * 20)) + " / (this.enraged ? 2 : 1);\n"
                        "                for (int i = 0; i < " + std::to_string(static_cast<int>(summonCount)) + " + (this.enraged ? 1 : 0); i++) {\n"
                        "                    double angle = this.random.nextDouble() * Math.PI * 2.0;\n"
                        "                    double distance = 3.0 + this.random.nextDouble() * 3.0 + this.getBbWidth() * 0.5;\n"
                        "                    BlockPos at = BlockPos.containing(this.getX() + Math.cos(angle) * distance, this.getY(), this.getZ() + Math.sin(angle) * distance);\n"
                        "                    net.minecraft.world.entity.Mob add = GeneratedCreatures." + summonConstant + ".get().spawn(level, at, net.minecraft.world.entity.EntitySpawnReason.TRIGGERED);\n"
                        "                    if (add != null) {\n"
                        "                        add.setTarget(victim);\n"
                        "                        level.sendParticles(ParticleTypes.ASH, add.getX(), add.getY() + 0.8, add.getZ(), 24, 0.4, 0.6, 0.4, 0.04);\n"
                        "                    }\n"
                        "                }\n"
                        "            }\n";
            if (!slamText.empty())
                code += "            if (--this.slamTimer <= 0 && this.distanceToSqr(victim) < " + Num((slamRadius + 4) * (slamRadius + 4)) + ") {\n"
                        "                this.slamTimer = " + std::to_string(static_cast<int>(slamSeconds * 20)) + " / (this.enraged ? 2 : 1);\n"
                        "                for (Player player : level.getEntitiesOfClass(Player.class, this.getBoundingBox().inflate(" + Num(slamRadius) + ", 2.0, " + Num(slamRadius) + "))) {\n"
                        "                    if (player.isCreative() || player.isSpectator()) {\n                        continue;\n                    }\n"
                        "                    double dx = player.getX() - this.getX();\n"
                        "                    double dz = player.getZ() - this.getZ();\n"
                        "                    double length = Math.max(0.1, Math.sqrt(dx * dx + dz * dz));\n"
                        "                    player.hurtServer(level, this.damageSources().mobAttack(this), (float) " + Num(slamDamage) + ");\n"
                        "                    player.push(dx / length * 1.3, 0.55, dz / length * 1.3);\n"
                        "                    player.hurtMarked = true;\n"
                        "                }\n"
                        "                for (int i = 0; i < 40; i++) {\n"
                        "                    double angle = i * Math.PI * 2.0 / 40.0;\n"
                        "                    level.sendParticles(ParticleTypes.POOF, this.getX() + Math.cos(angle) * " + Num(slamRadius * 0.8) + ", this.getY() + 0.2, this.getZ() + Math.sin(angle) * " + Num(slamRadius * 0.8) + ", 1, 0.1, 0.05, 0.1, 0.02);\n"
                        "                }\n"
                        "                this.playSound(net.minecraft.sounds.SoundEvents.ANVIL_LAND, 1.4F, 0.5F);\n"
                        "            }\n";
            code += "        }\n    }\n";
            soundMembers += code;
        }
        const auto colours = Split(FieldText(*extras, "egg"), ',');
        if (!colours.empty() && !colours[0].empty())
        {
            if (colours.size() != 2 || colours[0].size() != 6 || colours[1].size() != 6) return fail("needs egg colours like 3a2a20,5be0d0 (two hex colours).");
            eggPrimary = static_cast<int>(std::strtoul(colours[0].c_str(), nullptr, 16));
            eggSecondary = static_cast<int>(std::strtoul(colours[1].c_str(), nullptr, 16));
            hasEgg = true;
            // 26.2 spawn eggs are plain flat items with their own 16x16 texture: draw an egg in the two colours.
            std::string raw;
            for (int y = 0; y < 16; ++y)
            {
                raw.push_back(0);
                for (int x = 0; x < 16; ++x)
                {
                    const double dx = (x - 7.5) / 4.6, dy = (y - 8.5) / 6.2;
                    const double distance = dx * dx + dy * dy;
                    uint32_t colour = 0;                                          // transparent outside the egg
                    if (distance <= 1.0)
                    {
                        const bool spot = ((x * 7 + y * 13) % 11 < 3) && distance < 0.8;
                        const int rgb = spot ? eggSecondary : eggPrimary;
                        colour = (static_cast<uint32_t>(rgb) << 8) | 0xffu;
                        if (distance > 0.72)                                       // a darker rim gives it an outline
                            colour = (((static_cast<uint32_t>(rgb) >> 1) & 0x7f7f7fu) << 8) | 0xffu;
                    }
                    raw.push_back(static_cast<char>((colour >> 24) & 0xff));
                    raw.push_back(static_cast<char>((colour >> 16) & 0xff));
                    raw.push_back(static_cast<char>((colour >> 8) & 0xff));
                    raw.push_back(static_cast<char>(colour & 0xff));
                }
            }
            result.files.push_back({"src/main/resources/assets/" + modId + "/textures/item/" + id + "_spawn_egg.png", EncodeRgbaPng(16, 16, raw), {}});
            using Obj = JsonValue::Object;
            result.files.push_back({"src/main/resources/assets/" + modId + "/models/item/" + id + "_spawn_egg.json",
                WriteJson(JsonValue(Obj{{"parent", "minecraft:item/generated"}, {"textures", Obj{{"layer0", modId + ":item/" + id + "_spawn_egg"}}}}), true) + "\n", {}});
            result.files.push_back({"src/main/resources/assets/" + modId + "/items/" + id + "_spawn_egg.json",
                WriteJson(JsonValue(Obj{{"model", Obj{{"type", "minecraft:model"}, {"model", modId + ":item/" + id + "_spawn_egg"}}}}), true) + "\n", {}});
        }
    }
    DriftConfig driftConfig;
    const DriftConfig* driftPtr = nullptr;
    if (behaviour == "drift" || behaviour == "perch")
    {
        double light = 16, hover = 0.6;
        if (extras)
        {
            if (!ReadNumber(FieldText(*extras, "avoid_light", "16"), light, 0, 16) || light != static_cast<int>(light)) return fail("needs avoid_light of 0 to 16 (16 = never retreats from light).");
            if (!ReadNumber(FieldText(*extras, "hover", "0.6"), hover, 0, 8)) return fail("needs a hover height of 0 to 8 blocks.");
            const std::string touchScore = FieldText(*extras, "touch_score");
            if (!touchScore.empty())
            {
                const auto colon = touchScore.rfind(':');
                double amount = 0;
                if (colon == std::string::npos || !IsId(touchScore.substr(0, colon)) || !ReadNumber(touchScore.substr(colon + 1), amount, -2000000000, 2000000000) || amount != static_cast<int>(amount))
                    return fail("needs touch_score like ac_sanity:-50000 (a scoreboard objective and a whole change).");
                driftConfig.hasScore = true;
                driftConfig.scoreObjective = touchScore.substr(0, colon);
                driftConfig.scoreAmount = static_cast<int>(amount);
            }
            const std::string touchEffect = FieldText(*extras, "touch_effect");
            if (!touchEffect.empty())
            {
                const auto parts = Split(touchEffect, ':');
                double seconds = 0, amplifier = 0;
                if (parts.size() != 4 || !ReadNumber(parts[2], seconds, 1, 600) || !ReadNumber(parts[3], amplifier, 0, 255))
                    return fail("needs touch_effect like minecraft:slowness:4:0 (effect, seconds, level).");
                driftConfig.hasEffect = true;
                driftConfig.effect = parts[0] + ":" + parts[1];
                driftConfig.effectSeconds = static_cast<int>(seconds);
                driftConfig.effectAmplifier = static_cast<int>(amplifier);
            }
        }
        driftConfig.lightLimit = static_cast<int>(light);
        driftConfig.hover = hover;
        driftPtr = &driftConfig;
    }
    NeutralConfig neutralConfig;
    const NeutralConfig* neutralPtr = nullptr;
    if (behaviour == "neutral")
    {
        if (extras)
        {
            for (const std::string& id2 : Split(FieldText(*extras, "provoke_blocks"), ','))
                if (!id2.empty()) neutralConfig.provoke.push_back(id2.find(':') == std::string::npos ? modId + ":" + id2 : id2);
            const std::string digText = FieldText(*extras, "dig");
            if (!digText.empty())
            {
                const auto digParts = Split(digText, ',');
                double cap = 4;
                if (digParts.size() != 4 || !ReadNumber(digParts[3], cap, 1, 64) || cap != static_cast<int>(cap))
                    return fail("needs dig like 'mound, headstone, cap, 4' (three block ids and how many graves it leaves nearby).");
                for (int i = 0; i < 3; ++i)
                    if (digParts[i].find(':') == std::string::npos) return fail("has a dig block that is not a namespaced id: " + digParts[i]);
                neutralConfig.dig = true;
                neutralConfig.mound = digParts[0];
                neutralConfig.stone = digParts[1];
                neutralConfig.cap = digParts[2];
                neutralConfig.maxNearby = static_cast<int>(cap);
            }
        }
        record.provokeBlocks = neutralConfig.provoke;
        neutralPtr = &neutralConfig;
    }
    BehaviorExtras moreConfig;
    const BehaviorExtras* morePtr = nullptr;
    if (behaviour == "lurk" || behaviour == "guard" || behaviour == "hunt" || behaviour == "perch")
    {
        double radius = 8, light = 16;
        if (extras)
        {
            if (!ReadNumber(FieldText(*extras, "trigger_radius", "8"), radius, 1, 64)) return fail("needs a trigger_radius of 1 to 64 blocks.");
            if (!ReadNumber(FieldText(*extras, "avoid_light", "16"), light, 0, 16) || light != static_cast<int>(light)) return fail("needs avoid_light of 0 to 16 (16 = never retreats from light).");
        }
        moreConfig.radius = radius;
        moreConfig.lightLimit = static_cast<int>(light);
        morePtr = &moreConfig;
    }
    record.loot = hasLoot;
    record.onDeath = onDeathId;
    record.egg = hasEgg;
    record.eggPrimary = eggPrimary;
    record.eggSecondary = eggSecondary;

    if (!partsText.empty())
    {
        const std::string boxClass = Pascal(id);
        if (!CompileBoxParts(block, partsText, modId, javaPackage, result, id, boxClass, fail)) return;
        std::string boxPackagePath = javaPackage;
        std::replace(boxPackagePath.begin(), boxPackagePath.end(), '.', '/');
        const std::map<std::string, std::string> boxCommon{{"ID", id}, {"MOD", modId}, {"PKG", javaPackage}, {"CLASS", boxClass}};
        WriteEntityAndRenderer(result, boxCommon, "src/main/java/" + boxPackagePath + "/", boxClass, behaviour, health, speed, damage, width, true, soundMembers, driftPtr, neutralPtr, morePtr);
        record.id = id;
        record.name = name;
        record.className = boxClass;
        record.width = width;
        record.height = height;
        return;
    }
    VoxelModel model;
    try { model = VoxelModel::Load(std::filesystem::u8path(modelPath)); }
    catch (const std::exception& error) { return fail(std::string("could not load its model: ") + error.what()); }
    // --- materials: "<group>|<material>" names give the group a voxel belongs to and the palette tile it is painted with ---
    std::vector<std::string> paletteOrder;
    std::map<std::string, uint32_t> paletteColour;
    std::set<std::string> groupsPresent;
    std::ostringstream csv;
    csv << "group,x,y,z,material\n";
    // The detail model is a second, finer voxel model (each voxel is half a unit); its groups are written with a "fine_" prefix.
    const auto readModel = [&](const VoxelModel& source, const std::string& prefix) -> bool
    {
        const VoxelBounds bounds = source.Bounds();
        if (bounds.empty) { fail("has an empty voxel model."); return false; }
        bool truncated = false;
        const auto voxels = source.QueryVoxels(bounds.min, bounds.max, static_cast<size_t>(source.VoxelCount()) + 1, truncated);
        std::map<uint16_t, std::pair<std::string, std::string>> materialNames;      // id -> group, material
        for (const auto& material : source.Materials())
        {
            const auto bar = material.name.find('|');
            if (bar == std::string::npos) continue;
            const std::string group = material.name.substr(0, bar), tile = material.name.substr(bar + 1);
            if (!IsId(group) || !IsId(tile)) { fail("has a material '" + material.name + "' that is not 'group|material' with lowercase ids."); return false; }
            materialNames[material.id] = {prefix + group, tile};
            if (!paletteColour.count(tile)) { paletteColour[tile] = material.rgba; paletteOrder.push_back(tile); }
        }
        for (const auto& voxel : voxels)
        {
            const auto found = materialNames.find(voxel.material);
            if (found == materialNames.end()) { fail("has a voxel painted with a material that is not 'group|material' (id " + std::to_string(voxel.material) + ")."); return false; }
            groupsPresent.insert(found->second.first);
            csv << found->second.first << ',' << voxel.position.x - source.Origin().x << ',' << voxel.position.y - source.Origin().y << ','
                << voxel.position.z - source.Origin().z << ',' << found->second.second << '\n';
        }
        return true;
    };
    if (!readModel(model, "")) return;
    const std::string detailPath = FieldText(block, "detail_model");
    if (!detailPath.empty())
    {
        try { if (!readModel(VoxelModel::Load(std::filesystem::u8path(detailPath)), "fine_")) return; }
        catch (const std::exception& error) { return fail(std::string("could not load its detail model: ") + error.what()); }
    }
    if (paletteOrder.empty()) return fail("has a model with no 'group|material' materials.");
    if (paletteOrder.size() > 16) return fail("uses more than 16 palette materials (the atlas holds 16 tiles).");

    // --- rig: name|parent|px,py,pz|group+group|role ; ... (pivots in voxel units, feet at y = 0, front toward -z) ---
    std::vector<RigPart> rig;
    std::set<std::string> rigNames;
    for (const std::string& entry : Split(FieldText(block, "rig"), ';'))
    {
        if (entry.empty()) continue;
        const auto cells = Split(entry, '|');
        if (cells.size() != 5) return fail("has a rig entry that is not 'name|parent|px,py,pz|groups|role': " + entry);
        RigPart part;
        part.name = cells[0];
        part.parent = cells[1];
        part.role = cells[4];
        const auto pivot = Split(cells[2], ',');
        if (!IsId(part.name) || pivot.size() != 3 || !ReadNumber(pivot[0], part.px, -512, 512) || !ReadNumber(pivot[1], part.py, -512, 512) || !ReadNumber(pivot[2], part.pz, -512, 512))
            return fail("has a rig entry with a bad name or pivot: " + entry);
        if (!Roles().count(part.role)) return fail("has a rig role '" + part.role + "' that is not body, head, arm_l, arm_r, forearm_l, forearm_r, hand_l, hand_r, leg_l, leg_r, sway, head_low or static.");
        for (const std::string& group : Split(cells[3], '+')) if (!group.empty()) part.groups.push_back(group);
        if (!rigNames.insert(part.name).second) return fail("repeats the rig part '" + part.name + "'.");
        if (part.parent != "-" && !rigNames.count(part.parent)) return fail("has a rig part '" + part.name + "' whose parent '" + part.parent + "' is not listed before it.");
        rig.push_back(std::move(part));
    }
    if (rig.empty() || rig.front().parent != "-") return fail("needs a rig whose first part has the parent '-' (the root).");
    for (size_t i = 1; i < rig.size(); ++i) if (rig[i].parent == "-") return fail("has more than one rig root.");

    // Cross-check the model against the rig: a group nobody claims would be invisible, a pattern that matches nothing is a typo.
    for (const std::string& group : groupsPresent)
    {
        const bool claimed = std::any_of(rig.begin(), rig.end(), [&](const RigPart& part) {
            return std::any_of(part.groups.begin(), part.groups.end(), [&](const std::string& pattern) { return GroupMatches(pattern, group); }); });
        if (!claimed) return fail("has a voxel group '" + group + "' that no rig part draws, so it would be invisible.");
    }
    for (const RigPart& part : rig)
        for (const std::string& pattern : part.groups)
        {
            const bool any = std::any_of(groupsPresent.begin(), groupsPresent.end(), [&](const std::string& group) { return GroupMatches(pattern, group); });
            if (!any) return fail("has a rig part '" + part.name + "' naming the group '" + pattern + "', which the model does not contain.");
        }

    // --- files ---
    const std::string clazz = Pascal(id);
    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    const std::string javaRoot = "src/main/java/" + packagePath + "/";
    const std::string assets = "src/main/resources/assets/" + modId + "/";
    const std::map<std::string, std::string> common{{"ID", id}, {"MOD", modId}, {"PKG", javaPackage}, {"CLASS", clazz}};

    result.files.push_back({assets + "models/entity/" + id + "_voxels.csv", csv.str(), {}});

    // Atlas: one flat 32x32 tile per palette material (with a faint grain), laid out four to a row.
    std::string raw;
    uint32_t state = 7;
    for (int y = 0; y < 128; ++y)
    {
        raw.push_back(0);
        for (int x = 0; x < 128; ++x)
        {
            const size_t tile = static_cast<size_t>((y / 32) * 4 + x / 32);
            const uint32_t colour = tile < paletteOrder.size() ? paletteColour[paletteOrder[tile]] : 0x00000000u;
            state = state * 1664525u + 1013904223u;
            const int shift = tile < paletteOrder.size() ? static_cast<int>((state >> 24) % 9) - 4 : 0;
            for (int shiftBits : {24, 16, 8})
                raw.push_back(static_cast<char>(std::clamp(static_cast<int>((colour >> shiftBits) & 0xff) + shift, 0, 255)));
            raw.push_back(static_cast<char>(colour & 0xff));
        }
    }
    result.files.push_back({assets + "textures/entity/" + id + ".png", EncodeRgbaPng(128, 128, raw), {}});

    // Model
    std::ostringstream fields, bind, build, anim, materials;
    for (const RigPart& part : rig) fields << "    private final ModelPart p_" << part.name << ";\n";
    for (const RigPart& part : rig)
    {
        if (part.parent == "-") bind << "        this.p_" << part.name << " = root.getChild(\"" << part.name << "\");\n";
        else bind << "        this.p_" << part.name << " = this.p_" << part.parent << ".getChild(\"" << part.name << "\");\n";
    }
    for (const RigPart& part : rig)
    {
        const RigPart* parent = nullptr;
        for (const RigPart& other : rig) if (other.name == part.parent) parent = &other;
        // A part's pose offset is its pivot's position relative to its parent's pivot (model y runs down, voxel y runs up).
        double ox = part.px, oy = 24.0 - part.py, oz = part.pz;
        if (parent) { ox = part.px - parent->px; oy = parent->py - part.py; oz = part.pz - parent->pz; }
        build << "        PartDefinition d_" << part.name << " = " << (parent ? "d_" + parent->name : std::string("root")) << ".addOrReplaceChild(\""
              << part.name << "\", CubeListBuilder.create(), PartPose.offset(" << Num(ox) << ", " << Num(oy) << ", " << Num(oz) << "));\n"
              << "        addVoxelGroups(d_" << part.name << ", new String[] {";
        for (size_t i = 0; i < part.groups.size(); ++i) build << (i ? ", " : "") << '"' << part.groups[i] << '"';
        build << "}, voxels, " << Num(part.px) << ", " << Num(part.py) << ", " << Num(part.pz) << ");\n";
        anim << AnimationFor(part);
    }
    for (size_t i = 0; i < paletteOrder.size(); ++i)
    {
        std::string constant = paletteOrder[i];
        for (char& c : constant) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        materials << (i ? ",\n" : "") << "        " << constant << "(\"" << paletteOrder[i] << "\", " << (i % 4) * 32 << ", " << (i / 4) * 32 << ")";
    }
    auto modelValues = common;
    modelValues["FIELDS"] = fields.str();
    modelValues["BIND"] = bind.str();
    modelValues["BUILD"] = build.str();
    modelValues["ANIM"] = anim.str();
    modelValues["MATERIALS"] = materials.str();
    result.files.push_back({javaRoot + clazz + "Model.java", Fill(ModelTemplate, modelValues), {}});

    WriteEntityAndRenderer(result, common, javaRoot, clazz, behaviour, health, speed, damage, width, false, soundMembers, driftPtr, neutralPtr, morePtr);

    record.id = id;
    record.name = name;
    record.className = clazz;
    record.width = width;
    record.height = height;
}

void EmitCreatureRegistry(const std::vector<CreatureRecord>& creatures, const std::string& modId, const std::string& javaPackage, ModCompileResult& result)
{
    if (creatures.empty()) return;
    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    const std::string javaRoot = "src/main/java/" + packagePath + "/";

    std::ostringstream server;
    server << "// Generated by AbsensCraft from define.creature blocks. Edit the procedure, not this file.\n"
           << "package " << javaPackage << ";\n\n"
           << "import net.minecraft.world.entity.EntityType;\n"
           << "import net.minecraft.world.entity.MobCategory;\n"
           << "import net.neoforged.bus.api.IEventBus;\n"
           << "import net.neoforged.neoforge.common.NeoForge;\n"
           << "import net.neoforged.neoforge.event.entity.EntityAttributeCreationEvent;\n"
           << "import net.neoforged.neoforge.event.level.block.BreakBlockEvent;\n"
           << "import net.minecraft.world.item.CreativeModeTabs;\n"
           << "import net.minecraft.world.item.SpawnEggItem;\n"
           << "import net.neoforged.neoforge.event.BuildCreativeModeTabContentsEvent;\n"
           << "import net.neoforged.neoforge.registries.DeferredHolder;\n"
           << "import net.neoforged.neoforge.registries.DeferredItem;\n"
           << "import net.neoforged.neoforge.registries.DeferredRegister;\n\n"
           << "public final class GeneratedCreatures {\n"
           << "    private GeneratedCreatures() {}\n\n"
           << "    private static final DeferredRegister.Entities ENTITY_TYPES = DeferredRegister.createEntities(\"" << modId << "\");\n"
           << "    private static final DeferredRegister.Items EGGS = DeferredRegister.createItems(\"" << modId << "\");\n\n";
    for (const auto& c : creatures)
    {
        std::string constant = c.id;
        for (char& ch : constant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        server << "    public static final DeferredHolder<EntityType<?>, EntityType<" << c.className << ">> " << constant << " = ENTITY_TYPES.registerEntityType(\n"
               << "            \"" << c.id << "\", " << c.className << "::new, MobCategory.MONSTER,\n"
               << "            builder -> builder.sized(" << Num(c.width) << ", " << Num(c.height) << ").clientTrackingRange(8).notInPeaceful()" << (c.loot ? "" : ".noLootTable()") << ");\n";
    }
    for (const auto& c : creatures)
    {
        if (!c.egg) continue;
        std::string constant = c.id;
        for (char& ch : constant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        server << "    public static final DeferredItem<SpawnEggItem> " << constant << "_SPAWN_EGG = EGGS.registerItem(\"" << c.id
               << "_spawn_egg\",\n            props -> new SpawnEggItem(props.spawnEgg(" << constant << ".get())));\n";
    }
    server << "\n    public static void register(IEventBus modBus) {\n"
           << "        ENTITY_TYPES.register(modBus);\n"
           << "        EGGS.register(modBus);\n";
    for (const auto& c : creatures)
        if (!c.provokeBlocks.empty()) server << "        NeoForge.EVENT_BUS.addListener(BreakBlockEvent.class, " << c.className << "::onBreak);\n";
    server << ""
           << "        modBus.addListener(BuildCreativeModeTabContentsEvent.class, event -> {\n"
           << "            if (event.getTabKey().equals(CreativeModeTabs.SPAWN_EGGS)) {\n";
    for (const auto& c : creatures)
    {
        if (!c.egg) continue;
        std::string constant = c.id;
        for (char& ch : constant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        server << "                event.accept(" << constant << "_SPAWN_EGG.get());\n";
    }
    server << "            }\n        });\n"
           << "        modBus.addListener(EntityAttributeCreationEvent.class, event -> {\n";
    for (const auto& c : creatures)
    {
        std::string constant = c.id;
        for (char& ch : constant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        server << "            event.put(" << constant << ".get(), " << c.className << ".createAttributes().build());\n";
    }
    server << "        });\n    }\n}\n";
    result.files.push_back({javaRoot + "GeneratedCreatures.java", server.str(), {}});

    std::ostringstream client;
    client << "// Generated by AbsensCraft from define.creature blocks. Client only; the entry point calls it on the client dist.\n"
           << "package " << javaPackage << ";\n\n"
           << "import net.neoforged.bus.api.IEventBus;\n"
           << "import net.neoforged.neoforge.client.event.EntityRenderersEvent;\n\n"
           << "public final class GeneratedCreaturesClient {\n"
           << "    private GeneratedCreaturesClient() {}\n\n"
           << "    public static void register(IEventBus modBus) {\n"
           << "        modBus.addListener(EntityRenderersEvent.RegisterLayerDefinitions.class, event -> {\n";
    for (const auto& c : creatures) client << "            event.registerLayerDefinition(" << c.className << "Model.LAYER, " << c.className << "Model::createBodyLayer);\n";
    client << "        });\n        modBus.addListener(EntityRenderersEvent.RegisterRenderers.class, event -> {\n";
    for (const auto& c : creatures)
    {
        std::string constant = c.id;
        for (char& ch : constant) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        client << "            event.registerEntityRenderer(GeneratedCreatures." << constant << ".get(), " << c.className << "Renderer::new);\n";
    }
    client << "        });\n    }\n}\n";
    result.files.push_back({javaRoot + "GeneratedCreaturesClient.java", client.str(), {}});
}

void CompileSpawner(const ProcedureBlock& block, const std::string& modId, ModCompileResult& result, SpawnerRecord& record)
{
    const std::string creature = FieldText(block, "creature");
    const std::string where = "Spawner " + block.id + " (" + creature + ")";
    const auto fail = [&](const std::string& message) { result.errors.push_back(where + " " + message); };
    if (!IsId(creature)) return fail("needs the id of a creature defined in this procedure.");
    record.creature = creature;
    for (std::string item : Split(FieldText(block, "blocks"), ','))
    {
        if (item.empty()) continue;
        record.blocks.push_back(item.find(':') == std::string::npos ? modId + ":" + item : item);
    }
    if (record.blocks.empty()) return fail("needs at least one block that triggers it (a comma-separated list).");
    const std::string place = FieldText(block, "place", "near");
    if (place != "near" && place != "at") return fail("has an unsupported place (use near or at).");
    record.atBlock = place == "at";
    double chance = 1, depth = 0, light = 15, cooldown = 0, nearby = 4;
    if (!ReadNumber(FieldText(block, "chance", "1"), chance, 1, 100000) || chance != static_cast<int>(chance)) return fail("needs a whole chance of 1 (always) to 100000 (1 in N).");
    if (!ReadNumber(FieldText(block, "depth", "0"), depth, 0, 400) || depth != static_cast<int>(depth)) return fail("needs a whole depth of 0 to 400 blocks below the surface.");
    if (!ReadNumber(FieldText(block, "light", "15"), light, 0, 15) || light != static_cast<int>(light)) return fail("needs a whole maximum light of 0 to 15.");
    if (!ReadNumber(FieldText(block, "cooldown", "0"), cooldown, 0, 86400)) return fail("needs a cooldown of 0 to 86400 seconds.");
    if (!ReadNumber(FieldText(block, "nearby", "4"), nearby, 1, 64) || nearby != static_cast<int>(nearby)) return fail("needs a whole nearby limit of 1 to 64.");
    record.chance = static_cast<int>(chance);
    record.depth = static_cast<int>(depth);
    record.light = static_cast<int>(light);
    record.cooldownTicks = static_cast<int>(cooldown * 20);
    record.nearby = static_cast<int>(nearby);
    record.dimension = FieldText(block, "dimension");
    if (!record.dimension.empty() && record.dimension.find(':') == std::string::npos) record.dimension = modId + ":" + record.dimension;
}

void EmitSpawners(const std::vector<SpawnerRecord>& spawners, const std::vector<CreatureRecord>& creatures, const std::string& javaPackage, ModCompileResult& result)
{
    if (spawners.empty()) return;
    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    std::ostringstream java;
    java << "// Generated by AbsensCraft from define.spawner blocks. Edit the procedure, not this file.\n"
         << "package " << javaPackage << ";\n\n"
         << "import java.util.HashMap;\nimport java.util.List;\nimport java.util.Map;\n\n"
         << "import net.minecraft.core.BlockPos;\nimport net.minecraft.core.Direction;\n"
         << "import net.minecraft.core.particles.BlockParticleOption;\nimport net.minecraft.core.particles.ParticleTypes;\n"
         << "import net.minecraft.core.registries.BuiltInRegistries;\nimport net.minecraft.core.registries.Registries;\n"
         << "import net.minecraft.resources.Identifier;\nimport net.minecraft.resources.ResourceKey;\n"
         << "import net.minecraft.server.level.ServerLevel;\nimport net.minecraft.server.level.ServerPlayer;\n"
         << "import net.minecraft.world.entity.EntitySpawnReason;\nimport net.minecraft.world.entity.EntityType;\nimport net.minecraft.world.entity.Mob;\n"
         << "import net.minecraft.world.level.Level;\nimport net.minecraft.world.level.block.state.BlockState;\nimport net.minecraft.world.level.levelgen.Heightmap;\n"
         << "import net.neoforged.neoforge.common.NeoForge;\nimport net.neoforged.neoforge.event.level.block.BreakBlockEvent;\n\n"
         << "public final class GeneratedSpawners {\n"
         << "    private GeneratedSpawners() {}\n\n"
         << "    private static final Map<String, Long> COOLDOWNS = new HashMap<>();\n"
         << "    private static final int[][] NEAR_OFFSETS = {\n"
         << "            {2, 0}, {-2, 0}, {0, 2}, {0, -2}, {3, 1}, {-3, 1}, {3, -1}, {-3, -1}, {1, 3}, {-1, 3}, {1, -3}, {-1, -3}\n"
         << "    };\n\n"
         << "    public static void register() {\n"
         << "        NeoForge.EVENT_BUS.addListener(BreakBlockEvent.class, GeneratedSpawners::onBreak);\n"
         << "    }\n\n"
         << "    private static void onBreak(BreakBlockEvent event) {\n"
         << "        if (!(event.getPlayer() instanceof ServerPlayer player) || event.isCanceled()) {\n            return;\n        }\n"
         << "        if (!(event.getLevel() instanceof ServerLevel level)) {\n            return;\n        }\n"
         << "        BlockState state = event.getState();\n"
         << "        String id = BuiltInRegistries.BLOCK.getKey(state.getBlock()).toString();\n"
         << "        BlockPos pos = event.getPos();\n";
    for (size_t i = 0; i < spawners.size(); ++i)
    {
        const SpawnerRecord& rule = spawners[i];
        std::string constant = rule.creature;
        for (char& c : constant) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const auto found = std::find_if(creatures.begin(), creatures.end(), [&](const CreatureRecord& c) { return c.id == rule.creature; });
        const std::string clazz = found == creatures.end() ? rule.creature : found->className;
        java << "        if (List.of(";
        for (size_t b = 0; b < rule.blocks.size(); ++b) java << (b ? ", " : "") << '"' << rule.blocks[b] << '"';
        java << ").contains(id)) {\n"
             << "            spawn(level, player, state, pos, GeneratedCreatures." << constant << ".get(), " << clazz << ".class, \"rule" << i << "\", "
             << (rule.atBlock ? "true" : "false") << ", " << rule.chance << ", " << rule.depth << ", " << rule.light << ", \"" << rule.dimension << "\", "
             << rule.cooldownTicks << "L, " << rule.nearby << ");\n        }\n";
    }
    java << R"JAVA(    }

    private static <T extends Mob> void spawn(ServerLevel level, ServerPlayer player, BlockState state, BlockPos pos, EntityType<T> type, Class<T> creature,
                                              String key, boolean atBlock, int chance, int depth, int maxLight, String dimension, long cooldown, int nearby) {
        if (!dimension.isEmpty()) {
            String[] parts = dimension.split(":", 2);
            if (!level.dimension().equals(ResourceKey.create(Registries.DIMENSION, Identifier.fromNamespaceAndPath(parts[0], parts[1])))) {
                return;
            }
        }
        if (depth > 0) {
            int surface = level.getHeight(Heightmap.Types.MOTION_BLOCKING_NO_LEAVES, pos.getX(), pos.getZ());
            if (surface - pos.getY() < depth) {
                return;
            }
        }
        if (maxLight < 15 && level.getMaxLocalRawBrightness(pos) > maxLight) {
            return;
        }
        long now = level.getGameTime();
        String cooldownKey = player.getUUID() + key;
        if (cooldown > 0 && now < COOLDOWNS.getOrDefault(cooldownKey, 0L)) {
            return;
        }
        if (chance > 1 && level.getRandom().nextInt(chance) != 0) {
            return;
        }
        if (level.getEntitiesOfClass(creature, player.getBoundingBox().inflate(32.0)).size() >= nearby) {
            return;
        }
        BlockPos spawnPos = null;
        if (atBlock) {
            for (int dy = 0; dy <= 3 && spawnPos == null; dy++) {
                if (hasRoom(level, pos.above(dy))) {
                    spawnPos = pos.above(dy);
                }
            }
        } else {
            for (int[] offset : NEAR_OFFSETS) {
                for (int dy = -1; dy <= 1 && spawnPos == null; dy++) {
                    BlockPos candidate = pos.offset(offset[0], dy, offset[1]);
                    if (hasRoom(level, candidate)) {
                        spawnPos = candidate;
                    }
                }
                if (spawnPos != null) {
                    break;
                }
            }
        }
        if (spawnPos == null) {
            return;
        }
        T spawned = type.spawn(level, spawnPos, EntitySpawnReason.TRIGGERED);
        if (spawned == null) {
            return;
        }
        spawned.setTarget(player);
        if (cooldown > 0) {
            COOLDOWNS.put(cooldownKey, now + cooldown);
        }
        if (!state.isAir()) {
            level.sendParticles(new BlockParticleOption(ParticleTypes.BLOCK, state), spawnPos.getX() + 0.5, spawnPos.getY() + 0.2, spawnPos.getZ() + 0.5,
                    30, 0.4, 0.2, 0.4, 0.05);
        }
    }

    private static boolean hasRoom(Level level, BlockPos pos) {
        BlockState floor = level.getBlockState(pos.below());
        return floor.isFaceSturdy(level, pos.below(), Direction.UP)
                && level.getBlockState(pos).isAir()
                && level.getBlockState(pos.above()).isAir()
                && level.getBlockState(pos.above(2)).isAir();
    }
}
)JAVA";
    result.files.push_back({"src/main/java/" + packagePath + "/GeneratedSpawners.java", java.str(), {}});
}

void CompileRitual(const ProcedureBlock& block, const std::string& modId, ModCompileResult& result, RitualRecord& record)
{
    const std::string creature = FieldText(block, "creature");
    const std::string where = "Ritual " + block.id + " (" + (creature.empty() ? FieldText(block, "replace") : creature) + ")";
    const auto fail = [&](const std::string& message) { result.errors.push_back(where + " " + message); };
    record.replace = FieldText(block, "replace");
    if (!record.replace.empty() && record.replace.find(':') == std::string::npos) record.replace = modId + ":" + record.replace;
    if (creature.empty() && record.replace.empty()) return fail("needs a creature to summon, a block to turn the target into, or both.");
    if (!creature.empty() && !IsId(creature)) return fail("needs the id of a creature defined in this procedure.");
    record.creature = creature;
    record.item = FieldText(block, "item");
    if (record.item.empty()) return fail("needs the item that is used.");
    if (record.item.find(':') == std::string::npos) record.item = modId + ":" + record.item;
    for (const std::string& item : Split(FieldText(block, "blocks"), ','))
        if (!item.empty()) record.blocks.push_back(item.find(':') == std::string::npos ? modId + ":" + item : item);
    if (record.blocks.empty()) return fail("needs at least one block it is used on.");
    double consume = 0, cooldown = 300, nearby = 1;
    if (!ReadNumber(FieldText(block, "consume", "0"), consume, 0, 1) || consume != static_cast<int>(consume)) return fail("needs consume of 0 (keep the item) or 1 (spend one).");
    if (!ReadNumber(FieldText(block, "cooldown", "300"), cooldown, 0, 86400)) return fail("needs a cooldown of 0 to 86400 seconds.");
    if (!ReadNumber(FieldText(block, "nearby", "1"), nearby, 1, 64) || nearby != static_cast<int>(nearby)) return fail("needs a whole nearby limit of 1 to 64.");
    record.consume = consume != 0;
    record.cooldownTicks = static_cast<int>(cooldown * 20);
    record.nearby = static_cast<int>(nearby);
    record.message = FieldText(block, "message");
}

void EmitRituals(const std::vector<RitualRecord>& rituals, const std::vector<CreatureRecord>& creatures, const std::string& javaPackage, ModCompileResult& result)
{
    if (rituals.empty()) return;
    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    std::ostringstream java;
    java << "// Generated by AbsensCraft from define.ritual blocks. Edit the procedure, not this file.\n"
         << "package " << javaPackage << ";\n\n"
         << "import java.util.HashMap;\nimport java.util.List;\nimport java.util.Map;\n\n"
         << "import net.minecraft.core.BlockPos;\nimport net.minecraft.core.Direction;\n"
         << "import net.minecraft.core.particles.ParticleTypes;\nimport net.minecraft.core.registries.BuiltInRegistries;\n"
         << "import net.minecraft.network.chat.Component;\nimport net.minecraft.server.level.ServerLevel;\nimport net.minecraft.server.level.ServerPlayer;\n"
         << "import net.minecraft.world.InteractionHand;\nimport net.minecraft.world.entity.EntitySpawnReason;\nimport net.minecraft.world.entity.EntityType;\nimport net.minecraft.world.entity.Mob;\n"
         << "import net.minecraft.world.item.ItemStack;\nimport net.minecraft.world.level.Level;\nimport net.minecraft.world.level.block.state.BlockState;\n"
         << "import net.neoforged.neoforge.common.NeoForge;\nimport net.neoforged.neoforge.event.entity.player.PlayerInteractEvent;\n\n"
         << "public final class GeneratedRituals {\n"
         << "    private GeneratedRituals() {}\n\n"
         << "    private static final Map<String, Long> COOLDOWNS = new HashMap<>();\n"
         << "    private static final int[][] NEAR_OFFSETS = {\n"
         << "            {2, 0}, {-2, 0}, {0, 2}, {0, -2}, {3, 1}, {-3, 1}, {3, -1}, {-3, -1}, {1, 3}, {-1, 3}, {1, -3}, {-1, -3}\n"
         << "    };\n\n"
         << "    public static void register() {\n"
         << "        NeoForge.EVENT_BUS.addListener(PlayerInteractEvent.RightClickBlock.class, GeneratedRituals::onUse);\n"
         << "    }\n\n"
         << "    private static void onUse(PlayerInteractEvent.RightClickBlock event) {\n"
         << "        if (event.getHand() != InteractionHand.MAIN_HAND || !(event.getEntity() instanceof ServerPlayer player) || !(event.getLevel() instanceof ServerLevel level)) {\n            return;\n        }\n"
         << "        ItemStack stack = event.getItemStack();\n"
         << "        String itemId = BuiltInRegistries.ITEM.getKey(stack.getItem()).toString();\n"
         << "        BlockPos pos = event.getPos();\n"
         << "        String blockId = BuiltInRegistries.BLOCK.getKey(level.getBlockState(pos).getBlock()).toString();\n";
    for (size_t i = 0; i < rituals.size(); ++i)
    {
        const RitualRecord& rule = rituals[i];
        std::string constant = rule.creature;
        for (char& c : constant) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const auto found = std::find_if(creatures.begin(), creatures.end(), [&](const CreatureRecord& c) { return c.id == rule.creature; });
        const std::string clazz = found == creatures.end() ? rule.creature : found->className;
        java << "        if (itemId.equals(\"" << rule.item << "\") && List.of(";
        for (size_t b = 0; b < rule.blocks.size(); ++b) java << (b ? ", " : "") << '"' << rule.blocks[b] << '"';
        java << ").contains(blockId)) {\n";
        if (rule.creature.empty())
        {
            java << "            if (transform(level, player, stack, pos, \"ritual" << i << "\", " << (rule.consume ? "true" : "false") << ", " << rule.cooldownTicks << "L, \"" << rule.replace << "\", "
                 << WriteJson(JsonValue(rule.message)) << ")) {\n"
                 << "                event.setCanceled(true);\n            }\n            return;\n        }\n";
            continue;
        }
        java << "            if (perform(level, player, stack, pos, GeneratedCreatures." << constant << ".get(), " << clazz << ".class, \"ritual" << i << "\", "
             << (rule.consume ? "true" : "false") << ", " << rule.cooldownTicks << "L, " << rule.nearby << ", " << WriteJson(JsonValue(rule.message)) << ")) {\n"
             << "                event.setCanceled(true);\n            }\n            return;\n        }\n";
    }
    java << R"JAVA(    }

    private static <T extends Mob> boolean perform(ServerLevel level, ServerPlayer player, ItemStack stack, BlockPos pos, EntityType<T> type, Class<T> creature,
                                                   String key, boolean consume, long cooldown, int nearby, String message) {
        long now = level.getGameTime();
        String cooldownKey = player.getUUID() + key;
        if (cooldown > 0 && now < COOLDOWNS.getOrDefault(cooldownKey, 0L)) {
            return false;
        }
        if (level.getEntitiesOfClass(creature, player.getBoundingBox().inflate(40.0)).size() >= nearby) {
            return false;
        }
        BlockPos spawnPos = null;
        for (int[] offset : NEAR_OFFSETS) {
            for (int dy = -1; dy <= 1 && spawnPos == null; dy++) {
                BlockPos candidate = pos.offset(offset[0], dy, offset[1]);
                if (hasRoom(level, candidate)) {
                    spawnPos = candidate;
                }
            }
            if (spawnPos != null) {
                break;
            }
        }
        if (spawnPos == null || type.spawn(level, spawnPos, EntitySpawnReason.TRIGGERED) == null) {
            return false;
        }
        if (consume) {
            stack.shrink(1);
        }
        if (cooldown > 0) {
            COOLDOWNS.put(cooldownKey, now + cooldown);
        }
        if (!message.isEmpty()) {
            player.sendOverlayMessage(Component.literal(message));
        }
        level.sendParticles(ParticleTypes.SOUL, pos.getX() + 0.5, pos.getY() + 1.0, pos.getZ() + 0.5, 18, 0.4, 0.5, 0.4, 0.02);
        return true;
    }

    /** A ritual that only changes the block it is used on (an ash seal laid on a grave). */
    private static boolean transform(ServerLevel level, ServerPlayer player, ItemStack stack, BlockPos pos, String key, boolean consume, long cooldown, String replacement, String message) {
        long now = level.getGameTime();
        String cooldownKey = player.getUUID() + key;
        if (cooldown > 0 && now < COOLDOWNS.getOrDefault(cooldownKey, 0L)) {
            return false;
        }
        level.setBlock(pos, BuiltInRegistries.BLOCK.getValue(net.minecraft.resources.Identifier.parse(replacement)).defaultBlockState(), 3);
        if (consume) {
            stack.shrink(1);
        }
        if (cooldown > 0) {
            COOLDOWNS.put(cooldownKey, now + cooldown);
        }
        if (!message.isEmpty()) {
            player.sendOverlayMessage(Component.literal(message));
        }
        level.sendParticles(ParticleTypes.ASH, pos.getX() + 0.5, pos.getY() + 1.0, pos.getZ() + 0.5, 30, 0.4, 0.3, 0.4, 0.02);
        return true;
    }

    private static boolean hasRoom(Level level, BlockPos pos) {
        BlockState floor = level.getBlockState(pos.below());
        return floor.isFaceSturdy(level, pos.below(), Direction.UP)
                && level.getBlockState(pos).isAir()
                && level.getBlockState(pos.above()).isAir()
                && level.getBlockState(pos.above(2)).isAir();
    }
}
)JAVA";
    result.files.push_back({"src/main/java/" + packagePath + "/GeneratedRituals.java", java.str(), {}});
}

void CompileGate(const ProcedureBlock& block, const std::string& modId, ModCompileResult& result, GateRecord& record)
{
    const std::string where = "Gate " + block.id + " (" + FieldText(block, "block") + ")";
    const auto fail = [&](const std::string& message) { result.errors.push_back(where + " " + message); };
    record.block = FieldText(block, "block");
    if (record.block.empty()) return fail("needs the block that is used.");
    if (record.block.find(':') == std::string::npos) record.block = modId + ":" + record.block;
    record.item = FieldText(block, "item");
    if (!record.item.empty() && record.item.find(':') == std::string::npos) record.item = modId + ":" + record.item;
    record.realm = FieldText(block, "realm");
    if (record.realm.empty()) return fail("needs the realm (a dimension id) it leads to.");
    if (record.realm.find(':') == std::string::npos) record.realm = modId + ":" + record.realm;
    record.messageIn = FieldText(block, "message_in", "The stone hums, and the world slips sideways.");
    record.messageOut = FieldText(block, "message_out", "You step back into the living world.");
}

void EmitGates(const std::vector<GateRecord>& gates, const std::string& javaPackage, ModCompileResult& result)
{
    if (gates.empty()) return;
    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    std::ostringstream java;
    java << "// Generated by AbsensCraft from define.gate blocks. Edit the procedure, not this file.\n"
         << "package " << javaPackage << ";\n\n"
         << "import java.util.HashMap;\nimport java.util.Map;\n\n"
         << "import net.minecraft.commands.CommandSourceStack;\n"
         << "import net.minecraft.core.particles.ParticleTypes;\nimport net.minecraft.core.registries.BuiltInRegistries;\nimport net.minecraft.core.registries.Registries;\n"
         << "import net.minecraft.network.chat.Component;\nimport net.minecraft.resources.Identifier;\nimport net.minecraft.resources.ResourceKey;\n"
         << "import net.minecraft.server.level.ServerLevel;\nimport net.minecraft.server.level.ServerPlayer;\nimport net.minecraft.world.InteractionHand;\nimport net.minecraft.world.level.Level;\n"
         << "import net.neoforged.neoforge.common.NeoForge;\nimport net.neoforged.neoforge.event.entity.player.PlayerInteractEvent;\n\n"
         << "public final class GeneratedGates {\n"
         << "    private GeneratedGates() {}\n\n"
         << "    private static final Map<String, Long> COOLDOWNS = new HashMap<>();\n\n"
         << "    public static void register() {\n"
         << "        NeoForge.EVENT_BUS.addListener(PlayerInteractEvent.RightClickBlock.class, GeneratedGates::onUse);\n"
         << "    }\n\n"
         << "    private static void onUse(PlayerInteractEvent.RightClickBlock event) {\n"
         << "        if (event.getHand() != InteractionHand.MAIN_HAND || !(event.getEntity() instanceof ServerPlayer player) || !(event.getLevel() instanceof ServerLevel level)) {\n            return;\n        }\n"
         << "        String blockId = BuiltInRegistries.BLOCK.getKey(level.getBlockState(event.getPos()).getBlock()).toString();\n"
         << "        String heldId = BuiltInRegistries.ITEM.getKey(player.getMainHandItem().getItem()).toString();\n";
    for (const GateRecord& gate : gates)
        java << "        if (blockId.equals(\"" << gate.block << "\")) {\n"
             << "            travel(level, player, \"" << gate.realm << "\", \"" << gate.item << "\", heldId, " << WriteJson(JsonValue(gate.messageIn)) << ", " << WriteJson(JsonValue(gate.messageOut)) << ");\n"
             << "            event.setCanceled(true);\n            return;\n        }\n";
    java << R"JAVA(    }

    /** From the overworld into the realm, or from the realm back out, landing on the surface at the same coordinates. */
    private static void travel(ServerLevel level, ServerPlayer player, String realm, String needItem, String heldId, String messageIn, String messageOut) {
        if (!needItem.isEmpty() && !needItem.equals(heldId)) {
            player.sendOverlayMessage(Component.literal("The stone is cold. It is waiting for something."));
            return;
        }
        long now = level.getGameTime();
        String key = player.getUUID().toString();
        if (now < COOLDOWNS.getOrDefault(key, 0L)) {
            return;
        }
        COOLDOWNS.put(key, now + 100L);
        String[] parts = realm.split(":", 2);
        boolean inRealm = level.dimension().equals(ResourceKey.create(Registries.DIMENSION, Identifier.fromNamespaceAndPath(parts[0], parts[1])));
        String target = inRealm ? "minecraft:overworld" : realm;
        level.sendParticles(ParticleTypes.REVERSE_PORTAL, player.getX(), player.getY() + 1.0, player.getZ(), 30, 0.4, 0.8, 0.4, 0.05);
        CommandSourceStack source = level.getServer().createCommandSourceStack().withEntity(player).withPosition(player.position()).withLevel(level).withSuppressedOutput();
        level.getServer().getCommands().performPrefixedCommand(source, "execute in " + target + " positioned as @s run spreadplayers ~ ~ 1 2 false @s");
        player.sendOverlayMessage(Component.literal(inRealm ? messageOut : messageIn));
    }
}
)JAVA";
    result.files.push_back({"src/main/java/" + packagePath + "/GeneratedGates.java", java.str(), {}});
}
}
