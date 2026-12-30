#pragma once

#include "Animation/StrataAnimConstruct.hpp"
#include "Animation/StrataAutoRigger.hpp"
#include "Animation/StrataProceduralRig.hpp"
#include "Assets/AssetTypes.hpp"
#include "Assets/StaticMeshCache.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "Core/Types.hpp"
#include "RHI/Device.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace StrataEngine::Gameplay {

// -----------------------------------------------------------------------------
// Phase 3: Multi-Entity Runtime Animation & GPU Skinning System
//   - 100% Runtime (zero ImGui / Editor dependency — runs in Editor AND Standalone!)
//   - Supports unlimited simultaneous characters (Player + Enemies + NPCs)
//   - Per-entity AnimConstruct state machine, cross-fade, Spring-Damper Inertia,
//     2-Bone Foot-Locking IK, Dual Quaternion Skinning, and DX12 3-frame Ring VB!
// -----------------------------------------------------------------------------
class AnimationRuntimeSystem {
public:
    struct SkeletalCharacterInstance {
        entt::entity meshEntity = entt::null;
        std::string  loadedConstructPath;
        std::string  loadedDirectClipPath;

        Animation::SkeletonAsset                skeleton;
        std::vector<Vec3>                       bindVerticesWS;
        std::vector<Vec2>                       bindUVs;
        std::vector<u32>                        indices;
        std::vector<Animation::SkinVertexWeights> vertexWeights;
        std::vector<Vec3>                       bindBoneWorldPos;
        std::vector<Vec3>                       bindBoneLocalPos;

        Animation::AnimConstructAsset           constructAsset;
        Animation::AnimConstructRuntime         constructRuntime;
        Animation::ProceduralRigRuntimeState    procRigState;

        RHI::Handle                             origVertexBuf{};
        u32                                     origVertCount = 0;
        RHI::Handle                             ringVB[3]{};
        int                                     ringIdx = 0;

        std::vector<Vec3>                       deformedWS;
        std::vector<Assets::Vertex>             scratchVerts;
        Mat4                                    initWorldMatrix = Mat4::Identity();
        Vec3                                    prevEntityPos   = Vec3::Zero();
        bool                                    hasPrevPos      = false;
        bool                                    ready           = false;
    };

    static AnimationRuntimeSystem& Get() noexcept {
        static AnimationRuntimeSystem s_inst;
        return s_inst;
    }

    void InvalidateEntity(entt::entity e) noexcept {
        auto it = instances_.find(e);
        if (it != instances_.end()) {
            DestroyInstanceBuffers(it->second);
            instances_.erase(it);
        }
    }

    void ClearAll(entt::registry* reg = nullptr) noexcept {
        for (auto& [e, inst] : instances_) {
            if (reg && inst.meshEntity != entt::null && reg->valid(inst.meshEntity)) {
                if (auto* mc = reg->try_get<MeshComponent>(inst.meshEntity); mc && inst.origVertexBuf.Valid()) {
                    mc->mesh        = inst.origVertexBuf;
                    mc->vertexCount = inst.origVertCount;
                }
            }
            DestroyInstanceBuffers(inst);
        }
        instances_.clear();
    }

    size_t ActiveCharacterCount() const noexcept { return instances_.size(); }

