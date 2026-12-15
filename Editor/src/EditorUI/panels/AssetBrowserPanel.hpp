#pragma once

#include <filesystem>
#include <string>

namespace StrataEngine {

class AssetBrowserPanel {
public:
    AssetBrowserPanel();
    void Render() noexcept;

private:
    void EnsureBaseDirectories() const;
    void DrawFolderTree(const std::filesystem::path& dir);
    void DrawToolbar();
    void DrawContentArea();
    void DrawPopups();

    std::filesystem::path rootDir_;
    std::filesystem::path currentDir_;
    std::filesystem::path selectedPath_;
    std::filesystem::path contextTargetPath_;

    char searchBuffer_[128] = {};
    char newFolderName_[128] = {};
    char newSceneName_[128] = {};
    char newFileName_[128] = {};
    char renameBuffer_[128] = {};

    int  newFileTypeIndex_ = 0; // 0=Scene, 1=Material, 2=Prefab, 3=JSON, 4=Text
    bool newSceneSaveCurrent_ = false;
    bool newSceneOpenAfterCreate_ = true;

    bool openNewFolderPopup_ = false;
    bool openNewScenePopup_  = false;
    bool openNewFilePopup_   = false;
    bool openRenamePopup_    = false;
    bool openDeletePopup_    = false;

    bool  gridView_          = true;
    float thumbnailSize_     = 88.0f;
};

} // namespace StrataEngine
