#pragma once

#include <entt/meta/meta.hpp>
#include <entt/meta/resolve.hpp>
#include <filesystem>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>

#include "ls/asset/asset_system.hpp"
#include "ls/debug/console.hpp"
#include "ls/debug/log_level.hpp"
#include "ls/serialization/serialization_context.hpp"
#include "ls/serialization/serialization_system.hpp"

namespace ls::serialization {

  template <typename TReflected>
  bool loadReflected(const std::filesystem::path& path, TReflected& target, SerializationContext ctx) {
    const auto absPath{ asset_system::toAbsolutePath(path) };
    std::ifstream file(absPath);
    if (!file.is_open()) {
      if (ctx.console) {
        ctx.console->log(
            std::format("[ls::serialization::loadReflected] Failed to open file: {}", path.generic_string()),
            debug::LogLevel::Error
        );
      }

      return false;
    }

    nlohmann::json json;
    try {
      file >> json;
    } catch (const nlohmann::json::parse_error& e) {
      if (ctx.console) {
        ctx.console->log(
            std::format(
                "[ls::serialization::loadReflected] Failed to parse file: {}, error: {}",
                path.generic_string(),
                e.what()
            ),
            debug::LogLevel::Error
        );
      }
      return false;
    }

    entt::meta_any instance = serialization_system::deserializeReflected(entt::resolve<TReflected>(), json, ctx);

    if (auto* data{ instance.try_cast<TReflected>() }) {
      target = *data;
    } else {
      if (ctx.console) {
        ctx.console->log(
            std::format(
                "[ls::serialization::loadReflected] Failed to convert to target type, file: {}", path.generic_string()
            ),
            debug::LogLevel::Error
        );
      }
      return false;
    }

    return true;
  }

  template <typename TReflected>
  bool saveReflected(const std::filesystem::path& path, const TReflected& source, SerializationContext ctx) {
    const auto absPath{ asset_system::toAbsolutePath(path) };

    if (absPath.has_parent_path())
      std::filesystem::create_directories(absPath.parent_path());

    std::ofstream file(absPath);
    if (!file.is_open()) {
      if (ctx.console) {
        ctx.console->log(
            std::format("[ls::serialization::saveReflected] Failed to open file: {}", path.generic_string()),
            debug::LogLevel::Error
        );
      }

      return false;
    }

    nlohmann::json json = serialization_system::serializeReflected(source, ctx);

    file << json.dump(2);
    return true;
  }

}  // namespace ls::serialization
