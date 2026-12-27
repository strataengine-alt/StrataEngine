#pragma once

#include "Assets/AssetTypes.hpp"
#include "Core/Anim/Anim3DGraphAsset.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include "RHI/Device.hpp"

#include <entt/entt.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(STRATA_HAS_UFBX) && STRATA_HAS_UFBX
#include <ufbx.h>
#endif

namespace StrataEngine::Assets {

class SkeletalAnimPlayer {
public:
    static SkeletalAnimPlayer& Get() noexcept {
        static SkeletalAnimPlayer inst;
        return inst;
    }

    ~SkeletalAnimPlayer() {
        Clear();
    }

    void Clear() noexcept {
#if defined(STRATA_HAS_UFBX) && STRATA_HAS_UFBX
        for (auto& [k, scn] : sceneCache_) {
            if (scn) ufbx_free_scene(scn);
        }
        sceneCache_.clear();
#endif
        dynamicVbs_.clear();
        animGraphCache_.clear();
    }

    void Step(entt::registry* reg, f32 dt) noexcept {
#if defined(STRATA_HAS_UFBX) && STRATA_HAS_UFBX
        if (!reg || dt <= 0.0f) return;
        auto& gpu = RHI::GpuDevice::Get();
        if (!gpu.GetCommandList()) return;
        ++frameCounter_;

        for (auto [entity, sk, mc] : reg->view<SkeletalAnimationComponent, MeshComponent>().each()) {
            if (!sk.enabled || !sk.playing) continue;

            // Optional 3D Anim Studio State Machine (.sanim3d.json) drives clipIndex & playbackRate live
            if (!sk.animGraphPath.empty()) {
                if (const auto* graph = GetOrLoadAnimGraph(sk.animGraphPath)) {
                    std::unordered_map<std::string, f32> params = graph->defaultParams;
                    if (const auto* cc = reg->try_get<CharacterControllerComponent>(entity)) {
                        const f32 spd = std::sqrt(cc->velocity.x * cc->velocity.x + cc->velocity.z * cc->velocity.z);
                        params["Speed"]      = std::clamp(spd / std::max(cc->moveSpeed, 0.1f), 0.0f, 1.5f);
                        params["IsGrounded"] = cc->isGrounded ? 1.0f : 0.0f;
                    } else if (const auto* ai = reg->try_get<AIAgentComponent>(entity)) {
                        params["Speed"]       = (ai->state == 1u || ai->state == 2u) ? 0.5f : (ai->state == 3u ? 1.0f : 0.0f);
                        params["IsAttacking"] = (ai->state == 4u) ? 1.0f : 0.0f;
                    }
                    std::vector<std::string> firedNotifies;
                    graph->EvaluateStep(dt, params, sk.activeStateId, sk.stateTimeRatio, firedNotifies);
                    if (const auto* st = graph->FindState(sk.activeStateId)) {
                        sk.clipIndex    = st->clipIndex;
                        sk.playbackRate = st->playbackSpeed;
                        sk.loop         = st->looping;
                    }
                }
            }

            const std::string& fbxPath = !sk.animFilePath.empty() ? sk.animFilePath : mc.sourcePath;
            if (fbxPath.empty()) continue;

            ufbx_scene* scene = GetOrLoadUfbx(fbxPath);
            if (!scene || scene->anim_stacks.count == 0) continue;

            const size_t stackIdx = static_cast<size_t>(std::clamp(sk.clipIndex, 0, static_cast<i32>(scene->anim_stacks.count) - 1));
            const ufbx_anim_stack* stack = scene->anim_stacks.data[stackIdx];
            if (!stack || !stack->anim) continue;

            const double tBegin = stack->time_begin;
            const double tEnd   = stack->time_end;
            const double dur    = std::max(tEnd - tBegin, 1e-4);

            sk.currentTime += dt * sk.playbackRate;
            if (sk.loop) {
                sk.currentTime = static_cast<f32>(std::fmod(static_cast<double>(sk.currentTime), dur));
                if (sk.currentTime < 0.0f) sk.currentTime += static_cast<f32>(dur);
            } else {
                sk.currentTime = std::clamp(sk.currentTime, 0.0f, static_cast<f32>(dur));
            }

            ufbx_evaluate_opts evalOpts{};
            evalOpts.evaluate_skinning = true;
            ufbx_error err{};
            ufbx_scene* evalScene = ufbx_evaluate_scene(scene, stack->anim, tBegin + static_cast<double>(sk.currentTime), &evalOpts, &err);
            if (!evalScene) continue;

            // Find the mesh node matching mc.meshIndex
            i32 curMeshIdx = 0;
            const ufbx_node* targetNode = nullptr;
            for (size_t ni = 0; ni < evalScene->nodes.count; ++ni) {
                const ufbx_node* n = evalScene->nodes.data[ni];
                if (!n || !n->mesh || n->mesh->num_faces == 0) continue;
                if (curMeshIdx == mc.meshIndex) {
                    targetNode = n;
                    break;
                }
                ++curMeshIdx;
            }

            if (targetNode && targetNode->mesh) {
                const ufbx_mesh* umesh = targetNode->mesh;
                const ufbx_skin_deformer* skin = (umesh->skin_deformers.count > 0) ? umesh->skin_deformers.data[0] : nullptr;
                const ufbx_matrix toWorld = targetNode->geometry_to_world;
                const ufbx_matrix normMat = ufbx_matrix_for_normals(&toWorld);

                scratchVerts_.clear();
                scratchVerts_.reserve(mc.vertexCount);
                scratchTriIndices_.resize(umesh->max_face_triangles * 3u);

                for (size_t fi = 0; fi < umesh->faces.count; ++fi) {
                    const ufbx_face face = umesh->faces.data[fi];
                    const uint32_t numTris = ufbx_triangulate_face(scratchTriIndices_.data(), scratchTriIndices_.size(), umesh, face);
                    for (uint32_t t = 0; t < numTris * 3u; ++t) {
                        const uint32_t idx = scratchTriIndices_[t];
                        const uint32_t vtxIdx = umesh->vertex_indices.data[idx];

                        ufbx_vec3 pos = ufbx_get_vertex_vec3(&umesh->vertex_position, idx);
                        ufbx_vec3 nrm = umesh->vertex_normal.exists ? ufbx_get_vertex_vec3(&umesh->vertex_normal, idx) : ufbx_vec3{0.0, 1.0, 0.0};

                        if (skin) {
                            const ufbx_matrix skinMat = ufbx_get_skin_vertex_matrix(skin, vtxIdx, &toWorld);
                            const ufbx_matrix skinNrm = ufbx_matrix_for_normals(&skinMat);
                            pos = ufbx_transform_position(&skinMat, pos);
                            nrm = ufbx_transform_direction(&skinNrm, nrm);
                        } else {
                            pos = ufbx_transform_position(&toWorld, pos);
                            nrm = ufbx_transform_direction(&normMat, nrm);
                        }

                        Vertex v{};
                        v.position = Vec3(static_cast<f32>(pos.x), static_cast<f32>(pos.y), static_cast<f32>(pos.z));
                        Vec3 n(static_cast<f32>(nrm.x), static_cast<f32>(nrm.y), static_cast<f32>(nrm.z));
                        const f32 nLen = n.Length();
                        v.normal = (nLen > 1e-5f) ? (n * (1.0f / nLen)) : Vec3::Up();
                        if (umesh->vertex_uv.exists) {
                            const ufbx_vec2 uv = ufbx_get_vertex_vec2(&umesh->vertex_uv, idx);
                            v.texCoord = Vec2(static_cast<f32>(uv.x), 1.0f - static_cast<f32>(uv.y));
                        }
                        scratchVerts_.push_back(v);
                    }
                }

                if (!scratchVerts_.empty() && scratchVerts_.size() == mc.vertexCount) {
                    // Use a 3-slot ring buffer per entity so we never destroy a VB that is still in flight on the GPU
                    const u64 entKey = static_cast<u64>(entt::to_integral(entity));
                    auto& ring = dynamicVbs_[entKey];
                    const size_t slot = static_cast<size_t>(frameCounter_ % 3u);
                    if (ring[slot].Valid()) {
                        gpu.DestroyBuffer(ring[slot]);
                    }
                    RHI::BufferDesc vbDesc{};
                    vbDesc.size   = static_cast<u64>(scratchVerts_.size() * sizeof(Vertex));
                    vbDesc.stride = sizeof(Vertex);
                    vbDesc.usage  = RHI::BufferUsage::Vertex;
                    RHI::Handle newVb = gpu.CreateBufferWithData(vbDesc, scratchVerts_.data(), vbDesc.size);
                    if (newVb.Valid()) {
                        ring[slot] = newVb;
                        mc.mesh = newVb;
                    }
                }
            }

            ufbx_free_scene(evalScene);
        }
#else
        (void)reg; (void)dt;
#endif
    }

private:
#if defined(STRATA_HAS_UFBX) && STRATA_HAS_UFBX
    ufbx_scene* GetOrLoadUfbx(const std::string& rawPath) noexcept {
        auto it = sceneCache_.find(rawPath);
        if (it != sceneCache_.end()) return it->second;

        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(rawPath);
        if (!fs::exists(p, ec)) {
            if (fs::exists(Core::PathResolver::GetProjectRoot() / p, ec)) p = Core::PathResolver::GetProjectRoot() / p;
            else if (fs::exists(Core::PathResolver::GetEngineRoot() / p, ec)) p = Core::PathResolver::GetEngineRoot() / p;
        }

        ufbx_load_opts opts{};
        opts.target_axes              = ufbx_axes_right_handed_y_up;
        opts.target_unit_meters       = 1.0f;
        opts.generate_missing_normals = true;
        opts.load_external_files      = false;

        ufbx_error err{};
        ufbx_scene* scn = ufbx_load_file(p.string().c_str(), &opts, &err);
        sceneCache_[rawPath] = scn;
        return scn;
    }

