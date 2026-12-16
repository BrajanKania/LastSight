#include "ls/core/engine.hpp"

#include <imgui.h>

#include <filesystem>
#include <format>
#include <glm/ext/vector_float4.hpp>
#include <string>

#include "ls/actions/toggle_engine_mode.hpp"
#include "ls/asset/asset_handle.hpp"
#include "ls/asset/asset_manager.hpp"
#include "ls/asset/asset_system.hpp"
#include "ls/asset/asset_types.hpp"
#include "ls/components/entity_name.hpp"
#include "ls/components/prefab_instance.hpp"
#include "ls/core/engine_mode.hpp"
#include "ls/core/scene_manager.hpp"
#include "ls/core/time_system.hpp"
#include "ls/core/window.hpp"
#include "ls/debug/command.hpp"
#include "ls/debug/log_level.hpp"
#include "ls/debug/status_notification.hpp"
#include "ls/ecs/registry.hpp"
#include "ls/ecs/types.hpp"
#include "ls/events/engine_mode_changed.hpp"
#include "ls/events/entity_duplicated.hpp"
#include "ls/events/request_add_component.hpp"
#include "ls/events/request_change_engine_mode.hpp"
#include "ls/events/request_change_scene.hpp"
#include "ls/events/request_change_ui_style.hpp"
#include "ls/events/request_compile_shader.hpp"
#include "ls/events/request_convert_asset_type.hpp"
#include "ls/events/request_create_asset.hpp"
#include "ls/events/request_create_directories.hpp"
#include "ls/events/request_create_entity.hpp"
#include "ls/events/request_create_entity_from_prefab.hpp"
#include "ls/events/request_create_file.hpp"
#include "ls/events/request_decouple_entity_from_prefab.hpp"
#include "ls/events/request_destroy_entity.hpp"
#include "ls/events/request_duplicate_entity.hpp"
#include "ls/events/request_link_entity_to_prefab.hpp"
#include "ls/events/request_move_path.hpp"
#include "ls/events/request_open_asset.hpp"
#include "ls/events/request_overwrite_entity_prefab.hpp"
#include "ls/events/request_quit_engine.hpp"
#include "ls/events/request_reload_shaders.hpp"
#include "ls/events/request_reload_textures.hpp"
#include "ls/events/request_remove_asset.hpp"
#include "ls/events/request_remove_component.hpp"
#include "ls/events/request_remove_path.hpp"
#include "ls/events/request_save_entity_as_prefab.hpp"
#include "ls/events/request_save_scene.hpp"
#include "ls/events/request_sync_component_from_prefab.hpp"
#include "ls/events/request_update_shader_asset.hpp"
#include "ls/events/set_panel_visibility.hpp"
#include "ls/events/toggle_panel.hpp"
#include "ls/events/viewport_resized.hpp"
#include "ls/gfx/shader_manager.hpp"
#include "ls/input/input_context.hpp"
#include "ls/input/types.hpp"
#include "ls/prefab/prefab_manager.hpp"
#include "ls/reflection/reflection_system.hpp"
#include "ls/renderer/material/material_names.hpp"
#include "ls/renderer/render_system.hpp"
#include "ls/serialization/scene_serializer.hpp"
#include "ls/ui/ui_style.hpp"
#include "ls/ui/ui_system.hpp"

namespace ls {

  Engine::Engine()
      : window_(1500, 900),
        assetManager_(getAssetContext()),
        shaderManager_(getShaderContext()),
        prefabManager_(getPrefabContext()),
        sceneManager_(getEngineContext(), window_.getWidth(), window_.getHeight()) {
    reflection_system::registerGeneratedTypes();

    ui_system::init(window_.getSDLWindow(), window_.getOpengGlContext());

    inputManager_.bindKey<action::ToggleEngineMode>(input::Key::Grave, input::KeyModifier::Ctrl);

    sceneManager_.onResize(window_.getWidth(), window_.getHeight());

    assetManager_.loadFromDirectory(asset_system::gameAssetsDir(), true);
    assetManager_.loadFromDirectory(asset_system::engineAssetsDir(), true);
    assetManager_.saveAllMetadata();

    loadTextures();
    loadShaders();
    loadMaterials();
    loadPrefabs();
    registerConsoleCommands();

    eventQueue_.publish(event::EngineModeChanged{});
  }

