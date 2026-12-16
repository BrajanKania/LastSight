#include "ls/serialization/scene_serializer.hpp"

#include <cassert>
#include <format>
#include <fstream>

#include "ls/components/entity_name.hpp"
#include "ls/debug/console.hpp"
#include "ls/debug/log_level.hpp"
#include "ls/ecs/registry.hpp"
#include "ls/serialization/serialization_context.hpp"
#include "ls/serialization/serialization_system.hpp"

namespace ls::serialization {

  bool loadScene(const std::filesystem::path& path, SceneContext sceneCtx, EngineContext engineCtx) {
    assert(sceneCtx.registry != nullptr && "[ls::serialization::loadScene] Requires a valid Registry!");
    assert(engineCtx.textureManager != nullptr && "[ls::serialization::loadScene] Requires a valid TextureManager!");
    assert(engineCtx.prefabManager != nullptr && "[ls::serialization::loadScene] Requires a valid PrefabManager!");
    assert(engineCtx.materialManager != nullptr && "[ls::serialization::loadScene] Requires a valid MaterialManager!");

    std::ifstream file(path);
    if (!file.is_open()) {
      if (engineCtx.console) {
        engineCtx.console->log(
            std::format("[ls::serialization::loadScene] Failed to open scene file: {}", path.generic_string()),
            debug::LogLevel::Error
        );
      }
      return false;
    }

    nlohmann::json sceneJson;
    try {
      file >> sceneJson;
    } catch (const nlohmann::json::parse_error& e) {
      if (engineCtx.console) {
        engineCtx.console->log(
            std::format(
                "[ls::serialization::loadScene]  Failed to parse file: {}. Error: {}\n", path.generic_string(), e.what()
            ),
            debug::LogLevel::Error
        );
      }
      return false;
    }

    if (!sceneJson.contains("entities") || !sceneJson["entities"].is_array()) {
      if (engineCtx.console) {
        engineCtx.console->log(
            std::format(
                "[ls::serialization::loadScene] Incorrect scene format, lacking \"entities\" array, file: {}\n",
                path.string()
            ),
            debug::LogLevel::Error
        );
      }
      return false;
    }

    sceneCtx.registry->clear();

    for (const auto& entityJson : sceneJson["entities"]) {
      auto entity{ sceneCtx.registry->createEntity() };

      if (entityJson.contains("name") && entityJson["name"].is_string()) {
        std::string entityName = entityJson["name"].get<std::string>();
        sceneCtx.registry->addComponent(entity, component::EntityName{ .name = entityName });
      }

      if (!entityJson.contains("components") || !entityJson["components"].is_object())
        continue;

      for (const auto& [componentName, componentJson] : entityJson["components"].items()) {
        if (componentName == "EntityName" && sceneCtx.registry->hasComponent<component::EntityName>(entity)) {
          continue;
        }

        entt::meta_type componentType{ entt::resolve(entt::hashed_string{ componentName.c_str() }) };

        if (!componentType) {
          for (auto [id, type] : entt::resolve()) {
            if (type.name() && type.name() == componentName) {
              componentType = type;
              break;
            }
          }
        }

        if (!componentType) {
          if (engineCtx.console) {
            engineCtx.console->log(
                std::format(
                    "[ls::serialization::loadScene] Invalid component type: {}, file: {}\n",
                    componentName,
                    path.string()
                ),
                debug::LogLevel::Error
            );
          }
          continue;
        }

        entt::meta_any componentInstance;
        if (componentJson.is_null() || (componentJson.is_object() && componentJson.empty())) {
          componentInstance = componentType.construct();
        } else {
          componentInstance = serialization_system::deserializeReflected(
              componentType, componentJson, serialization::SerializationContext{ engineCtx }
          );
          if (!componentInstance) {
            componentInstance = componentType.construct();
          }
        }

        if (!componentInstance) {
          if (engineCtx.console) {
            engineCtx.console->log(
                std::format(
                    "[ls::serialization::loadScene] Failed to create component: {}, file: {}\n",
                    componentName,
                    path.string()
                ),
                debug::LogLevel::Error
            );
          }
          continue;
        }

        auto* set{ sceneCtx.registry->getISparseSetByTypeId(componentType.id()) };
        if (set) {
          set->emplaceMeta(entity, componentInstance);
        } else {
          if (engineCtx.console) {
            engineCtx.console->log(
                std::format(
                    "[ls::serialization::loadScene] Failed to get SparseSet for component: {}, file: {}\n",
                    componentName,
                    path.string()
                ),
                debug::LogLevel::Error
            );
          }
        }
      }
    }

    return true;
  }

  bool saveScene(const std::filesystem::path& path, SceneContext sceneCtx, EngineContext engineCtx) {
    assert(sceneCtx.registry != nullptr && "[ls::serialization::saveScene] requires a valid Registry!");
    assert(engineCtx.textureManager != nullptr && "[ls::serialization::saveScene] requires a valid TextureManager!");
    assert(engineCtx.prefabManager != nullptr && "[ls::serialization::saveScene] requires a valid PrefabManager!");
    assert(engineCtx.materialManager != nullptr && "[ls::serialization::saveScene] requires a valid MaterialManager!");

    nlohmann::json sceneJson = nlohmann::json::object();
    nlohmann::json entitiesArray = nlohmann::json::array();

    for (ecs::EntityId entity : sceneCtx.registry->view<component::EntityName>()) {
      if (!sceneCtx.registry->isValidEntity(entity))
        continue;

      nlohmann::json entityJson = nlohmann::json::object();
      nlohmann::json componentsJson = nlohmann::json::object();

      for (auto [typeId, type] : entt::resolve()) {
        auto* set{ sceneCtx.registry->getISparseSetByTypeId(typeId) };
        if (!set)
          continue;

        void* rawComponent{ set->getRawComponent(entity) };
        if (!rawComponent)
          continue;

        entt::meta_any componentAny{ type.from_void(rawComponent) };

        const char* componentName{ type.name() ? type.name() : "Unknown component" };

        componentsJson[componentName] =
            serialization_system::serializeReflected(componentAny, serialization::SerializationContext{ engineCtx });
      }

      entityJson["name"] = sceneCtx.registry->getComponent<component::EntityName>(entity).name;
      entityJson["components"] = componentsJson;
      entitiesArray.push_back(entityJson);
    }

    sceneJson["entities"] = entitiesArray;

    if (path.has_parent_path()) {
      std::filesystem::create_directories(path.parent_path());
    }

    std::ofstream file(path);

    if (!file.is_open()) {
      if (engineCtx.console) {
        engineCtx.console->log(
            std::format("[ls::serialization::saveScene] Failed to open scene file: {}", path.generic_string()),
            debug::LogLevel::Error
        );
      }
      return false;
    }

    file << sceneJson.dump(2);
    file.close();
    return true;
  }

}  // namespace ls::serialization
