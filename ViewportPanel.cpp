if (ImGui::SmallButton("Rebake Static Shadows")) {
    staticShadowCacheValid_ = false;
    if (auto* reg = EditorContext::GetRegistry()) {
        for (auto [e, tr] : reg->view<TransformComponent>().each()) {
            tr.shadowCacheDirty = true;
        }
    }
    ConsolePanel::LogInfo("[Shadows] Cache de sombras estaticas invalidado y re-horneado.");
}
ImGui::SameLine();
if (ImGui::SmallButton("Spawn Cloth Flag")) {
    if (auto* reg = EditorContext::GetRegistry()) {
        EditorContext::PushUndoSnapshot();
        auto e = reg->create();
        reg->emplace<TagComponent>(e).name = "XPBD Cloth Flag";
        auto& tr = reg->emplace<TransformComponent>(e);
        tr.position = Vec3(-2.5f, 3.2f, 0.0f);
        auto& mat = reg->emplace<MaterialComponent>(e);
        mat.lobeModel = MaterialComponent::LobeModel::CharlieSheen;
        mat.albedo = Vec3(0.82f, 0.16f, 0.18f);
        mat.sheenColor = Vec3(1.0f, 0.75f, 0.75f);
        reg->emplace<ClothComponent>(e);
        EditorContext::SetSelectedEntity(e);
    }
}
