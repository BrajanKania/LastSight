#pragma once

#include "ls/asset/asset_handle.hpp"
#include "ls/reflection/reflection_macros.hpp"

namespace ls::gfx {

  STRUCT()
  struct ShaderAssetData {
    PROPERTY(DisplayName("Vertex Shader"))
    asset::ShaderSourceHandle vertexShaderSourceHandle{};

    PROPERTY(DisplayName("Fragment Shader"))
    asset::ShaderSourceHandle fragmentShaderSourceHandle{};
  };

  ENUM()
  enum class ShaderState : std::uint8_t {
    Uncompiled = 0,
    MissingSource,
    Ready,
    CompileError,
  };

}  // namespace ls::gfx
