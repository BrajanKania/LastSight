#pragma once

#include <filesystem>

#include "ls/ecs/registry.hpp"
#include "ls/ecs/types.hpp"
#include "ls/serialization/serialization_context.hpp"

namespace ls::serialization {

  bool loadPrefab(
      const std::filesystem::path& path, ecs::Registry& registry, ecs::EntityId targetEntity, SerializationContext ctx
  );
  bool savePrefab(
      const std::filesystem::path& path, ecs::Registry& registry, ecs::EntityId sourceEntity, SerializationContext ctx
  );

}  // namespace ls::serialization