    // Resolve the TRUE rest-pose skeleton for a character entity (active runtime instance -> saved .schar.json ->
    // AutoRig live preview -> bounds-fitted auto skeleton -> default StrataHumanoid) so retargeting always knows
    // whether the target character is in A-Pose or T-Pose!
    Animation::SkeletonAsset ResolveCharacterSkeleton(entt::registry* reg, entt::entity e) const {
        if (reg && e != entt::null && reg->valid(e)) {
            auto it = instances_.find(e);
            if (it != instances_.end() && !it->second.skeleton.bones.empty()) {
                return it->second.skeleton;
            }
            const entt::entity meshEnt = ResolveMeshEntity(*reg, e);
            if (meshEnt != entt::null) {
                std::string entName;
                if (const auto* t = reg->try_get<TagComponent>(meshEnt)) entName = t->name;
                const std::filesystem::path charDir = Core::PathResolver::GetContentDir() / "Characters";
                std::error_code ec;
                if (!entName.empty() && std::filesystem::exists(charDir, ec)) {
                    for (const auto& entry : std::filesystem::directory_iterator(charDir, ec)) {
                        const std::string fn = entry.path().filename().string();
                        if (fn.find(entName) != std::string::npos && fn.size() >= 11 &&
                            fn.compare(fn.size() - 11, 11, ".schar.json") == 0) {
                            Animation::RiggedCharacterAsset asset{};
                            if (asset.LoadFromFile(entry.path().generic_string()) && !asset.skeleton.bones.empty()) {
                                return asset.skeleton;
                            }
                        }
                    }
                }
            }
        }
        const auto& ar = Animation::AutoRigLivePreviewState::Get();
        if (!ar.skeleton.bones.empty()) return ar.skeleton;

        if (reg && e != entt::null && reg->valid(e)) {
            const entt::entity meshEnt = ResolveMeshEntity(*reg, e);
            if (meshEnt != entt::null) {
                std::vector<Vec3> verts;
                std::vector<Vec2> uvs;
                std::vector<u32>  idx;
                if (ExtractMeshWorldData(*reg, meshEnt, verts, uvs, idx) && !verts.empty()) {
                    Vec3 bmin = verts[0], bmax = verts[0];
                    for (const Vec3& p : verts) {
                        bmin.x = std::min(bmin.x, p.x); bmin.y = std::min(bmin.y, p.y); bmin.z = std::min(bmin.z, p.z);
                        bmax.x = std::max(bmax.x, p.x); bmax.y = std::max(bmax.y, p.y); bmax.z = std::max(bmax.z, p.z);
                    }
                    const auto lm = Animation::AutoRigLandmarks::AutoDetectFromBounds(bmin, bmax);
                    return Animation::StrataAutoRigger::BuildHumanoidSkeleton(lm, "TargetChar");
                }
            }
        }
        return Animation::SkeletonAsset::CreateDefaultStrataHumanoid();
    }

