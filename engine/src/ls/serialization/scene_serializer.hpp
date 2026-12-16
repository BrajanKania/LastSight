#pragma once

#include <entt/meta/resolve.hpp>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "ls/core/engine_context.hpp"
#include "ls/core/scene_context.hpp"

namespace ls::serialization {

  bool loadScene(const std::filesystem::path& path, SceneContext sceneCtx, EngineContext engineCtx);
  bool saveScene(const std::filesystem::path& path, SceneContext sceneCtx, EngineContext engineCtx);

}  // namespace ls::serialization