  Engine::~Engine() { ui_system::shutdown(); }

  void Engine::run() {
    std::uint64_t lastTime{ ls::time_system::ms() };

    while (!window_.shouldClose()) {
      render_system::bindFramebuffer(0);
      render_system::clearColorBuffer();

      std::uint64_t currentTime{ ls::time_system::ms() };
      float dt{ static_cast<float>(currentTime - lastTime) / 1000.f };
      dt = std::min(dt, 0.1f);
      lastTime = currentTime;

      window_.pollEvents();

      statusBar_.update(dt);
      handleInput();

      sceneManager_.update(dt);
      sceneManager_.render();
      renderPipeline_.execute(getEngineContext());

      ui_system::beginFrame();

      editorLayer_.render(getEngineContext(), sceneManager_.getActiveSceneContext());

      sceneManager_.renderUI();

      handleRequest();

      editorLayer_.update(getEngineContext());

      ui_system::endFrame();

      window_.swapBuffers();
      eventQueue_.clear();
    }
  }

  void Engine::handleRequest() {
    for (const auto& event : eventQueue_.getEvents<event::RequestQuitEngine>()) {
      window_.close();
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestChangeScene>()) {
      sceneManager_.changeScene(event.name);
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestChangeEngineMode>()) {
      if (engineMode_ != event.newMode) {
        engineMode_ = event.newMode;
        eventQueue_.publish(
            event::EngineModeChanged{
                .newMode = engineMode_,
            }
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::ViewportResized>()) {
      sceneManager_.onResize(event.newSize.x, event.newSize.y);
      renderPipeline_.onResize(event.newSize.x, event.newSize.y);
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestReloadTextures>()) {
      loadTextures();
      statusBar_.showMessage("Reloaded textures", debug::status_duration::kMedium, debug::LogLevel::Info);
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestReloadShaders>()) {
      loadShaders();
      statusBar_.showMessage("Reloaded shaders", debug::status_duration::kMedium, debug::LogLevel::Info);
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestOpenAsset>()) {
      const auto* assetMetadata{ assetManager_.getAssetMetadata(event.handle) };
      if (assetMetadata && !assetMetadata->path.empty()) {
        externalToolManager_.openInEditor(assetMetadata->path);
      }
    }

    const auto& sceneCtx{ sceneManager_.getActiveSceneContext() };

    for (const auto& event : eventQueue_.getEvents<event::RequestCreateEntity>()) {
      auto entity{ sceneCtx.registry->createEntity() };
      sceneCtx.registry->addComponent(
          entity,
          component::EntityName{
              .name = event.entityName,
          }
      );
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestDuplicateEntity>()) {
      if (sceneCtx.registry->isValidEntity(event.entityToDuplicate)) {
        ecs::EntityId entity{ sceneCtx.registry->duplicateEntity(event.entityToDuplicate) };
        if (entity != ecs::kNullEntity) {
          std::string entityName{ "Entity" };
          if (sceneCtx.registry->hasComponent<component::EntityName>(entity)) {
            auto& name{ sceneCtx.registry->getComponent<component::EntityName>(entity) };
            name.name += "_copy";
            entityName = name.name;
          }

          eventQueue_.publish(
              event::EntityDuplicated{
                  .sourceEntity = event.entityToDuplicate,
                  .newEntity = entity,
              }
          );

          statusBar_.showMessage(
              std::format("Duplicated entity: {}", entityName), debug::status_duration::kMedium, debug::LogLevel::Info
          );
        }
      } else {
        statusBar_.showMessage(
            "Cannot duplicate: No valid entity selected", debug::status_duration::kMedium, debug::LogLevel::Warning
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestDestroyEntity>()) {
      if (sceneCtx.registry->isValidEntity(event.entity)) {
        sceneCtx.registry->destroyEntity(event.entity);
        statusBar_.showMessage("Entity destroyed", debug::status_duration::kShort, debug::LogLevel::Info);
      } else {
        statusBar_.showMessage(
            "Cannot destroy: Non valid entity selected", debug::status_duration::kMedium, debug::LogLevel::Warning
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestSaveScene>()) {
      const std::filesystem::path& path{ asset_system::toAbsolutePath(sceneManager_.getActiveSceneName()) };
      if (serialization::saveScene(path, sceneCtx, getEngineContext())) {
        statusBar_.showMessage(
            std::format("Saved scene: {}", path.string()), debug::status_duration::kLong, debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Failed to save scene: {}", path.string()),
            debug::status_duration::kLong,
            debug::LogLevel::Error
        );
      }
    }

    if (sceneCtx.uiManager != nullptr) {
      for (const auto& event : eventQueue_.getEvents<event::TogglePanel>()) {
        if (sceneCtx.uiManager->hasPanel(event.name)) {
          sceneCtx.uiManager->getPanel(event.name).toggleVisible();
        }
      }

      for (const auto& event : eventQueue_.getEvents<event::SetPanelVisibility>()) {
        if (sceneCtx.uiManager->hasPanel(event.name)) {
          sceneCtx.uiManager->getPanel(event.name).setVisible(event.visible);
        }
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestAddComponent>()) {
      if (!sceneCtx.registry->isValidEntity(event.entity))
        continue;

      auto* set{ sceneCtx.registry->getISparseSetByTypeId(event.typeId) };
      if (set) {
        set->addComponent(event.entity);
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestRemoveComponent>()) {
      auto* set{ sceneCtx.registry->getISparseSetByTypeId(event.typeId) };
      if (set) {
        set->destroyComponent(event.entity);
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestSaveEntityAsPrefab>()) {
      if (prefabManager_.save(event.name, *sceneCtx.registry, event.entity)) {
        statusBar_.showMessage(
            std::format("Saved as prefab: {}", asset_system::prefab(event.name).string()),
            debug::status_duration::kLong,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Cannot save as prefab: {}", event.name),
            debug::status_duration::kMedium,
            debug::LogLevel::Warning
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestOverwriteEntityPrefab>()) {
      auto prefabInfo{ prefabManager_.getPrefabInfo(event.handle) };

      if (prefabInfo && prefabManager_.save(prefabInfo->name, *sceneCtx.registry, event.entity)) {
        statusBar_.showMessage(
            std::format("Overwrote prefab: {}", asset_system::prefab(prefabInfo->name).string()),
            debug::status_duration::kLong,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            "Failed to overwrite prefab: Invalid prefab", debug::status_duration::kMedium, debug::LogLevel::Warning
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestCreateEntityFromPrefab>()) {
      if (event.handle.isValid()) {
        auto prefabInfo{ prefabManager_.getPrefabInfo(event.handle) };
        auto newEntity{ prefabManager_.instantiate(event.handle, *sceneCtx.registry) };
        if (newEntity != ecs::kNullEntity) {
          statusBar_.showMessage(
              std::format("Instantiate {}", prefabInfo ? prefabInfo->name : "Invalid prefab"),
              debug::status_duration::kMedium,
              debug::LogLevel::Info
          );
        } else {
          statusBar_.showMessage(
              std::format("Cannot instantiate: {}", prefabInfo ? prefabInfo->name : "Invalid prefab"),
              debug::status_duration::kMedium,
              debug::LogLevel::Warning
          );
        }
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestDecoupleEntityFromPrefab>()) {
      if (sceneCtx.registry->isValidEntity(event.entity) &&
          sceneCtx.registry->hasComponent<component::PrefabInstance>(event.entity)) {
        sceneCtx.registry->destroyComponent<component::PrefabInstance>(event.entity);
        statusBar_.showMessage("Decoupled entity from prefab", debug::status_duration::kMedium, debug::LogLevel::Info);
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestLinkEntityToPrefab>()) {
      if (sceneCtx.registry->isValidEntity(event.entity)) {
        auto prefabInfo{ prefabManager_.getPrefabInfo(event.handle) };
        if (prefabInfo) {
          if (sceneCtx.registry->hasComponent<component::PrefabInstance>(event.entity)) {
            sceneCtx.registry->getComponent<component::PrefabInstance>(event.entity).handle = event.handle;
          } else {
            sceneCtx.registry->addComponent(event.entity, component::PrefabInstance{ .handle = event.handle });
          }
          statusBar_.showMessage(
              std::format("Link entity to prefab: {}", prefabInfo->name),
              debug::status_duration::kMedium,
              debug::LogLevel::Info
          );
        }
      } else {
        statusBar_.showMessage(
            "Cannot link entity to prefab: Invalid prefab", debug::status_duration::kMedium, debug::LogLevel::Warning
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestSyncComponentFromPrefab>()) {
      if (sceneCtx.registry->isValidEntity(event.entity) &&
          sceneCtx.registry->hasComponent<component::PrefabInstance>(event.entity)) {
        auto prefabInstance{ sceneCtx.registry->getComponent<component::PrefabInstance>(event.entity) };
        auto prefabInfo{ prefabManager_.getPrefabInfo(prefabInstance.handle) };
        if (prefabInfo &&
            prefabManager_.syncComponent(prefabInstance.handle, event.typeId, *sceneCtx.registry, event.entity)) {
          statusBar_.showMessage(
              std::format("Sync entity from prefab: {}", prefabInfo->name),
              debug::status_duration::kMedium,
              debug::LogLevel::Info
          );
        } else {
          statusBar_.showMessage(
              "Failed to sync entity from prefab: Invalid prefab",
              debug::status_duration::kMedium,
              debug::LogLevel::Warning
          );
        }
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestCreateFile>()) {
      if (assetManager_.createFile(event.path)) {
        statusBar_.showMessage(
            std::format("Created file: {}", event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Failed to create file: {}", event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestCreateDirectories>()) {
      if (assetManager_.createDirectories(event.path)) {
        statusBar_.showMessage(
            std::format("Created directories: {}", event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Failed to create directories: {}", event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestCreateAsset>()) {
      const auto handle{ assetManager_.createAsset(event.path, event.name, event.type) };
      if (handle.isValid()) {
        loadAsset(handle);
        statusBar_.showMessage(
            std::format("Created {} in location: {}", event.name, event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format(
                "Failed to create {} of type extension {} in location {}",
                event.name,
                asset_system::assetTypeExtension(event.type),
                event.path.generic_string()
            ),
            debug::status_duration::kLong,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestRemoveAsset>()) {
      if (assetManager_.removeAsset(event.handle)) {
        statusBar_.showMessage(
            std::format("Removed asset: {}", event.handle.id), debug::status_duration::kMedium, debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Failed to remove asset: {}", event.handle.id),
            debug::status_duration::kMedium,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestRemovePath>()) {
      if (assetManager_.removePath(event.path)) {
        statusBar_.showMessage(
            std::format("Removed path: {}", event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Failed to remove path: {}", event.path.generic_string()),
            debug::status_duration::kMedium,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestMovePath>()) {
      if (assetManager_.movePath(event.oldPath, event.newPath)) {
        statusBar_.showMessage(
            std::format("Moved {} to {}", event.oldPath.generic_string(), event.newPath.generic_string()),
            debug::status_duration::kLong,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format("Failed to move {} to {}", event.oldPath.generic_string(), event.newPath.generic_string()),
            debug::status_duration::kLong,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestConvertAssetType>()) {
      if (assetManager_.convertAssetType(event.path, event.type)) {
        statusBar_.showMessage(
            std::format(
                "Converted {} to {}", event.path.generic_string(), asset_system::assetTypeExtension(event.type)
            ),
            debug::status_duration::kMedium,
            debug::LogLevel::Info
        );
      } else {
        statusBar_.showMessage(
            std::format(
                "Failed to convert {} to {}", event.path.generic_string(), asset_system::assetTypeExtension(event.type)
            ),
            debug::status_duration::kMedium,
            debug::LogLevel::Error
        );
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestCompileShader>()) {
      if (shaderManager_.compile(event.handle)) {
        statusBar_.showMessage(std::format("Compiled shader {}", event.handle.id), debug::status_duration::kMedium);
      } else {
        statusBar_.showMessage(
            std::format("Failed to compile shader {}", event.handle.id),
            debug::status_duration::kMedium,
            debug::LogLevel::Error
        );
        console_.log(shaderManager_.getCompileInfo(event.handle), debug::LogLevel::Error);
      }
    }

    for (const auto& event : eventQueue_.getEvents<event::RequestUpdateShaderAsset>()) {
      shaderManager_.setShaderAssetData(event.handle, event.data);
    }
  }

  void Engine::handleInput() {
    ImGuiIO& io{ ImGui::GetIO() };
    const bool isEditorMode{ engineMode_ == EngineMode::Edit };

    input::ConsumedInputState consumedInputState{};

    input::InputContext engineInputCtx{
      .captureKeyboard = false,
      .captureMouse = false,
      .consumedInputState = consumedInputState,
    };
    inputManager_.update(engineInputCtx);

    if (isEditorMode) {
      input::InputContext editorInputCtx{
        .captureKeyboard = io.WantTextInput,
        .captureMouse = false,
        .consumedInputState = consumedInputState,
      };
      editorLayer_.handleInput(getEngineContext(), editorInputCtx);
    }

    const bool blockKeyboardForScene{ isEditorMode && io.WantCaptureKeyboard && !editorLayer_.isViewportFocused() };
    const bool blockMouseForScene{ isEditorMode && io.WantCaptureMouse && !editorLayer_.isViewportHovered() };

    input::InputContext sceneInputCtx{
      .captureKeyboard = blockKeyboardForScene,
      .captureMouse = blockMouseForScene,
      .consumedInputState = consumedInputState,
    };
    sceneManager_.handleInput(sceneInputCtx);

    auto toggleEngineModeActionState{ inputManager_.getActionState<action::ToggleEngineMode>() };
    if (toggleEngineModeActionState == input::ActionState::JustPressed) {
      eventQueue_.publish(
          event::RequestChangeEngineMode{
              .newMode = (engineMode_ == EngineMode::Edit ? EngineMode::Play : EngineMode::Edit),
          }
      );
    }
  }

  void Engine::loadAsset(asset::DynamicAssetHandle handle) {
    switch (handle.getType()) {
      case asset::AssetType::Texture2D:
        textureManager_.load(handle.as<asset::AssetType::Texture2D>(), assetManager_);
        break;
      case asset::AssetType::Shader:
        shaderManager_.load(handle.as<asset::AssetType::Shader>());
        break;
      default:
        break;
    }
  }

  void Engine::loadTextures() {
    textureManager_.clear();
    textureManager_.loadAll(assetManager_);
  }

  void Engine::loadShaders() {
    shaderManager_.clear();
    shaderManager_.loadAll();
    shaderManager_.compileAll();
  }

  void Engine::loadPrefabs() { prefabManager_.loadFromDir(asset_system::gameAssetsDir() / "prefabs"); }

  void Engine::loadMaterials() {
    materialManager_.create(
        material_name::kDefualtLit,
        asset_system::engineShader("default_lit_vertex.glsl"),
        asset_system::engineShader("default_lit_fragment.glsl")
    );

    materialManager_.create(
        material_name::kLit, asset_system::shader("lit_vertex.glsl"), asset_system::shader("lit_fragment.glsl")
    );
    materialManager_.create(
        material_name::kFov, asset_system::shader("fov_vertex.glsl"), asset_system::shader("fov_fragment.glsl")
    );
    materialManager_.create(
        material_name::kPostProcess,
        asset_system::shader("post_process_vertex.glsl"),
        asset_system::shader("post_process_fragment.glsl")
    );
  }

  void Engine::registerConsoleCommands() {
    console_.registerCommand("clear", "clear", [this](debug::CommandArgs) { console_.clear(); });

    console_.registerCommand("exit", "exit", [this](debug::CommandArgs) {
      eventQueue_.publish(event::RequestQuitEngine{});
    });

    console_.registerCommand("set_ui_style", "set_ui_style <int>", [this](debug::CommandArgs args) {
      if (args.size() == 0) {
        return;
      }

      try {
        int style{ std::stoi(args[0]) };
        eventQueue_.publish(event::RequestChangeUIStyle{ .newStyle = static_cast<ui::UIStyle>(style) });
      } catch (...) {
        console_.log("Invalid arguments: set_ui_style <int>", debug::LogLevel::Error);
        return;
      }
    });

    console_.registerCommand("help", "help", [this](debug::CommandArgs) {
      console_.log("Command list:", debug::LogLevel::Info);
      const auto& commands{ console_.getCommands() };
      for (const auto& command : commands) {
        console_.log(std::format(" {}", command.second.description), debug::LogLevel::Info);
      }
    });
  }

}  // namespace ls