    void Step(entt::registry* reg, f32 dt, bool isPlaying) noexcept {
        if (!reg) return;
        const f32 safeDt = std::clamp(dt, 0.001f, 0.05f);

        // 1. Clean up instances whose entity was destroyed or lost AnimConstructComponent
        std::vector<entt::entity> stale;
        for (const auto& [e, inst] : instances_) {
            if (!reg->valid(e) || !reg->all_of<AnimConstructComponent>(e)) {
                stale.push_back(e);
            }
        }
        for (entt::entity e : stale) {
            auto it = instances_.find(e);
            if (it != instances_.end()) {
                if (it->second.meshEntity != entt::null && reg->valid(it->second.meshEntity)) {
                    if (auto* mc = reg->try_get<MeshComponent>(it->second.meshEntity); mc && it->second.origVertexBuf.Valid()) {
                        mc->mesh        = it->second.origVertexBuf;
                        mc->vertexCount = it->second.origVertCount;
                    }
                }
                DestroyInstanceBuffers(it->second);
                instances_.erase(it);
            }
        }

        // Check if Auto-Rig interactive Control Circles editor is currently editing a mesh
        const bool editorRigPreviewActive = Animation::AutoRigLivePreviewState::Get().active &&
                                            !Animation::AutoRigLivePreviewState::Get().controlRings.empty();

        // 2. Evaluate every entity with AnimConstructComponent independently!
        auto view = reg->view<AnimConstructComponent>();
        for (entt::entity e : view) {
            const auto& ac = view.get<AnimConstructComponent>(e);
            if (!ac.enabled) continue;
            if (!isPlaying && !ac.playInEditor) continue;
            if (ac.constructPath.empty() && ac.directClipPath.empty()) continue;

            // If user is actively posing RigCtrl_* circles on this entity in 3D Rig & IK, let the Rig Editor own it
            if (editorRigPreviewActive && Animation::AnimConstructLiveBridge::Get().boundEntity == e) {
                continue;
            }

            auto& inst = instances_[e];
            if (!inst.ready ||
                inst.loadedConstructPath != ac.constructPath ||
                inst.loadedDirectClipPath != ac.directClipPath)
            {
                if (!InitializeInstance(*reg, e, ac, inst)) continue;
            }

            if (!inst.ready || inst.meshEntity == entt::null || !reg->valid(inst.meshEntity)) continue;
            auto* mc = reg->try_get<MeshComponent>(inst.meshEntity);
            if (!mc || !inst.ringVB[0].Valid()) continue;

            // 2A. Sync locomotion parameters in Play Mode (CharacterController or AI/Transform velocity!)
            if (isPlaying && ac.syncWithPlayer) {
                f32  targetNormSpeed = 0.0f;
                bool isGrounded      = true;
                bool isJumping       = false;

                if (const auto* cc = reg->try_get<CharacterControllerComponent>(e)) {
                    const f32 horizSpeed = std::sqrt(cc->velocity.x * cc->velocity.x + cc->velocity.z * cc->velocity.z);
                    const f32 walkSpeed  = std::max(0.5f, cc->moveSpeed);
                    const f32 sprintSpan = std::max(0.5f, walkSpeed * std::max(0.25f, cc->sprintMultiplier - 1.0f));
                    targetNormSpeed = (horizSpeed <= walkSpeed)
                        ? (0.45f * (horizSpeed / walkSpeed))
                        : (0.45f + 0.55f * std::min(1.0f, (horizSpeed - walkSpeed) / sprintSpan));
                    isGrounded = cc->isGrounded;
                    isJumping  = (!cc->isGrounded && cc->velocity.y > 0.1f);
                } else if (const auto* tr = reg->try_get<TransformComponent>(e)) {
                    // For AI agents / NPCs without CharacterController: estimate horizontal speed from position delta!
                    if (inst.hasPrevPos) {
                        const Vec3 d = tr->position - inst.prevEntityPos;
                        const f32 spd = std::sqrt(d.x * d.x + d.z * d.z) / safeDt;
                        targetNormSpeed = std::clamp(spd / 5.5f, 0.0f, 1.2f);
                    }
                    inst.prevEntityPos = tr->position;
                    inst.hasPrevPos    = true;
                }

                f32& curSpeed = inst.constructAsset.parameters["Speed"];
                const f32 smooth = 1.0f - std::exp(-12.0f * safeDt);
                curSpeed += (targetNormSpeed - curSpeed) * smooth;
                inst.constructAsset.parameters["IsGrounded"] = isGrounded ? 1.0f : 0.0f;
                inst.constructAsset.parameters["IsJumping"]  = isJumping  ? 1.0f : 0.0f;
            }

            // 2B. Evaluate AnimConstruct state machine + cross-fade into local bone arrays
            const size_t n = inst.skeleton.bones.size();
            std::vector<Vec3> localPos = inst.bindBoneLocalPos;
            std::vector<Vec3> localRot(n, Vec3::Zero());
            std::vector<Vec3> localScl(n, Vec3(1.0f, 1.0f, 1.0f));

            const bool evaluated = inst.constructRuntime.EvaluateToLocalBoneArrays(
                inst.constructAsset, inst.skeleton, safeDt * std::clamp(ac.playRate, 0.1f, 3.0f),
                localPos, localRot, localScl);
            if (!evaluated) continue;

            // 2C. Procedural Rig Layer (Spring-Damper Inertia + 2-Bone Foot-Locking IK)
            Animation::ProceduralRigSettings prCfg = inst.constructAsset.proceduralLayer;
            prCfg.enableFootLockIK    = ac.enableFootLockIK;
            prCfg.enableSpringInertia = ac.enableSpringInertia;

            Animation::StrataProceduralRigSolver::ApplySpringDamperInertia(
                inst.skeleton, localPos, localRot, prCfg, inst.procRigState, safeDt);

            std::vector<Mat4> boneWorld(n, Mat4::Identity());
            for (size_t i = 0; i < n; ++i) {
                const Mat4 localM = Mat4::Translation(localPos[i]) * Mat4::RotationEuler(localRot[i]) * Mat4::Scale(localScl[i]);
                const i32 pIdx = inst.skeleton.bones[i].parentIndex;
                boneWorld[i] = (pIdx >= 0 && static_cast<size_t>(pIdx) < n)
                    ? (boneWorld[static_cast<size_t>(pIdx)] * localM)
                    : localM;
            }

            Animation::StrataProceduralRigSolver::ApplyFootLockingIK(
                inst.skeleton, boneWorld, prCfg, inst.procRigState, safeDt);

            std::vector<Mat4> boneDeltas(n, Mat4::Identity());
            for (size_t i = 0; i < n; ++i) {
                const Vec3 bp = inst.bindBoneWorldPos[i];
                boneDeltas[i] = boneWorld[i] * Mat4::Translation(Vec3(-bp.x, -bp.y, -bp.z));
            }

            // 2D. Dual Quaternion Skinning (no candy-wrapper volume collapse!)
            Animation::StrataAutoRigger::EvaluateDualQuaternionSkinning(
                inst.bindVerticesWS, inst.vertexWeights, boneDeltas, inst.deformedWS);

            // 2E. Convert back to mesh-local space using the INITIAL bind world matrix (NOT current world matrix!)
            // so moving/rotating/scaling the entity or its parent group with the Gizmo/CharacterController moves the
            // skinned mesh 1:1 with the transform!
            const Mat4& world = inst.initWorldMatrix;
            const Vec3 origin(world.m[12], world.m[13], world.m[14]);
            const f32 sx = std::max(1e-4f, Vec3(world.m[0], world.m[1], world.m[2]).Length());
            const f32 sy = std::max(1e-4f, Vec3(world.m[4], world.m[5], world.m[6]).Length());
            const f32 sz = std::max(1e-4f, Vec3(world.m[8], world.m[9], world.m[10]).Length());
            const Vec3 axX = Vec3(world.m[0], world.m[1], world.m[2]) * (1.0f / sx);
            const Vec3 axY = Vec3(world.m[4], world.m[5], world.m[6]) * (1.0f / sy);
            const Vec3 axZ = Vec3(world.m[8], world.m[9], world.m[10]) * (1.0f / sz);

            const size_t vCount = inst.deformedWS.size();
            inst.scratchVerts.resize(vCount);
            for (size_t i = 0; i < vCount; ++i) {
                const Vec3 d = inst.deformedWS[i] - origin;
                inst.scratchVerts[i].position = Vec3(d.Dot(axX) / sx, d.Dot(axY) / sy, d.Dot(axZ) / sz);
                inst.scratchVerts[i].normal   = Vec3::Zero();
                inst.scratchVerts[i].texCoord = (i < inst.bindUVs.size()) ? inst.bindUVs[i] : Vec2(0.0f, 0.0f);
                inst.scratchVerts[i].tangent  = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
            }
            const size_t triCount = inst.indices.size() / 3u;
            for (size_t t = 0; t < triCount; ++t) {
                const u32 i0 = inst.indices[t * 3u + 0u];
                const u32 i1 = inst.indices[t * 3u + 1u];
                const u32 i2 = inst.indices[t * 3u + 2u];
                if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
                const Vec3 e1 = inst.scratchVerts[i1].position - inst.scratchVerts[i0].position;
                const Vec3 e2 = inst.scratchVerts[i2].position - inst.scratchVerts[i0].position;
                const Vec3 fn = e1.Cross(e2);
                inst.scratchVerts[i0].normal += fn;
                inst.scratchVerts[i1].normal += fn;
                inst.scratchVerts[i2].normal += fn;
            }
            for (auto& v : inst.scratchVerts) {
                if (v.normal.Length() > 1e-5f) v.normal = v.normal.Normalized();
                else v.normal = Vec3::Up();
            }

            inst.ringIdx = (inst.ringIdx + 1) % 3;
            RHI::Handle vb = inst.ringVB[inst.ringIdx];
            auto& gpu = RHI::GpuDevice::Get();
            if (void* ptr = gpu.MapBuffer(vb)) {
                std::memcpy(ptr, inst.scratchVerts.data(), vCount * sizeof(Assets::Vertex));
                gpu.UnmapBuffer(vb);
            }
            mc->mesh = vb;
        }
    }

private:
    static void DestroyInstanceBuffers(SkeletalCharacterInstance& inst) noexcept {
        auto& gpu = RHI::GpuDevice::Get();
        for (int i = 0; i < 3; ++i) {
            if (inst.ringVB[i].Valid()) {
                gpu.DestroyBuffer(inst.ringVB[i]);
                inst.ringVB[i] = {};
            }
        }
        inst.ready = false;
    }

