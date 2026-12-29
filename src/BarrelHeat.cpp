#include "pch.h"
#include "BarrelHeat.h"
#include "HeatVisualConfig.h"
#include "HeatMesh.h"
#include <atomic>
#include <memory>
#include <unordered_map>
#include <RE/T/TESObjectWEAP.h>
#include "ConditionCore.h"
#include "ProfileManager.h"

#include <RE/B/BipedAnim.h>
#include <RE/B/BSGeometry.h>
#include <RE/B/BSLightingShaderMaterialBase.h>
#include <RE/B/BSLightingShaderProperty.h>
#include <RE/N/NiRTTI.h>
#include <RE/B/BSModelDB.h>
#include <RE/B/BSShaderManager.h>
#include <RE/N/NiNode.h>
#include <RE/N/NiUpdateData.h>
#include <RE/S/ShadowSceneNode.h>
#include <RE/T/TESObjectLIGH.h>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>

namespace ConditionSystem::BarrelHeat
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        constexpr unsigned glow = 1, haze = 2, incandescence = 4, autoMeshes = 8;
        using Profile = std::shared_ptr<const VisualProfile>;
        using Registry = std::unordered_map<std::uint32_t, Profile>;
        std::atomic<std::shared_ptr<const Registry>> visuals;

        Profile ForWeapon(std::uint32_t form)
        {
            const auto registry = visuals.load();
            if (registry) {
                auto it = registry->find(form);
                if (it != registry->end()) return it->second;
            }
            static const auto fallback = [] {
                VisualProfile value;
                value.autoDetect = true;
                return std::make_shared<const VisualProfile>(std::move(value));
            }();
            return fallback;
        }
        std::atomic_uint modes{ glow | haze };
        std::atomic_bool offhandHot{}, pending{}, attached{};
        std::atomic_uint generation{};

        RE::ShadowSceneNode* Scene()
        {
            auto* state = RE::BSShaderManager::State::GetSingleton();
            return state ? state->GetShadowSceneNode(0) : nullptr;
        }

        RE::NiNode* WeaponRoot(RE::PlayerCharacter& player, const RE::BGSObjectInstance& gun,
            bool first, unsigned hand)
        {
            auto* biped = first && player.firstPersonBipedAnim ?
                player.firstPersonBipedAnim.get() : player.GetBiped(first).get();
            if (biped) {
                // Fusion Framework places the offhand clone on WeaponLeft (shield slot), even for twin pistols.
                const auto start = hand ? RE::BIPED_OBJECT::kShield : RE::BIPED_OBJECT::kWeaponHand;
                const auto end = hand ? RE::BIPED_OBJECT::kShield : RE::BIPED_OBJECT::kWeaponGun;
                for (auto i = std::to_underlying(start); i <= std::to_underlying(end); ++i) {
                    const auto& slot = biped->object[i];
                    if (slot.parent.object != gun.object || !slot.partClone) continue;
                    if (slot.parent.instanceData && gun.instanceData && slot.parent.instanceData.get() != gun.instanceData.get()) continue;
                    if (auto* root = slot.partClone->IsNode()) return root;
                }
            }
            // The first-person biped can omit its gun clone. Never assign this fallback to the other hand.
            if (hand) return nullptr;
            RE::NiAVObject* tree = first ? player.firstPerson3D.get() : player.Get3D();
            if (!tree) return nullptr;
            static const RE::BSFixedString weapon("WEAPON");
            auto* root = tree->GetObjectByName(weapon);
            return root ? root->IsNode() : (first ? tree->IsNode() : nullptr);
        }

        RE::NiNode* FindMuzzle(RE::NiNode& root, const Names& custom)
        {
            static const RE::BSFixedString native("AddOnNode159");
            if (root.GetObjectByName(native)) return nullptr;
            for (const auto& name : custom) {
                auto* obj = root.GetObjectByName(RE::BSFixedString(name.c_str()));
                if (obj && obj->IsNode()) return obj->IsNode();
            }
            static const RE::BSFixedString names[]{ "ProjectileNode", "P-ProjectileNode", "GunBarrel", "Barrel", "P-Barrel" };
            for (const auto& name : names) {
                auto* obj = root.GetObjectByName(name);
                if (obj && obj->IsNode()) return obj->IsNode();
            }
            return nullptr;
        }

        RE::BSGeometry* FindPlane(RE::NiAVObject* obj, int depth)
        {
            if (!obj || depth < 0) return nullptr;
            if (auto* shape = obj->IsGeometry()) {
                auto* prop = static_cast<RE::BSShaderProperty*>(shape->properties[1].get());
                using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
                if (prop && prop->material && prop->material->GetType() == RE::BSShaderMaterial::Type::kLighting &&
                    (prop->flags.any(Flag::kRefraction) || prop->flags.any(Flag::kTempRefraction))) return shape;
            }
            if (auto* node = obj->IsNode()) {
                for (auto& child : node->children)
                    if (auto* result = FindPlane(child.get(), depth - 1)) return result;
            }
            return nullptr;
        }

        static_assert(offsetof(RE::BSLightingShaderMaterialBase, refractionPower) == 0x84);

        RE::BSLightingShaderMaterialBase* AddHaze(RE::NiNode& holder, RE::NiPointer<RE::BSShaderProperty>& property)
        {
            RE::BSModelDB::DBTraits::ArgsType args{};
            args.performProcess = args.loadTextures = 1;
            RE::NiPointer<RE::NiNode> model;
            const auto code = RE::BSModelDB::Demand("Weapons\\Minigun\\MinigunBarrel.nif", &model, args);
            if (static_cast<int>(code) != 0 || !model) return nullptr;
            static const RE::BSFixedString mesh("BaseRefractionMesh");
            auto* source = model->GetObjectByName(mesh);
            auto* original = FindPlane(source, 3);
            if (!original) return nullptr;
            RE::NiPointer<RE::NiAVObject> copy{ static_cast<RE::NiAVObject*>(source->Clone()) };
            auto* shape = FindPlane(copy.get(), 3);
            if (!shape || shape == original || copy.get() == source || copy->parent) return nullptr;
            auto* prop = static_cast<RE::BSShaderProperty*>(shape->properties[1].get());
            auto* shared = static_cast<RE::BSShaderProperty*>(original->properties[1].get());
            if (prop == shared) return nullptr;
            // ModelDB shares the original material with every instance of the minigun.
            prop->SetMaterial(prop->material, true);
            if (!prop->material || prop->material == shared->material) return nullptr;
            auto* material = static_cast<RE::BSLightingShaderMaterialBase*>(prop->material);
            material->refractionPower = 0.f;
            if (copy->IsNode()) copy->local.MakeIdentity();
            shape->local.translate = (shape->local.rotate * shape->modelBound.center) * -shape->local.scale;
            copy->SetAppCulled(false);
            property.reset(prop);
            holder.AttachChild(copy.get(), true);
            return material;
        }

        struct HotSurface
        {
            using Property = RE::BSLightingShaderProperty;
            using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
            RE::NiPointer<RE::BSGeometry> shape;
            RE::NiPointer<Property> original, heated;

            bool Installed() const
            {
                return shape && heated && shape->properties[1].get() == heated.get();
            }

            const char* Attach(RE::BSGeometry& mesh)
            {
                auto* source = netimmerse_cast<Property*>(mesh.properties[1].get());
                if (!source || !source->material || source->material->GetType() != RE::BSShaderMaterial::Type::kLighting)
                    return "not lighting";
                if (!source->emitColor || source->flags.none(Flag::kOwnEmit) || source->flags.any(Flag::kExternalEmittance))
                    return "external or missing emission";
                // Only the property stores emission. Leave the shared BGSM and texture set untouched.
                RE::NiPointer<Property> copy{static_cast<Property*>(source->Clone())};
                if (!copy || copy.get() == source || !copy->material || !copy->emitColor ||
                    copy->emitColor == source->emitColor || copy->flags.none(Flag::kOwnEmit))
                    return "no private emission";
                copy->fadeNode = source->fadeNode;
                copy->lodFade = source->lodFade;
                shape.reset(&mesh);
                original.reset(source);
                heated = std::move(copy);
                mesh.properties[1] = heated;
                return nullptr;
            }

            void Apply(Emission add)
            {
                if (!Installed() || !heated->emitColor || !original->emitColor ||
                    heated->flags.none(Flag::kOwnEmit) || heated->flags.any(Flag::kExternalEmittance)) return;
                const auto base = *original->emitColor;
                const float scale = original->emitColorScale;
                *heated->emitColor = {base.r * scale + add.red, base.g * scale + add.green, base.b * scale + add.blue};
                heated->emitColorScale = 1.f;
                // The deferred pass caches owned emission. Invalidate only when the heat sample changes.
                heated->lastRenderPassState = std::numeric_limits<std::int32_t>::max();
            }

            bool Restore()
            {
                const bool installed = Installed();
                if (installed) {
                    original->lastRenderPassState = std::numeric_limits<std::int32_t>::max();
                    shape->properties[1] = original;
                }
                shape.reset();
                heated.reset();
                original.reset();
                return installed;
            }
        };

        bool ValidTransform(const RE::NiTransform& value)
        {
            if (!std::isfinite(value.scale) || value.scale <= .0001f ||
                !std::isfinite(value.translate.SqrLength())) return false;
            for (unsigned i = 0; i < 3; ++i) {
                const auto& axis = value.rotate[i];
                if (!std::isfinite(axis.x) || !std::isfinite(axis.y) || !std::isfinite(axis.z)) return false;
            }
            return true;
        }

        struct Emitter
        {
            RE::NiPointer<RE::NiNode> weapon, source, holder;
            unsigned slot{};
            int visibility{ -1 };
            bool locked{};
            unsigned scanTrace{};
            RE::NiPointer<RE::BSLight> light;
            RE::ShadowSceneNode* scene{};
            RE::NiPointer<RE::BSShaderProperty> shader;
            RE::BSLightingShaderMaterialBase* plane{};
            WeaponInstanceIdentity owner;
            unsigned flags{};
            bool first{};
            float heat{};
            float radius{};
            Profile profile;
            std::vector<HotSurface> surfaces;
            int lastBand{-1};

            std::string Path(const RE::NiAVObject& mesh) const
            {
                std::string path = mesh.name.c_str();
                const RE::NiAVObject* part = &mesh;
                for (unsigned level = 0; part != weapon.get() && part->parent && level < 18; ++level) {
                    part = part->parent;
                    path += " <- ";
                    path += part->name.c_str();
                }
                return path;
            }

            void Trace(const char* event)
            {
                if (!weapon || !source) return;
                const auto& bound = weapon->worldBound;
                const bool culled = weapon->GetAppCulled();
                const bool parentCulled = weapon->parent && weapon->parent->GetAppCulled();
                const bool valid = ValidTransform(weapon->world) && ValidTransform(source->world) &&
                    std::isfinite(bound.fRadius) && bound.fRadius > 0.f && std::isfinite(bound.center.SqrLength());
                const int status = static_cast<int>(culled) | (parentCulled << 1) | (source->GetAppCulled() << 2) |
                    ((weapon->fadeAmount <= .001f) << 3) | (valid << 4);
                if (!event && status == visibility) return;
                visibility = status;
                REX::INFO("[CSF][HeatVisibility] event={} weapon={:08X} view={}P hand={} heat={:.3f} locked={} "
                    "rootCull={} parentCull={} muzzleCull={} fade={:.3f} scale={:.3f} radius={:.2f} valid={} "
                    "anchor={} fxParent={} fxRadius={:.2f} meshes={}",
                    event ? event : "visibility", owner.weaponFormID, first ? 1 : 3, slot, heat, locked,
                    culled, parentCulled, source->GetAppCulled(), weapon->fadeAmount, weapon->world.scale,
                    bound.fRadius, valid, source->name.c_str(),
                    holder && holder->parent ? (first ? "muzzle" : "scene") : "none",
                    holder ? holder->worldBound.fRadius : 0.f, surfaces.size());
            }

            void AttachMesh(RE::BSGeometry& mesh, unsigned hand)
            {
                if (std::ranges::any_of(surfaces, [&](const HotSurface& s) { return s.shape.get() == &mesh; })) return;
                auto& surface = surfaces.emplace_back();
                if (const auto* reason = surface.Attach(mesh)) {
                    surfaces.pop_back();
                    REX::INFO("[CSF][BarrelMaterial] skipped mesh={} reason={}", mesh.name.c_str(), reason);
                    return;
                }
                REX::INFO("[CSF][BarrelMaterial] bound weapon={:08X} view={}P hand={} mesh={} material={} private=true mode={} path={}",
                    owner.weaponFormID, first ? 1 : 3, hand, mesh.name.c_str(), surface.original->name.c_str(),
                    profile->autoDetect ? "auto" : "list", Path(mesh));
            }

            void Scan(RE::NiNode& node, Mesh::Branch branch, unsigned hand, unsigned depth, unsigned& budget)
            {
                if (!depth || &node == holder.get() || node.name == "CSF_BarrelHeat") return;
                branch = branch.Child(node.name.c_str());
                if (scanTrace < 4 && (depth == 15 || branch.excluded)) {
                    ++scanTrace;
                    REX::INFO("[CSF][BarrelMaterial] scan view={}P action={} path={}",
                        first ? 1 : 3, branch.excluded ? "skip" : "enter", Path(node));
                }
                if (branch.excluded) return;
                for (auto& child : node.children) {
                    if (!budget || surfaces.size() >= 16) return;
                    --budget;
                    if (!child) continue;
                    if (auto* nested = child->IsNode()) {
                        Scan(*nested, branch, hand, depth - 1, budget);
                        continue;
                    }
                    auto* mesh = child->IsGeometry();
                    if (!mesh) continue;
                    auto* prop = netimmerse_cast<HotSurface::Property*>(mesh->properties[1].get());
                    using Flag = HotSurface::Flag;
                    if (!prop || prop->flags.any(Flag::kDecal, Flag::kDynamicDecal, Flag::kRefraction, Flag::kTempRefraction)) continue;
                    if (Mesh::Identify(branch, mesh->name.c_str(), prop->name.c_str()) != Mesh::Match::none)
                        AttachMesh(*mesh, hand);
                }
            }

            void AttachSurfaces(RE::NiNode& root, unsigned hand)
            {
                if (profile->autoDetect) {
                    scanTrace = 0;
                    unsigned budget = 512;
                    Scan(root, {}, hand, 16, budget);
                    REX::INFO("[CSF][BarrelMaterial] auto weapon={:08X} view={}P hand={} root={} visited={} bound={}",
                        owner.weaponFormID, first ? 1 : 3, hand, root.name.c_str(), 512 - budget, surfaces.size());
                    return;
                }
                const auto& names = profile->Meshes(first);
                surfaces.reserve(names.size());
                for (const auto& name : names) {
                    auto* object = root.GetObjectByName(RE::BSFixedString(name.c_str()));
                    if (auto* mesh = object ? object->IsGeometry() : nullptr) AttachMesh(*mesh, hand);
                }
                if (surfaces.empty())
                    REX::INFO("[CSF][BarrelMaterial] no eligible mesh weapon={:08X} view={}P hand={} root={} barrel={}",
                        owner.weaponFormID, first ? 1 : 3, hand, root.name.c_str(),
                        root.GetObjectByName(RE::BSFixedString("Barrel")) != nullptr);
            }

            void Sample(float value, bool overheated)
            {
                const bool changed = locked != overheated;
                const bool refresh = heat != value;
                heat = value;
                locked = overheated;
                Trace(changed ? (locked ? "overheat" : "recovered") : nullptr);
                if (!refresh) return;
                if (surfaces.empty()) return;
                const auto emission = Incandescence(heat, profile->emissionStart, profile->emissionScale);
                for (auto& surface : surfaces) surface.Apply(emission);
                const int band = static_cast<int>(heat * 4.f);
                if (band == lastBand) return;
                lastBand = band;
                REX::INFO("[CSF][BarrelMaterial] weapon={:08X} view={}P heat={:.3f} rgb=({:.3f},{:.3f},{:.3f}) meshes={}",
                    owner.weaponFormID, first ? 1 : 3, heat, emission.red, emission.green, emission.blue, surfaces.size());
            }

            void Clear(const char* reason = "reset")
            {
                if (!weapon) return;
                if (!surfaces.empty()) {
                    unsigned restored = 0;
                    for (auto& surface : surfaces) restored += surface.Restore();
                    REX::INFO("[CSF][BarrelMaterial] released weapon={:08X} view={}P restored={}/{}",
                        owner.weaponFormID, first ? 1 : 3, restored, surfaces.size());
                    surfaces.clear();
                    lastBand = -1;
                }
                if (light && scene && scene == Scene()) {
                    if (light->light) light->light->dimmer = 0.f;
                    scene->RemoveLight(light);
                }
                light.reset();
                scene = nullptr;
                plane = nullptr;
                shader.reset();
                if (holder && holder->parent) holder->parent->DetachChild(holder.get());
                holder.reset();
                Trace(reason);
                weapon.reset();
                source.reset();
                visibility = -1;
                locked = false;
                profile.reset();
                owner = {};
                heat = 0.f;
            }

            bool Detached() const
            {
                return holder && holder->parent != (first ? source.get() : static_cast<RE::NiNode*>(scene));
            }

            void Bind(RE::NiNode& root, RE::NiNode& muzzle, const WeaponInstanceIdentity& id,
                unsigned hand, unsigned mask, bool view, float length, const Profile& visual, bool atMuzzle)
            {
                Clear("rebind");
                weapon.reset(&root);
                source.reset(&muzzle);
                slot = hand;
                profile = visual;
                owner = id;
                flags = mask;
                first = view;
                scene = Scene();
                Trace("before");
                const bool useLight = atMuzzle && (mask & glow) && profile->lightScale > 0.f && scene;
                const bool useHaze = atMuzzle && (mask & haze) && profile->hazeScale > 0.f;
                if (!useLight && !useHaze) return;
                if (!first && (!scene || !ValidTransform(scene->world) || !ValidTransform(muzzle.world))) {
                    Trace("invalid-transform");
                    return;
                }
                radius = std::isfinite(length) && length > 1.f ? std::clamp(length * .55f, 8.f, 36.f) : 14.f;
                holder.reset(new RE::NiNode(2));
                holder->name = "CSF_BarrelHeat";
                holder->local = first ? RE::NiTransform::IDENTITY : scene->world.Invert() * muzzle.world;
                holder->world = muzzle.world;
                holder->previousWorld = muzzle.world;
                if (useLight) {
                    auto* form = RE::TESForm::GetFormByID<RE::TESObjectLIGH>(0x001CB0D3);
                    if (form) {
                        using Generate = RE::NiLight*(RE::TESObjectLIGH*, RE::TESObjectREFR*, RE::NiAVObject*,
                            bool, bool, bool, RE::NiPointer<RE::BSLight>*, float, bool);
                        static REL::Relocation<Generate*> generate{ RE::ID::TESObjectLIGH::GenDynamic };
                        // Generate on a private, detached node so the engine cannot reuse the gun's muzzle flash.
                        generate(form, nullptr, holder.get(), true, false, false, &light, 0.f, true);
                    }
                }
                if (useHaze) plane = AddHaze(*holder, shader);
                // Never merge third-person effect bounds into the biped or change the muzzle's children.
                if (!light && !plane) holder.reset();
                else if (first) muzzle.AttachChild(holder.get(), true);
                else scene->AttachChild(holder.get(), true);
                REX::INFO("[CSF][BarrelHeat] weapon={:08X} view={}P node={} glow={} haze={}",
                    id.weaponFormID, first ? 1 : 3, muzzle.name.c_str(), light && light->light, plane != nullptr);
            }

            void Animate(float time)
            {
                if (!holder) return;
                if (!first) {
                    if (!scene || scene != Scene() || holder->parent != scene ||
                        !ValidTransform(scene->world) || !ValidTransform(source->world))
                        return Clear("lost-anchor");
                    holder->local = scene->world.Invert() * source->world;
                    RE::NiUpdateData data{};
                    data.SetFlag(RE::NiUpdateData::Flag::kDirty);
                    data.SetFlag(RE::NiUpdateData::Flag::kDisableCollision);
                    data.SetFlag(RE::NiUpdateData::Flag::kSkipUpdateUpwardPass);
                    holder->Update(data);
                }
                if (light && light->light) {
                    auto* bulb = light->light.get();
                    const float power = Intensity(heat, .06f);
                    bulb->diff = RE::NiColor{ 1.f, .025f + .38f * power * power, .012f + .05f * power };
                    bulb->dimmer = 1.15f * power * profile->lightScale;
                    bulb->SetRadius(radius * (.45f + .55f * power));
                    light->SetLight(bulb);
                }
                if (plane && shader && shader->material == plane) {
                    plane->refractionPower = Intensity(heat, .20f) * profile->hazeScale * (.036f + .006f * std::sin(time * 14.f));
                    const RE::NiPoint2 uv{ std::fmod(time * .06f, 1.f), std::fmod(time * .12f, 1.f) };
                    for (auto& offset : plane->texCoordOffset) offset = uv;
                }
            }
        };

        std::array<Emitter, 2> emitters;
        Clock::time_point nextCheck{};

        void Refresh(RE::PlayerCharacter& player, unsigned hand, bool first, unsigned mask)
        {
            auto& fx = emitters[hand];
            if (hand && !offhandHot.load()) return fx.Clear();
            auto id = GetEquippedWeaponInstanceIdentity(hand);
            if (!id.IsValid()) return fx.Clear();
            const auto state = g_weaponFaultController.SnapshotFor(id);
            const auto heat = state.weaponHeat;
            if (!state.IsCurrentHeatOwner()) return fx.Clear("owner-change");
            if (!(heat > 0.f)) {
                if (fx.weapon && fx.owner == id) fx.Sample(0.f, state.IsOverheated());
                return fx.Clear("cooled");
            }
            const auto profile = ForWeapon(id.weaponFormID);
            const bool burn = (mask & incandescence) && profile->emissionScale > 0.f &&
                (profile->autoDetect ? (mask & autoMeshes) != 0 : !profile->Meshes(first).empty());
            const bool lit = (mask & glow) && profile->lightScale > 0.f && heat > .06f;
            const bool refract = (mask & haze) && profile->hazeScale > 0.f && heat > .20f;
            if (!lit && !refract && !(burn && heat > profile->emissionStart)) {
                if (fx.weapon && fx.owner == id) fx.Sample(heat, state.IsOverheated());
                return fx.Clear("below-threshold");
            }
            RE::BGSObjectInstance gun{ nullptr, nullptr };
            player.GetEquippedItem(&gun, RE::BGSEquipIndex{ hand });
            if (!gun.object || gun.object->GetFormID() != id.weaponFormID) return fx.Clear();
            auto* root = WeaponRoot(player, gun, first, hand);
            auto* muzzle = root ? FindMuzzle(*root, profile->muzzleNodes) : nullptr;
            // A missing biped clone can leave only the entire first-person skeleton. Never scan it.
            const bool scoped = root && root != player.firstPerson3D.get() && root != player.Get3D();
            const bool material = burn && (!profile->autoDetect || scoped);
            auto* anchor = muzzle;
            if (!anchor && material && scoped && !root->GetObjectByName(RE::BSFixedString("AddOnNode159")))
                anchor = root;
            if (!anchor || (hand && emitters[0].source.get() == anchor)) {
                static std::array<std::uint32_t, 4> reported{};
                auto& last = reported[hand * 2 + first];
                if (last != id.weaponFormID) {
                    last = id.weaponFormID;
                    REX::INFO("[CSF][BarrelHeat] skipped weapon={:08X} view={}P hand={} reason={}",
                        id.weaponFormID, first ? 1 : 3, hand, !root ? "no weapon model" :
                        anchor ? "shared muzzle" : root->GetObjectByName(RE::BSFixedString("AddOnNode159")) ?
                        "native heat effect" : "no muzzle node");
                }
                return fx.Clear();
            }
            if (fx.weapon.get() != root || fx.source.get() != anchor || fx.Detached() || fx.owner != id || fx.first != first ||
                fx.flags != mask || fx.profile != profile || fx.scene != Scene() ||
                std::ranges::any_of(fx.surfaces, [](const HotSurface& s) {
                    return s.shape && (!s.shape->parent || !s.Installed());
                })) {
                const auto delta = anchor->world.translate - root->world.translate;
                fx.Bind(*root, *anchor, id, hand, mask, first, std::sqrt(delta.SqrLength()), profile, muzzle != nullptr);
                if (material) fx.AttachSurfaces(*root, hand);
                fx.Trace("bound");
            }
            fx.Sample(heat, state.IsOverheated());
        }

        void Frame()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            const auto mask = modes.load();
            if (!player || !player->GetWeaponMagicDrawn() || !mask || !g_mcmSettings.enableWeaponOverheat.load() ||
                (ui && (ui->GetMenuOpen("MainMenu") || ui->GetMenuOpen("LoadingMenu") ||
                    ui->GetMenuOpen("PipboyMenu") || ui->GetMenuOpen("ExamineMenu")))) {
                if (attached.load()) Reset();
                return;
            }
            const auto now = Clock::now();
            const bool first = !player->Is3rdPersonVisible();
            if (now >= nextCheck || std::ranges::any_of(emitters, [&](const Emitter& fx) {
                return fx.weapon && (fx.first != first || fx.flags != mask || fx.Detached() || fx.scene != Scene());
            })) {
                for (unsigned hand = 0; hand < emitters.size(); ++hand) Refresh(*player, hand, first, mask);
                nextCheck = now + std::chrono::milliseconds(50);
                attached.store(emitters[0].weapon || emitters[1].weapon);
            }
            static const auto start = now;
            const float t = std::chrono::duration<float>(now - start).count();
            for (auto& fx : emitters) if (fx.holder) fx.Animate(t);
        }
    }

    void LoadVisuals(const std::filesystem::path& directory)
    {
        auto config = ReadVisuals(directory);
        auto registry = std::make_shared<Registry>();
        for (const auto& issue : config.issues)
            REX::WARN("[CSF][HeatVisuals] skipped {}", issue);
        for (auto& entry : config.profiles) {
            const auto profile = std::make_shared<const VisualProfile>(std::move(entry));
            for (const auto& key : profile->formIDs) {
                const auto file = FindLoadedPlugin(std::string_view(key).substr(0, key.find('|')));
                if (!file) {
                    REX::INFO("[CSF][HeatVisuals] skipped source={} form={} plugin not loaded", profile->source, key);
                    continue;
                }
                const auto local = std::stoul(key.substr(key.find('|') + 1), nullptr, 16);
                const auto form = file->IsLight() && local > 0xFFFu ? 0u : ParseFormID(key);
                if (!form || !RE::TESForm::GetFormByID<RE::TESObjectWEAP>(form)) {
                    REX::WARN("[CSF][HeatVisuals] skipped source={} invalid weapon={}", profile->source, key);
                    continue;
                }
                const auto [it, added] = registry->try_emplace(form, profile);
                if (!added) {
                    REX::INFO("[CSF][HeatVisuals] duplicate form={} kept={} skipped={}", key, it->second->name, profile->name);
                    continue;
                }
                REX::INFO("[CSF][HeatVisuals] source={} profile={} weapon={:08X} priority={} auto={} meshes1P={} meshes3P={} start={} emission={} light={} haze={}",
                    profile->source, profile->name, form, profile->priority, profile->autoDetect, profile->Meshes(true).size(),
                    profile->Meshes(false).size(), profile->emissionStart, profile->emissionScale, profile->lightScale, profile->hazeScale);
            }
        }
        REX::INFO("[CSF][HeatVisuals] profiles={} weapons={} issues={}", config.profiles.size(), registry->size(), config.issues.size());
        visuals.store(std::move(registry));
    }

    void Configure(bool light, bool refraction, bool material, bool automatic)
    {
        modes.store((light ? glow : 0u) | (refraction ? haze : 0u) | (material ? incandescence : 0u) |
            (material && automatic ? autoMeshes : 0u));
        REX::INFO("[CSF][BarrelMaterial] enabled={} light={} haze={} autoMeshes={}", material, light, refraction, automatic);
    }

    void ObserveOffhand(bool hot) { offhandHot.store(hot); }

    void RequestFrame()
    {
        if (!attached.load() && (!modes.load() || (!offhandHot.load() && !(g_weaponHeat.load() > 0.f)))) return;
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks || pending.exchange(true)) return;
        const auto epoch = generation.load();
        tasks->AddTask([epoch] {
            if (epoch != generation.load()) return;
            if (g_isGameRunning.load()) Frame();
            pending.store(false);
        });
    }

    void Reset()
    {
        ++generation;
        pending.store(false);
        for (auto& fx : emitters) fx.Clear();
        attached.store(false);
        nextCheck = {};
    }
}
