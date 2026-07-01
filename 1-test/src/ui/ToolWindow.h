#pragma once
#include "UIWindow.h"

class ToolWindow : public UIWindow {
public:
  ToolWindow();
  ~ToolWindow() override = default;

  void OnImGuiRender() override;

private:
};
