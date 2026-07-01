#include "ToolWindow.h"
#include "imgui.h"

ToolWindow::ToolWindow() : UIWindow("My Tool") {}

void ToolWindow::OnImGuiRender() {

  ImGui::Begin(m_Name, &m_IsOpen);
  ImGui::Text("Hello!");

  ImGui::End();
}
