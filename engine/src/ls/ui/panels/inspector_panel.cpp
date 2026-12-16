#include "ls/ui/panels/inspector_panel.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <entt/core/fwd.hpp>
#include <entt/meta/meta.hpp>
#include <entt/meta/resolve.hpp>
#include <format>
#include <glm/glm.hpp>
#include <string>

#include "ls/asset/asset_handle.hpp"
#include "ls/asset/asset_manager.hpp"
#include "ls/asset/asset_system.hpp"
#include "ls/asset/asset_types.hpp"
#include "ls/components/prefab_instance.hpp"
#include "ls/core/engine_context.hpp"
#include "ls/dispatch/event_queue.hpp"
#include "ls/ecs/registry.hpp"
#include "ls/ecs/types.hpp"
#include "ls/events/request_add_component.hpp"
#include "ls/events/request_compile_shader.hpp"
#include "ls/events/request_decouple_entity_from_prefab.hpp"
#include "ls/events/request_link_entity_to_prefab.hpp"
#include "ls/events/request_overwrite_entity_prefab.hpp"
#include "ls/events/request_remove_component.hpp"
#include "ls/events/request_save_entity_as_prefab.hpp"
#include "ls/events/request_sync_component_from_prefab.hpp"
#include "ls/events/request_update_shader_asset.hpp"
#include "ls/gfx/shader_manager.hpp"
#include "ls/prefab/prefab_handle.hpp"
#include "ls/prefab/prefab_manager.hpp"
#include "ls/reflection/reflection_system.hpp"
#include "ls/renderer/material/material_handle.hpp"
#include "ls/renderer/material/material_manager.hpp"
#include "ls/ui/panels/panel_names.hpp"
#include "ls/ui/ui_context.hpp"

namespace ls::ui {

  namespace {

    bool renderAssetCombo(
        const char* label,
        ls::asset::AssetId& selectedId,
        ls::asset::AssetType assetType,
        const ls::asset::AssetManager& assetManager
    ) {
      bool valueChanged{ false };

      const auto* selectedMetadata{ assetManager.getAssetMetadata(asset::DynamicAssetHandle(selectedId, assetType)) };
      const std::string previewText{ selectedMetadata ? ls::asset_system::baseFilename(selectedMetadata->path)
                                                      : "None" };

      if (ImGui::BeginCombo(label, previewText.c_str())) {
        const bool isNoneSelected{ selectedId == ls::asset::kNullAsset };
        if (ImGui::Selectable("None", isNoneSelected)) {
          if (!isNoneSelected) {
            selectedId = ls::asset::kNullAsset;
            valueChanged = true;
          }
        }
        if (isNoneSelected) {
          ImGui::SetItemDefaultFocus();
        }

        ImGui::Separator();

        int assetIdx{ 0 };
        for (const auto& assetMetadata : assetManager.getAssetMetadataOfType(assetType)) {
          ImGui::PushID(assetIdx++);

          const std::string displayName{ ls::asset_system::baseFilename(assetMetadata.path) };
          const bool isSelected{ selectedId == assetMetadata.id };

          if (ImGui::Selectable(displayName.c_str(), isSelected)) {
            if (!isSelected) {
              selectedId = assetMetadata.id;
              valueChanged = true;
            }
          }

          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", assetMetadata.path.generic_string().c_str());
          }

          if (isSelected) {
            ImGui::SetItemDefaultFocus();
          }

          ImGui::PopID();
        }

        ImGui::EndCombo();
      }

