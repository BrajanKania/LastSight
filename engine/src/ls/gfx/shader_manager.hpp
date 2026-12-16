#pragma once

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "ls/asset/asset_handle.hpp"
#include "ls/asset/asset_types.hpp"
#include "ls/gfx/shader.hpp"
#include "ls/gfx/shader_context.hpp"
#include "ls/gfx/shader_types.hpp"

namespace ls::gfx {

  class ShaderManager {
  public:
    ShaderManager(ShaderContext ctx)
        : ctx_{ ctx } {};
    ~ShaderManager() = default;

    ShaderManager(const ShaderManager&) = delete;
    ShaderManager& operator=(const ShaderManager&) = delete;

    ShaderManager(ShaderManager&&) = default;
    ShaderManager& operator=(ShaderManager&&) = default;

    bool load(asset::ShaderHandle handle);
    void loadAll();

    void setShaderAssetData(asset::ShaderHandle shaderHandle, ShaderAssetData assetData);

    std::optional<ShaderAssetData> getShaderAssetData(asset::ShaderHandle handle) const;
    const std::string& getCompileInfo(asset::ShaderHandle handle) const;
    std::optional<ShaderState> getCompileState(asset::ShaderHandle handle) const;

    bool compile(asset::ShaderHandle handle);
    void compileAll();

    void clear();

  private:
    struct ShaderData {
      std::unique_ptr<Shader> shader{ nullptr };
      ShaderAssetData assetData{};
      ShaderState state{ ShaderState::Uncompiled };
      std::string lastErrorInfo{};
    };

    bool compile(ShaderData& data);

    std::vector<ShaderData> shaderData_{};
    std::unordered_map<asset::AssetId, std::size_t> assetIdToIdx_{};

    ShaderContext ctx_{};
  };

}  // namespace ls::gfx
