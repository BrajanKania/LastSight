#pragma once

#include "ls/asset/asset_handle.hpp"

namespace ls::event {

  struct RequestCompileShader {
    asset::ShaderHandle handle{};
  };

}  // namespace ls::event
