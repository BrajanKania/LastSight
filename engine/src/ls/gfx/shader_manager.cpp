#include "ls/gfx/shader_manager.hpp"

#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ls/asset/asset_handle.hpp"
#include "ls/asset/asset_manager.hpp"
#include "ls/asset/asset_types.hpp"
#include "ls/gfx/shader_types.hpp"
#include "ls/serialization/reflected_serializer.hpp"

namespace ls::gfx {

  bool ShaderManager::load(asset::ShaderHandle handle) {
    if (!handle.isValid())
      return false;

    const auto* metadata{ ctx_.assetManager->getAssetMetadata(handle) };
    if (!metadata)
      return false;

    ShaderAssetData assetData{};
    if (!serialization::loadReflected(metadata->path, assetData, ctx_)) {
      return false;
    }
    ShaderData data{
      .assetData = assetData,
    };

    const std::size_t idx{ shaderData_.size() };
    shaderData_.push_back(std::move(data));
    assetIdToIdx_[handle.id] = idx;

    return true;
  }

  void ShaderManager::loadAll() {
    assert(ctx_.assetManager != nullptr && "[ls::gfx::ShaderManager::loadAll] Requires a valid AssetManager.");
    for (const auto& metadata : ctx_.assetManager->getAssetMetadataOfType(asset::ShaderHandle::getType())) {
      load(asset::ShaderHandle{ .id = metadata.id });
    }
  }

  void ShaderManager::setShaderAssetData(asset::ShaderHandle shaderHandle, ShaderAssetData assetData) {
    assert(
        ctx_.assetManager != nullptr && "[ls::gfx::ShaderManager::setShaderAssetData] Requires a valid AssetManager."
    );
    if (!shaderHandle.isValid())
      return;

    auto it{ assetIdToIdx_.find(shaderHandle.id) };
    if (it == assetIdToIdx_.end())
      return;

    shaderData_[it->second].assetData = assetData;
    const auto* shaderMetadata{ ctx_.assetManager->getAssetMetadata(shaderHandle) };
    if (shaderMetadata) {
      serialization::saveReflected(shaderMetadata->path, shaderData_[it->second].assetData, ctx_);
    }
  }

  std::optional<ShaderAssetData> ShaderManager::getShaderAssetData(asset::ShaderHandle handle) const {
    if (!handle.isValid())
      return std::nullopt;

    auto it{ assetIdToIdx_.find(handle.id) };
    if (it != assetIdToIdx_.end()) {
      return shaderData_[it->second].assetData;
    }

    return std::nullopt;
  }

  const std::string& ShaderManager::getCompileInfo(asset::ShaderHandle handle) const {
    static const std::string kEmpty{};
    if (!handle.isValid())
      return kEmpty;

    const auto it{ assetIdToIdx_.find(handle.id) };
    return (it != assetIdToIdx_.end()) ? shaderData_[it->second].lastErrorInfo : kEmpty;
  }

  std::optional<ShaderState> ShaderManager::getCompileState(asset::ShaderHandle handle) const {
    if (!handle.isValid())
      return std::nullopt;

    auto it{ assetIdToIdx_.find(handle.id) };
    if (it == assetIdToIdx_.end())
      return std::nullopt;

    return shaderData_[it->second].state;
  }

  bool ShaderManager::compile(asset::ShaderHandle handle) {
    if (!handle.isValid())
      return false;

    auto it{ assetIdToIdx_.find(handle.id) };
    if (it == assetIdToIdx_.end())
      return false;

    return compile(shaderData_[it->second]);
  }

  void ShaderManager::compileAll() {
    for (auto& data : shaderData_) {
      if (!compile(data)) {
        if (ctx_.console) {
          ctx_.console->log(data.lastErrorInfo, debug::LogLevel::Error);
        }
      }
    }
  }

  void ShaderManager::clear() {
    shaderData_.clear();
    assetIdToIdx_.clear();
  }

  bool ShaderManager::compile(ShaderData& data) {
    data.lastErrorInfo.clear();
    if (!data.assetData.vertexShaderSourceHandle.isValid() || !data.assetData.fragmentShaderSourceHandle.isValid()) {
      data.shader.reset();
      data.state = ShaderState::MissingSource;
      data.lastErrorInfo = "Missing vertex or fragment shader source.";
      return false;
    }

    const auto* vertexShaderSourceMetadata{
      ctx_.assetManager->getAssetMetadata(data.assetData.vertexShaderSourceHandle)
    };
    const auto* fragmentShaderSourceMetadata{
      ctx_.assetManager->getAssetMetadata(data.assetData.fragmentShaderSourceHandle)
    };

    if (!vertexShaderSourceMetadata || !fragmentShaderSourceMetadata) {
      data.shader.reset();
      data.state = ShaderState::MissingSource;
      data.lastErrorInfo = "Shader source metadata not found.";
      return false;
    }

    try {
      auto newShader{ std::make_unique<Shader>(vertexShaderSourceMetadata->path, fragmentShaderSourceMetadata->path) };
      data.shader = std::move(newShader);
      data.state = ShaderState::Ready;
      data.lastErrorInfo.clear();
      return true;
    } catch (const std::exception& e) {
      data.shader.reset();
      data.state = ShaderState::CompileError;
      data.lastErrorInfo = e.what();
      return false;
    } catch (...) {
      data.shader.reset();
      data.state = ShaderState::CompileError;
      data.lastErrorInfo = "Unknown error during Shader compilation.";
      return false;
    }
  }

}  // namespace ls::gfx
