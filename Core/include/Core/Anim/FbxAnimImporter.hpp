#pragma once

#include "Core/Anim/SkeletonAsset.hpp"

#include <string>

#if defined(__has_include)
    #if __has_include("ufbx.h")
        #define STRATA_HAS_UFBX 1
        #include "ufbx.h"
    #endif
#endif

namespace StrataEngine::Anim::Offline {

// Offline FBX -> SkeletonAsset importer.
// Automatically activates full ufbx import when ufbx.h is present in External/ufbx.
inline bool ImportFBXSkeleton(const std::string& fbx_path, SkeletonAsset& out_skeleton) noexcept {
    if (fbx_path.empty()) return false;
#if defined(STRATA_HAS_UFBX)
    ufbx_load_opts opts{};
    opts.target_axes        = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0f;

    ufbx_error error{};
    ufbx_scene* scene = ufbx_load_file(fbx_path.c_str(), &opts, &error);
    if (!scene) return false;

    out_skeleton = SkeletonAsset{};
    auto pushNode = [&](auto&& self, const ufbx_node* node, int32_t parentIdx) -> void {
        const int32_t myIdx = static_cast<int32_t>(out_skeleton.joint_names.size());
        out_skeleton.joint_names.emplace_back(node->name.data ? node->name.data : "unnamed");
        out_skeleton.joint_parents.push_back(parentIdx);

        JointTransform jt{};
        jt.translation = Vec3(static_cast<f32>(node->local_transform.translation.x),
                              static_cast<f32>(node->local_transform.translation.y),
                              static_cast<f32>(node->local_transform.translation.z));
        jt.rotation    = Quat{static_cast<f32>(node->local_transform.rotation.x),
                              static_cast<f32>(node->local_transform.rotation.y),
                              static_cast<f32>(node->local_transform.rotation.z),
                              static_cast<f32>(node->local_transform.rotation.w)};
        jt.scale       = Vec3(static_cast<f32>(node->local_transform.scale.x),
                              static_cast<f32>(node->local_transform.scale.y),
                              static_cast<f32>(node->local_transform.scale.z));
        out_skeleton.rest_pose.push_back(jt);
        out_skeleton.inverse_bind_matrices.push_back(Mat4::Identity());

        for (size_t i = 0; i < node->children.count; ++i) {
            const ufbx_node* child = node->children.data[i];
            if (child->bone != nullptr) self(self, child, myIdx);
        }
    };

    for (size_t i = 0; i < scene->root_node->children.count; ++i) {
        const ufbx_node* child = scene->root_node->children.data[i];
        if (child->bone != nullptr) pushNode(pushNode, child, -1);
    }

    out_skeleton.BuildNameLookup();
    ufbx_free_scene(scene);
    return !out_skeleton.joint_names.empty();
#else
    (void)out_skeleton;
    return false;
#endif
}

} // namespace StrataEngine::Anim::Offline