    const Anim::Anim3DGraphAsset* GetOrLoadAnimGraph(const std::string& rawPath) noexcept {
        auto it = animGraphCache_.find(rawPath);
        if (it != animGraphCache_.end()) return it->second.states.empty() ? nullptr : &it->second;

        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(rawPath);
        if (!fs::exists(p, ec)) {
            if (fs::exists(Core::PathResolver::GetProjectRoot() / p, ec)) p = Core::PathResolver::GetProjectRoot() / p;
            else if (fs::exists(Core::PathResolver::GetEngineRoot() / p, ec)) p = Core::PathResolver::GetEngineRoot() / p;
        }
        Anim::Anim3DGraphAsset g{};
        g.LoadFromFile(p.string());
        auto [insIt, _] = animGraphCache_.emplace(rawPath, std::move(g));
        return insIt->second.states.empty() ? nullptr : &insIt->second;
    }

    std::unordered_map<std::string, ufbx_scene*> sceneCache_;
#endif
    u64                                                      frameCounter_ = 0;
    std::unordered_map<std::string, Anim::Anim3DGraphAsset>  animGraphCache_;
    std::unordered_map<u64, std::array<RHI::Handle, 3>>      dynamicVbs_;
    std::vector<Vertex>                  scratchVerts_;
    std::vector<uint32_t>                scratchTriIndices_;
};

} // namespace StrataEngine::Assets
