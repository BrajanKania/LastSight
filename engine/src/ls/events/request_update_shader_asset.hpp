#pragma once

#include "ls/asset/asset_handle.hpp"
#include "ls/gfx/shader_types.hpp"

namespace ls::event {

  struct RequestUpdateShaderAsset {
    asset::ShaderHandle handle{};
    gfx::ShaderAssetData data{};
  };

}  // namespace ls::event