      return valueChanged;
    }

  }  // namespace

  void InspectorPanel::render(const UIContext& ctx) {
    assert(ctx.selectionCtx != nullptr && "[InspectorPanel] Requires a valid SelectionContext!");

    if (ctx.selectionCtx->isSelectedEntity() &&
        !ctx.sceneCtx.registry->isValidEntity(ctx.selectionCtx->selectedEntity)) {
      ctx.selectionCtx->clear();
    }

    if (ctx.selectionCtx->isSelectedAsset() &&
        ctx.engineCtx.assetManager->getAssetMetadata(ctx.selectionCtx->selectedAssetHandle) == nullptr) {
      ctx.selectionCtx->clear();
    }

    {  // Render Modals
      renderAddComponentModal(ctx);
      renderSaveAsPrefabModal(ctx);
      renderLinkToPrefabModal(ctx);
      renderSyncFromPrefabModal(ctx);
    }

    ImGuiWindowFlags flags{ ImGuiWindowFlags_MenuBar };

    if (ImGui::Begin(ui::panel::kInspector, &visible_, flags)) {
      if (ctx.selectionCtx->isSelectedEntity()) {
        renderEntityInspectorMenuBar(ctx);
        renderEntityInspector(ctx);
      } else if (ctx.selectionCtx->isSelectedAsset()) {
        renderAssetInspectorMenuBar(ctx);
        renderAssetInspector(ctx);
      } else {
        ImGui::TextDisabled("Select an entity or asset to inspect properties.");
      }
    }
    ImGui::End();
  }

  void InspectorPanel::renderEntityInspectorMenuBar(const UIContext& ctx) {
    assert(
        ctx.selectionCtx != nullptr &&
        "[ui::InspectorPanel::renderEntityInspectorMenuBar] Requires a valid SelectionContext."
    );
    assert(
        ctx.selectionCtx->isSelectedEntity() &&
        "[ui::InspectorPanel::renderEntityInspectorMenuBar] No selected a valid entity."
    );
    assert(
        ctx.engineCtx.eventQueue != nullptr &&
        "[ui::InspectorPanel::renderEntityInspectorMenuBar] Requires a valid EventQueue."
    );

    if (ImGui::BeginMenuBar()) {
      if (ImGui::MenuItem("Add Component", nullptr, false)) {
        shouldOpenAddModal_ = true;
      }

      bool isSelectedEntityPrefabInstance{
        ctx.sceneCtx.registry->hasComponent<component::PrefabInstance>(ctx.selectionCtx->selectedEntity) &&
        ctx.sceneCtx.registry->getComponent<component::PrefabInstance>(ctx.selectionCtx->selectedEntity)
            .handle.isValid()
      };

      if (ImGui::BeginMenu("Prefab")) {
        if (ImGui::MenuItem("Sync", nullptr, false, isSelectedEntityPrefabInstance)) {
          shouldOpenSyncFromPrefabModal_ = true;
        }
        if (ImGui::MenuItem("Overwrite", nullptr, false, isSelectedEntityPrefabInstance)) {
          auto prefabInstance{
            ctx.sceneCtx.registry->getComponent<component::PrefabInstance>(ctx.selectionCtx->selectedEntity)
          };

          ctx.engineCtx.eventQueue->publish(
              event::RequestOverwriteEntityPrefab{
                  .handle = prefabInstance.handle,
                  .entity = ctx.selectionCtx->selectedEntity,
              }
          );
        }
        if (ImGui::MenuItem("Decouple", nullptr, false, isSelectedEntityPrefabInstance)) {
          ctx.engineCtx.eventQueue->publish(
              event::RequestDecoupleEntityFromPrefab{ .entity = ctx.selectionCtx->selectedEntity }
          );
        }
        ImGui::Separator();
        if (ImGui::MenuItem(
                "Link to Prefab", nullptr, isSelectedEntityPrefabInstance, !isSelectedEntityPrefabInstance
            )) {
          shouldOpenLinkToPrefabModal_ = true;
        }
        if (ImGui::MenuItem("Save as Prefab", nullptr, false)) {
          shouldOpenSaveAsPrefabModal_ = true;
        }
        ImGui::EndMenu();
      }

      if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Hide Read Only", nullptr, &hideReadOnly_);
        ImGui::MenuItem("Hide Transient", nullptr, &hideTransient_);

        ImGui::EndMenu();
      }

      ImGui::EndMenuBar();
    }
  }

  void InspectorPanel::renderAssetInspectorMenuBar(const UIContext& ctx) {
    assert(
        ctx.selectionCtx != nullptr &&
        "[ui::InspectorPanel::renderAssetInspectorMenuBar] Requires a valid SelectionContext."
    );
    assert(
        ctx.selectionCtx->isSelectedAsset() &&
        "[ui::InspectorPanel::renderAssetInspectorMenuBar] No selected a valid entity."
    );
    assert(
        ctx.engineCtx.eventQueue != nullptr &&
        "[ui::InspectorPanel::renderassetInspectorMenuBar] Requires a valid EventQueue!"
    );

    if (ImGui::BeginMenuBar()) {
      if (ImGui::MenuItem("Delete")) {
      }
      ImGui::EndMenuBar();
    }
  }

  void InspectorPanel::renderEntityInspector(const UIContext& ctx) {
    assert(
        ctx.sceneCtx.registry != nullptr && "[ui::InspectorPanel::renderEntityInspector] Requires a valid Registry."
    );
    assert(
        ctx.engineCtx.prefabManager != nullptr &&
        "[ui::InspectorPanel::renderEntityInspector] Requires a valid PrefabManager."
    );
    assert(
        ctx.engineCtx.materialManager != nullptr &&
        "[ui::InspectorPanel::renderEntityInspector] Requires a valid MaterialManager."
    );
    assert(
        ctx.engineCtx.assetManager != nullptr &&
        "[ui::InspectorPanel::renderEntityInspector] Requires a valid AssetManager."
    );
    assert(
        ctx.selectionCtx != nullptr && "[ui::InspectorPanel::renderEntityInspector] Requires a valid SelectionContext."
    );
    assert(
        ctx.selectionCtx->isSelectedEntity() &&
        "[ui::InspectorPanel::renderEntityInspector] No selected a valid entity."
    );

    renderFilterBar("Search components...");

    ImGui::BeginChild("InspectorRegion");

    if (ctx.sceneCtx.registry->isValidEntity(ctx.selectionCtx->selectedEntity)) {
      inspectEntity(ctx, ctx.selectionCtx->selectedEntity);

      if (ImGui::BeginPopupContextWindow(
              "InspectorBlankContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems
          )) {
        if (ImGui::MenuItem("Add Component")) {
          shouldOpenAddModal_ = true;
        }
        ImGui::EndPopup();
      }
    } else {
      ImGui::Text("Select an entity from the list");
    }

    ImGui::EndChild();
  }

  void InspectorPanel::renderAssetInspector(const UIContext& ctx) {
    renderFilterBar("Search properties...");

    if (!ctx.selectionCtx->isSelectedAsset())
      return;

    inspectAsset(ctx);
  }

  void InspectorPanel::inspectEntity(const UIContext& ctx, const ecs::EntityId entity) {
    for (auto [typeId, type] : entt::resolve()) {
      const reflection_system::ComponentInfo* componentInfo{ type.custom() };

      if (componentInfo && !componentInfo->isComponent)
        continue;

      auto* set{ ctx.sceneCtx.registry->getISparseSetByTypeId(typeId) };
      if (!set)
        continue;

      void* rawComponent{ set->getRawComponent(entity) };
      if (!rawComponent)
        continue;

      entt::meta_any anyComponent{ type.from_void(rawComponent) };

      const char* headerName{ componentInfo && componentInfo->displayName ? componentInfo->displayName
                              : type.name()                               ? type.name()
                                                                          : "Unknown" };

      if (!filterComponent(headerName))
        continue;

      bool isHeaderOpen{ ImGui::CollapsingHeader(headerName) };

      if (ImGui::BeginPopupContextItem()) {
        if (ImGui::MenuItem("Remove Component")) {
          ctx.engineCtx.eventQueue->publish(
              event::RequestRemoveComponent{
                  .entity = ctx.selectionCtx->selectedEntity,
                  .typeId = typeId,
              }
          );
        }
        ImGui::EndPopup();
      }

      if (isHeaderOpen) {
        ImGui::PushID(static_cast<int>(typeId));
        inspectObject(ctx.engineCtx, anyComponent, false);
        ImGui::PopID();
      }
    }
  }

  void InspectorPanel::inspectAsset(const UIContext& ctx) {
    const auto selectedAssetHandle{ ctx.selectionCtx->selectedAssetHandle };

    if (selectedAssetHandle.getType() == asset::AssetType::Shader) {
      const auto selectedShaderHandle{ selectedAssetHandle.as<asset::AssetType::Shader>() };
      const auto currentAssetData{ ctx.engineCtx.shaderManager->getShaderAssetData(selectedShaderHandle) };
      if (currentAssetData.has_value()) {
        gfx::ShaderAssetData editableData{ currentAssetData.value() };
        entt::meta_any editableDataAny{ entt::forward_as_meta(editableData) };
        if (inspectObject(ctx.engineCtx, editableDataAny, true)) {
          ctx.engineCtx.eventQueue->publish(
              event::RequestUpdateShaderAsset{
                  .handle = selectedShaderHandle,
                  .data = editableData,
              }
          );
        }

        ImGui::Separator();

        if (ImGui::Button("Compile##CompileShader")) {
          ctx.engineCtx.eventQueue->publish(
              event::RequestCompileShader{
                  .handle = selectedShaderHandle,
              }
          );
        }

        const auto compileState{ ctx.engineCtx.shaderManager->getCompileState(selectedShaderHandle) };
        if (compileState.has_value()) {
          entt::meta_any compileStateAny{ entt::forward_as_meta(compileState.value()) };

          for (const auto [id, data] : compileStateAny.type().data()) {
            if (data.get({}) == compileStateAny) {
              const reflection_system::PropertyInfo* propInfo{ data.custom() };
              const char* label{ (propInfo && propInfo->displayName) ? propInfo->displayName
                                                                     : (data.name() ? data.name() : "Unnamed") };

              ImGui::SameLine();
              ImGui::AlignTextToFramePadding();
              ImGui::TextDisabled("Status:");
              ImGui::SameLine();
              ImGui::Text("%s", label);
              break;
            }
          }
        }

        const std::string& compileInfo{ ctx.engineCtx.shaderManager->getCompileInfo(selectedShaderHandle) };
        if (!compileInfo.empty()) {
          ImGui::Spacing();
          ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
          ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.85f, 0.25f, 0.25f, 0.85f));

          ImGui::InputTextMultiline(
              "##ShaderCompileLog",
              const_cast<char*>(compileInfo.c_str()),
              compileInfo.size() + 1,
              ImVec2(-FLT_MIN, 160.0f),
              ImGuiInputTextFlags_ReadOnly
          );

          ImGui::PopStyleColor();
          ImGui::PopStyleVar();
        }
      }
    }
  }

  bool InspectorPanel::inspectObject(const EngineContext& ctx, entt::meta_any& owner, bool filterByName) {
    bool anyChanged{ false };

    ImGuiTableFlags tableFlags{ ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                                ImGuiTableFlags_SizingStretchProp };

    if (ImGui::BeginTable("PropertiesTable", 2, tableFlags)) {
      ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.35f);
      ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.65f);

      for (auto&& [id, data] : owner.type().data()) {
        const reflection_system::PropertyInfo* propInfo{ data.custom() };

        if (!filterProperty(propInfo))
          continue;

        const char* label{ (propInfo && propInfo->displayName) ? propInfo->displayName
                                                               : (data.name() ? data.name() : "Unnamed") };

        if (filterByName && !filterProperty(label))
          continue;

        ImGui::PushID(static_cast<int>(id));
        ImGui::TableNextRow();

        ImGui::TableNextColumn();
        ImGui::TextUnformatted(label);

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.f);
        if (inspectProperty(ctx, owner, data)) {
          anyChanged = true;
        }

        ImGui::PopID();
      }

      ImGui::EndTable();
    }

    return anyChanged;
  }

  bool InspectorPanel::inspectProperty(const EngineContext& ctx, entt::meta_any& owner, entt::meta_data data) {
    const ls::reflection_system::PropertyInfo* propertyInfo{ data.custom() };
    const bool isReadOnly{ propertyInfo ? propertyInfo->readOnly : false };
    const bool isColor{ propertyInfo ? propertyInfo->color : false };
    const float step{ propertyInfo ? propertyInfo->step : 0.05f };
    const bool hasRange{ propertyInfo ? propertyInfo->range : false };
    const float rangeMin{ propertyInfo ? propertyInfo->rangeMin : 0.f };
    const float rangeMax{ propertyInfo ? propertyInfo->rangeMax : 1.f };

    const char* label{ (propertyInfo && propertyInfo->displayName) ? propertyInfo->displayName
                                                                   : (data.name() ? data.name() : "Unnamed") };

    entt::meta_any value{ data.get(owner) };

    if (!value)
      return false;

    bool valueChanged{ false };

    if (isReadOnly) {
      ImGui::BeginDisabled(true);
    }

    std::string hiddenLabel{ std::format("##{}", label) };

    auto valueType{ value.type() };

    if (valueType == entt::resolve<asset::TextureHandle>()) {
      auto handle{ value.cast<asset::TextureHandle>() };
      if (renderAssetCombo(hiddenLabel.c_str(), handle.id, asset::AssetType::Texture2D, *ctx.assetManager)) {
        value = handle;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<asset::ShaderSourceHandle>()) {
      auto handle{ value.cast<asset::ShaderSourceHandle>() };
      if (renderAssetCombo(hiddenLabel.c_str(), handle.id, asset::AssetType::ShaderSource, *ctx.assetManager)) {
        value = handle;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<asset::ShaderHandle>()) {
      auto handle{ value.cast<asset::ShaderHandle>() };
      if (renderAssetCombo(hiddenLabel.c_str(), handle.id, asset::AssetType::Shader, *ctx.assetManager)) {
        value = handle;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<asset::MaterialHandle>()) {
      auto handle{ value.cast<asset::MaterialHandle>() };
      if (renderAssetCombo(hiddenLabel.c_str(), handle.id, asset::AssetType::Shader, *ctx.assetManager)) {
        value = handle;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<asset::PrefabHandle>()) {
      auto handle{ value.cast<asset::PrefabHandle>() };
      if (renderAssetCombo(hiddenLabel.c_str(), handle.id, asset::AssetType::Shader, *ctx.assetManager)) {
        value = handle;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<renderer::MaterialHandle>()) {
      renderer::MaterialHandle handle{ value.cast<renderer::MaterialHandle>() };
      std::string materialName{ ctx.materialManager->getName(handle) };

      if (ImGui::BeginCombo(hiddenLabel.c_str(), materialName.empty() ? "None" : materialName.c_str())) {
        int textureIdx{ 0 };
        for (const auto& name : ctx.materialManager->getNames()) {
          ImGui::PushID(textureIdx++);
          const char* displayName{ name.empty() ? "None" : name.c_str() };

          bool isSelected{ materialName == name };
          if (ImGui::Selectable(displayName, isSelected)) {
            value = ctx.materialManager->getHandle(name);
            valueChanged = true;
          }

          if (isSelected) {
            ImGui::SetItemDefaultFocus();
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
    } else if (valueType == entt::resolve<prefab::PrefabHandle>()) {
      prefab::PrefabHandle handle{ value.cast<prefab::PrefabHandle>() };
      auto prefabInfo{ ctx.prefabManager->getPrefabInfo(handle) };
      std::string prefabName{ prefabInfo ? prefabInfo->name : "Unnamed" };

      if (ImGui::BeginCombo(hiddenLabel.c_str(), prefabName.c_str())) {
        int prefabIdx{ 0 };
        for (const auto& name : ctx.prefabManager->getNames()) {
          ImGui::PushID(prefabIdx++);
          const char* displayName{ name.empty() ? "None" : name.c_str() };

          bool isSelected{ prefabName == name };
          if (ImGui::Selectable(displayName, isSelected)) {
            value = ctx.prefabManager->getHandle(name);
            valueChanged = true;
          }

          if (isSelected) {
            ImGui::SetItemDefaultFocus();
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
    } else if (valueType == entt::resolve<bool>()) {
      bool val{ value.cast<bool>() };
      if (ImGui::Checkbox(hiddenLabel.c_str(), &val)) {
        value = val;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<float>()) {
      float val{ value.cast<float>() };
      if (hasRange && ImGui::DragFloat(hiddenLabel.c_str(), &val, step, rangeMin, rangeMax)) {
        value = val;
        valueChanged = true;
      } else if (!hasRange && ImGui::DragFloat(hiddenLabel.c_str(), &val, step)) {
        value = val;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<int>()) {
      int val{ value.cast<int>() };
      if (ImGui::DragInt(hiddenLabel.c_str(), &val, (int)step)) {
        value = val;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<std::uint32_t>()) {
      std::uint32_t val{ value.cast<std::uint32_t>() };
      if (ImGui::DragScalar(hiddenLabel.c_str(), ImGuiDataType_U32, &val, (int)step)) {
        value = val;
        valueChanged = true;
      }
    } else if (valueType == entt::resolve<std::size_t>()) {
      std::size_t val{ value.cast<std::size_t>() };
      if (ImGui::DragScalar(hiddenLabel.c_str(), ImGuiDataType_U64, &val, (int)step)) {
        value = val;
        valueChanged = true;
      }
    } else if (auto* str{ value.try_cast<std::string>() }) {
      char buffer[256];
      std::strncpy(buffer, str->c_str(), sizeof(buffer));
      buffer[sizeof(buffer) - 1] = '\0';
      if (ImGui::InputText(hiddenLabel.c_str(), buffer, sizeof(buffer))) {
        value = std::string(buffer);
        valueChanged = true;
      }
    } else if (auto* vec{ value.try_cast<glm::vec2>() }) {
      if (ImGui::DragFloat2(hiddenLabel.c_str(), &vec->x, step)) {
        valueChanged = true;
      }
    } else if (auto* vec{ value.try_cast<glm::vec3>() }) {
      if (isColor) {
        if (ImGui::ColorEdit3(hiddenLabel.c_str(), &vec->x)) {
          valueChanged = true;
        }
      } else if (ImGui::DragFloat3(hiddenLabel.c_str(), &vec->x, step)) {
        valueChanged = true;
      }
    } else if (auto* vec{ value.try_cast<glm::vec4>() }) {
      if (isColor) {
        if (ImGui::ColorEdit4(hiddenLabel.c_str(), &vec->x)) {
          valueChanged = true;
        }
      } else if (ImGui::DragFloat4(hiddenLabel.c_str(), &vec->x, step)) {
        valueChanged = true;
      }
    } else if (valueType.is_enum()) {
      std::string currentEnumName{ "Unknown" };

      for (auto [subDataId, enumData] : valueType.data()) {
        entt::meta_any enumVal{ enumData.get({}) };
        if (enumVal == value) {
          currentEnumName = enumData.name() ? enumData.name() : "Unknown";
          break;
        }
      }

      if (ImGui::BeginCombo(hiddenLabel.c_str(), currentEnumName.c_str())) {
        for (auto [subDataId, enumData] : valueType.data()) {
          ImGui::PushID(static_cast<int>(subDataId));
          entt::meta_any enumVal{ enumData.get({}) };
          const char* itemName{ enumData.name() ? enumData.name() : "Unnamed" };
          const bool isSelected{ enumVal == value };

          if (ImGui::Selectable(itemName, isSelected)) {
            value = enumVal;
            valueChanged = true;
          }

          if (isSelected) {
            ImGui::SetItemDefaultFocus();
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
    } else if (valueType.data().begin() != valueType.data().end()) {
      if (ImGui::TreeNode(hiddenLabel.c_str())) {
        for (auto [subDataId, subData] : valueType.data()) {
          ImGui::PushID(static_cast<int>(subDataId));
          if (inspectProperty(ctx, value, subData)) {
            valueChanged = true;
          }
          ImGui::PopID();
        }
        ImGui::TreePop();
      }
    }

    if (isReadOnly) {
      ImGui::EndDisabled();
    }

    if (valueChanged && !isReadOnly) {
      data.set(owner, value);
    }

    return valueChanged && !isReadOnly;
  }

  void InspectorPanel::renderAddComponentModal(const UIContext& ctx) {
    if (shouldOpenAddModal_) {
      ImGui::OpenPopup("Add Component");
      shouldOpenAddModal_ = false;
      selectedComponentsToAdd_.clear();
      addComponentFilter_[0] = '\0';
    }

    if (ImGui::BeginPopupModal("Add Component", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::SetNextItemWidth(-1.f);
      ImGui::InputTextWithHint(
          "##SearchComponent", "Search component...", addComponentFilter_, sizeof(addComponentFilter_)
      );
      ImGui::Separator();

      ImGui::BeginChild("ComponentListRegion", ImVec2(350.0f, 300.0f), ImGuiChildFlags_Borders);

      std::string filterLower{ addComponentFilter_ };
      std::transform(filterLower.begin(), filterLower.end(), filterLower.begin(), [](unsigned char ch) {
        return std::tolower(ch);
      });

      for (auto [typeId, type] : entt::resolve()) {
        const reflection_system::ComponentInfo* componentInfo{ type.custom() };

        if (componentInfo && !componentInfo->isComponent)
          continue;

        auto* set{ ctx.sceneCtx.registry->getISparseSetByTypeId(typeId) };

        if (!set)
          continue;

        if (set->hasComponent(ctx.selectionCtx->selectedEntity))
          continue;

        const char* typeName{ componentInfo->displayName ? componentInfo->displayName
                              : type.name()              ? type.name()
                                                         : "Unknown" };
        std::string nameLower{ typeName };
        std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(), [](unsigned char ch) {
          return std::tolower(ch);
        });

        if (!filterLower.empty() && nameLower.find(filterLower) == std::string::npos) {
          continue;
        }

        auto it{ std::find(selectedComponentsToAdd_.begin(), selectedComponentsToAdd_.end(), typeId) };
        bool isSelected{ it != selectedComponentsToAdd_.end() };

        if (ImGui::Checkbox(typeName, &isSelected)) {
          if (isSelected) {
            selectedComponentsToAdd_.push_back(typeId);
          } else {
            selectedComponentsToAdd_.erase(it);
          }
        }
      }
      ImGui::EndChild();

      ImGui::Separator();

      const bool hasComponentsSelected{ !selectedComponentsToAdd_.empty() };
      const float availWidth{ ImGui::GetContentRegionAvail().x };
      const float buttonWidth{ availWidth * 0.25f };
      const float spacing{ ImGui::GetStyle().ItemSpacing.x };
      const float totalButtonWidth{ 2.f * buttonWidth + spacing };

      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + availWidth - totalButtonWidth);

      {  // Add button
        if (!hasComponentsSelected)
          ImGui::BeginDisabled();

        if (ImGui::Button("Add", ImVec2(buttonWidth, 0.0f))) {
          for (auto typeId : selectedComponentsToAdd_) {
            ctx.engineCtx.eventQueue->publish(
                event::RequestAddComponent{
                    .entity = ctx.selectionCtx->selectedEntity,
                    .typeId = typeId,
                }
            );
          }
          selectedComponentsToAdd_.clear();
          addComponentFilter_[0] = '\0';
          ImGui::CloseCurrentPopup();
        }

        if (!hasComponentsSelected)
          ImGui::EndDisabled();
      }

      ImGui::SameLine();

      if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f))) {
        selectedComponentsToAdd_.clear();
        addComponentFilter_[0] = '\0';
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }
  }

  void InspectorPanel::renderSaveAsPrefabModal(const UIContext& ctx) {
    if (shouldOpenSaveAsPrefabModal_) {
      ImGui::OpenPopup("Save as Prefab");
      saveAsPrefabNameBuffer_[0] = '\0';
      shouldOpenSaveAsPrefabModal_ = false;
    }

    if (ImGui::BeginPopupModal("Save as Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::SetNextItemWidth(200.f);
      ImGui::InputTextWithHint(
          "##NameInput", "Enter name...", saveAsPrefabNameBuffer_, sizeof(saveAsPrefabNameBuffer_)
      );

      ImGui::Separator();

      std::string name{ saveAsPrefabNameBuffer_ };
      const bool hasWhitespace{ std::ranges::any_of(name, [](unsigned char ch) { return std::isspace(ch); }) };

      const bool isValidName{ !name.empty() && !hasWhitespace };
      const float availWidth{ ImGui::GetContentRegionAvail().x };
      const float buttonWidth{ availWidth * 0.25f };
      const float spacing{ ImGui::GetStyle().ItemSpacing.x };
      const float totalButtonWidth{ 2.f * buttonWidth + spacing };

      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + availWidth - totalButtonWidth);

      {  // Save Button
        if (!isValidName)
          ImGui::BeginDisabled();

        if (ImGui::Button("Save", ImVec2(buttonWidth, 0.0f))) {
          ctx.engineCtx.eventQueue->publish(
              event::RequestSaveEntityAsPrefab{
                  .name = name,
                  .entity = ctx.selectionCtx->selectedEntity,
              }
          );

          saveAsPrefabNameBuffer_[0] = '\0';
          ImGui::CloseCurrentPopup();
        }

        if (!isValidName)
          ImGui::EndDisabled();
      }

      ImGui::SameLine();

      if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f))) {
        saveAsPrefabNameBuffer_[0] = '\0';
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }
  }

  void InspectorPanel::renderLinkToPrefabModal(const UIContext& ctx) {
    if (shouldOpenLinkToPrefabModal_) {
      ImGui::OpenPopup("Link Entity to Prefab");
      prefabSearchBuffer_[0] = '\0';
      shouldOpenLinkToPrefabModal_ = false;
    }

    if (ImGui::BeginPopupModal("Link Entity to Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::SetNextItemWidth(-1.f);
      ImGui::InputTextWithHint(
          "##SearchPrefabName", "Search prefab...", prefabSearchBuffer_, sizeof(prefabSearchBuffer_)
      );

      ImGui::Separator();

      if (ImGui::BeginChild("PrefabListRegion", ImVec2(350.f, 300.f), ImGuiChildFlags_Borders)) {
        std::string lowerNameFilter{ prefabSearchBuffer_ };
        std::transform(lowerNameFilter.begin(), lowerNameFilter.end(), lowerNameFilter.begin(), [](unsigned char ch) {
          return std::tolower(ch);
        });

        const auto& prefabNames{ ctx.engineCtx.prefabManager->getNames() };
        for (const auto& prefabName : prefabNames) {
          std::string lowerPrefabName{ prefabName };
          std::transform(lowerPrefabName.begin(), lowerPrefabName.end(), lowerPrefabName.begin(), [](unsigned char ch) {
            return std::tolower(ch);
          });

          if (!lowerNameFilter.empty() && lowerPrefabName.find(lowerNameFilter) == std::string::npos)
            continue;

          const bool isSelected{ selectedPrefabName_ == prefabName };
          if (ImGui::Selectable(prefabName.c_str(), isSelected)) {
            selectedPrefabName_ = prefabName;
          }

          if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            ctx.engineCtx.eventQueue->publish(
                event::RequestLinkEntityToPrefab{
                    .entity = ctx.selectionCtx->selectedEntity,
                    .handle = ctx.engineCtx.prefabManager->getHandle(prefabName),
                }
            );
            selectedPrefabName_ = "";
            ImGui::CloseCurrentPopup();
          }
        }
      }
      ImGui::EndChild();

      const bool hasPrefabSelected{ !selectedPrefabName_.empty() };

      const float availWidth{ ImGui::GetContentRegionAvail().x };
      const float buttonWidth{ availWidth * 0.25f };
      const float spacing{ ImGui::GetStyle().ItemSpacing.x };
      const float totalButtonWidth{ 2.f * buttonWidth + spacing };

      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + availWidth - totalButtonWidth);

      {  // Link Button
        if (!hasPrefabSelected)
          ImGui::BeginDisabled();

        if (ImGui::Button("Link", ImVec2(buttonWidth, 0.0f))) {
          ctx.engineCtx.eventQueue->publish(
              event::RequestLinkEntityToPrefab{
                  .entity = ctx.selectionCtx->selectedEntity,
                  .handle = ctx.engineCtx.prefabManager->getHandle(selectedPrefabName_),
              }
          );
          selectedPrefabName_ = "";
          ImGui::CloseCurrentPopup();
        }

        if (!hasPrefabSelected)
          ImGui::EndDisabled();
      }

      ImGui::SameLine();

      if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f))) {
        selectedPrefabName_ = "";
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }
  }

  void InspectorPanel::renderSyncFromPrefabModal(const UIContext& ctx) {
    if (shouldOpenSyncFromPrefabModal_) {
      ImGui::OpenPopup("Sync Entity from Prefab");
      shouldOpenSyncFromPrefabModal_ = false;
    }

    if (ImGui::BeginPopupModal("Sync Entity from Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::SetNextItemWidth(-1.f);
      ImGui::InputTextWithHint(
          "##SearchComponent", "Search component...", syncComponentFilter_, sizeof(syncComponentFilter_)
      );
      ImGui::Separator();

      ImGui::BeginChild("ComponentListRegion", ImVec2(350.0f, 300.0f), ImGuiChildFlags_Borders);

      std::string filterLower{ syncComponentFilter_ };
      std::transform(filterLower.begin(), filterLower.end(), filterLower.begin(), [](unsigned char ch) {
        return std::tolower(ch);
      });

      auto prefabInstance{
        ctx.sceneCtx.registry->getComponent<component::PrefabInstance>(ctx.selectionCtx->selectedEntity)
      };
      auto prefabInfo{ ctx.engineCtx.prefabManager->getPrefabInfo(prefabInstance.handle) };

      for (auto componentTypeId : prefabInfo->componentTypeIds) {
        auto componentType{ entt::resolve(componentTypeId) };
        const reflection_system::ComponentInfo* componentInfo{ componentType.custom() };

        if (componentInfo && !componentInfo->isComponent)
          continue;

        auto* set{ ctx.sceneCtx.registry->getISparseSetByTypeId(componentTypeId) };

        if (!set)
          continue;

        bool hasEntityComponent{ set->hasComponent(ctx.selectionCtx->selectedEntity) };

        const char* typeName{ componentInfo->displayName ? componentInfo->displayName
                              : componentType.name()     ? componentType.name()
                                                         : "Unknown" };
        std::string nameLower{ typeName };
        std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(), [](unsigned char ch) {
          return std::tolower(ch);
        });

        if (!filterLower.empty() && nameLower.find(filterLower) == std::string::npos) {
          continue;
        }

        auto it{ std::find(selectedComponentsToSync_.begin(), selectedComponentsToSync_.end(), componentTypeId) };
        bool isSelected{ it != selectedComponentsToSync_.end() };

        std::string label{ typeName };
        if (!hasEntityComponent)
          label += " [new]";

        if (ImGui::Checkbox(label.c_str(), &isSelected)) {
          if (isSelected) {
            selectedComponentsToSync_.push_back(componentTypeId);
          } else {
            selectedComponentsToSync_.erase(it);
          }
        }
      }
      ImGui::EndChild();

      ImGui::Separator();

      const bool hasComponentsSelected{ !selectedComponentsToSync_.empty() };
      const float availWidth{ ImGui::GetContentRegionAvail().x };
      const float buttonWidth{ availWidth * 0.25f };
      const float spacing{ ImGui::GetStyle().ItemSpacing.x };
      const float totalButtonWidth{ 2.f * buttonWidth + spacing };

      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + availWidth - totalButtonWidth);

      {  // Add button
        if (!hasComponentsSelected)
          ImGui::BeginDisabled();

        if (ImGui::Button("Sync", ImVec2(buttonWidth, 0.0f))) {
          for (auto typeId : selectedComponentsToSync_) {
            ctx.engineCtx.eventQueue->publish(
                event::RequestSyncComponentFromPrefab{
                    .entity = ctx.selectionCtx->selectedEntity,
                    .typeId = typeId,
                }
            );
          }
          selectedComponentsToSync_.clear();
          syncComponentFilter_[0] = '\0';
          ImGui::CloseCurrentPopup();
        }

        if (!hasComponentsSelected)
          ImGui::EndDisabled();
      }

      ImGui::SameLine();

      if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f))) {
        selectedComponentsToSync_.clear();
        syncComponentFilter_[0] = '\0';
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }
  }

  void InspectorPanel::renderFilterBar(const char* hint) {
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##InputFilterBuffer", hint, filterBuffer_, sizeof(filterBuffer_));
    ImGui::Separator();

    lowerFilterBuffer_ = filterBuffer_;
    std::transform(
        lowerFilterBuffer_.begin(), lowerFilterBuffer_.end(), lowerFilterBuffer_.begin(), [](unsigned char ch) {
          return static_cast<char>(std::tolower(ch));
        }
    );
  }

  bool InspectorPanel::filterComponent(const std::string& componentName) const {
    if (lowerFilterBuffer_.empty())
      return true;

    std::string lowerName{ componentName };
    std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), [](unsigned char ch) {
      return std::tolower(ch);
    });

    return lowerName.find(lowerFilterBuffer_) != std::string::npos;
  }

  bool InspectorPanel::filterProperty(const reflection_system::PropertyInfo* propInfo) const {
    if (!propInfo)
      return true;

    if (hideReadOnly_ && propInfo->readOnly)
      return false;

    if (hideTransient_ && propInfo->transient)
      return false;

    return true;
  }

  bool InspectorPanel::filterProperty(const std::string& propertyName) const {
    if (lowerFilterBuffer_.empty())
      return true;

    std::string lowerName{ propertyName };
    std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), [](unsigned char ch) {
      return static_cast<char>(std::tolower(ch));
    });

    return lowerName.find(lowerFilterBuffer_) != std::string::npos;
  }

}  // namespace ls::ui