    static entt::entity ResolveMeshEntity(entt::registry& reg, entt::entity root) noexcept {
        if (reg.all_of<MeshComponent>(root)) return root;
        for (auto [e, pc] : reg.view<ParentComponent>().each()) {
            if (pc.parent == root && reg.all_of<MeshComponent>(e)) return e;
        }
        return entt::null;
    }

    static bool ExtractMeshWorldData(
        entt::registry& reg,
        entt::entity meshEntity,
        std::vector<Vec3>& outVertsWS,
        std::vector<Vec2>& outUVs,
        std::vector<u32>& outIndices)
    {
        outVertsWS.clear();
        outUVs.clear();
        outIndices.clear();
        const auto* mc = reg.try_get<MeshComponent>(meshEntity);
        if (!mc || mc->sourcePath.empty()) return false;

        const Assets::SceneAsset* scn = Assets::StaticMeshCache::Get().GetOrLoadScene(mc->sourcePath);
        if (!scn || scn->meshes.empty()) return false;
        const size_t mIdx = std::min(static_cast<size_t>(std::max(0, mc->meshIndex)), scn->meshes.size() - 1u);
        const auto& m = scn->meshes[mIdx];
        if (m.vertices.empty()) return false;

        const Mat4 world = ComputeEntityWorldMatrix(reg, meshEntity);
        outVertsWS.reserve(m.vertices.size());
        outUVs.reserve(m.vertices.size());
        for (const auto& v : m.vertices) {
            const Vec3& p = v.position;
            outVertsWS.emplace_back(
                world.m[0] * p.x + world.m[4] * p.y + world.m[8]  * p.z + world.m[12],
                world.m[1] * p.x + world.m[5] * p.y + world.m[9]  * p.z + world.m[13],
                world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
            outUVs.push_back(v.texCoord);
        }
        outIndices = m.indices;
        return !outVertsWS.empty();
    }

    bool InitializeInstance(
        entt::registry& reg,
        entt::entity e,
        const AnimConstructComponent& ac,
        SkeletalCharacterInstance& inst)
    {
        DestroyInstanceBuffers(inst);

        inst.meshEntity = ResolveMeshEntity(reg, e);
        if (inst.meshEntity == entt::null) return false;
        auto* mc = reg.try_get<MeshComponent>(inst.meshEntity);
        if (!mc) return false;

        if (!ExtractMeshWorldData(reg, inst.meshEntity, inst.bindVerticesWS, inst.bindUVs, inst.indices)) {
            return false;
        }
        inst.initWorldMatrix = ComputeEntityWorldMatrix(reg, inst.meshEntity);

        // Load saved .schar.json if available for this entity, otherwise Auto-Rig seamlessly!
        std::string entName;
        if (const auto* t = reg.try_get<TagComponent>(inst.meshEntity)) entName = t->name;

        bool loadedSavedRig = false;
        const std::filesystem::path charDir = Core::PathResolver::GetContentDir() / "Characters";
        std::error_code ec;
        if (!entName.empty() && std::filesystem::exists(charDir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(charDir, ec)) {
                const std::string fn = entry.path().filename().string();
                if (fn.find(entName) != std::string::npos && fn.size() >= 11 &&
                    fn.compare(fn.size() - 11, 11, ".schar.json") == 0) {
                    Animation::RiggedCharacterAsset asset{};
                    if (asset.LoadFromFile(entry.path().generic_string()) &&
                        asset.vertexWeights.size() == inst.bindVerticesWS.size()) {
                        inst.skeleton      = std::move(asset.skeleton);
                        inst.vertexWeights = std::move(asset.vertexWeights);
                        loadedSavedRig     = true;
                        break;
                    }
                }
            }
        }

        if (!loadedSavedRig) {
            Vec3 bmin = inst.bindVerticesWS[0], bmax = inst.bindVerticesWS[0];
            for (const Vec3& p : inst.bindVerticesWS) {
                bmin.x = std::min(bmin.x, p.x); bmin.y = std::min(bmin.y, p.y); bmin.z = std::min(bmin.z, p.z);
                bmax.x = std::max(bmax.x, p.x); bmax.y = std::max(bmax.y, p.y); bmax.z = std::max(bmax.z, p.z);
            }
            Animation::AutoRigLandmarks lm = Animation::AutoRigLandmarks::AutoDetectFromBounds(bmin, bmax);
            Animation::AutoRigSettings cfg{};
            auto res = Animation::StrataAutoRigger::AutoRigMesh(inst.bindVerticesWS, inst.indices, lm, cfg, entName.empty() ? "RuntimeChar" : entName);
            if (!res.success) return false;
            inst.skeleton      = std::move(res.skeleton);
            inst.vertexWeights = std::move(res.vertexWeights);
        }

        // Compute bind bone world & local positions
        const size_t n = inst.skeleton.bones.size();
        inst.bindBoneWorldPos = inst.skeleton.ComputeWorldPositions(Vec3::Zero());
        inst.bindBoneLocalPos.resize(n, Vec3::Zero());
        for (size_t i = 0; i < n; ++i) {
            const i32 p = inst.skeleton.bones[i].parentIndex;
            inst.bindBoneLocalPos[i] = (p >= 0 && static_cast<size_t>(p) < n)
                ? (inst.bindBoneWorldPos[i] - inst.bindBoneWorldPos[static_cast<size_t>(p)])
                : inst.bindBoneWorldPos[i];
        }

        // Load AnimConstruct or wrap direct clip in a 1-state default construct
        if (!ac.constructPath.empty() && inst.constructAsset.LoadFromFile(ac.constructPath)) {
            // Loaded multi-state construct
        } else {
            inst.constructAsset = Animation::AnimConstructAsset::CreateDefaultLocomotionConstruct();
            if (!ac.directClipPath.empty() && !inst.constructAsset.states.empty()) {
                inst.constructAsset.states[0].clipPath = ac.directClipPath;
            }
        }
        inst.constructRuntime.ClearCache();
        inst.constructRuntime.activeStateId = inst.constructAsset.entryStateId;
        inst.constructRuntime.activeTimeSec = 0.0f;
        inst.procRigState.Reset();

        // Allocate 3-frame DX12 ring-buffered vertex buffers for this character
        inst.origVertexBuf = mc->mesh;
        inst.origVertCount = mc->vertexCount;
        auto& gpu = RHI::GpuDevice::Get();
        RHI::BufferDesc vbDesc{};
        vbDesc.size      = static_cast<u64>(inst.bindVerticesWS.size()) * sizeof(Assets::Vertex);
        vbDesc.stride    = sizeof(Assets::Vertex);
        vbDesc.usage     = RHI::BufferUsage::Vertex;
        vbDesc.cpuAccess = RHI::CpuAccess::Write;
        for (int i = 0; i < 3; ++i) {
            inst.ringVB[i] = gpu.CreateBuffer(vbDesc);
        }
        inst.ringIdx              = 0;
        inst.loadedConstructPath  = ac.constructPath;
        inst.loadedDirectClipPath = ac.directClipPath;
        inst.ready                = inst.ringVB[0].Valid();
        return inst.ready;
    }

    std::unordered_map<entt::entity, SkeletalCharacterInstance> instances_;
};

} // namespace StrataEngine::Gameplay
