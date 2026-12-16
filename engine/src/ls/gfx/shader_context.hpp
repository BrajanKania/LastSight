#pragma once

namespace ls {

  namespace asset {
    class AssetManager;
  }

  namespace debug {
    class Console;
  }

}  // namespace ls

namespace ls::gfx {

  struct ShaderContext {
    asset::AssetManager* assetManager{ nullptr };
    debug::Console* console{ nullptr };
  };

}  // namespace ls::gfx
