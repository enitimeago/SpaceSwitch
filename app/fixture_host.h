// Host of a fixed page model (--fixture).
#pragma once
#include <utility>

#include "app/window.h"

namespace lhsync {

class FixtureHost : public AppHost {
 public:
  explicit FixtureHost(pages::PageModel model) : model_(std::move(model)) {}
  pages::PageModel &Model() override { return model_; }
  void OnCommand(const pages::Command &c) override;

 private:
  pages::PageModel model_;
};

}  // namespace lhsync
