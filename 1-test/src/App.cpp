#include "App.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ui/MainWindow.h"
#include "ui/UIWindow.h"

App::App() {}
App::~App() { Shutdown(); }

bool App::Init() {
  if (!glfwInit())
    return false;

  m_Window =
      glfwCreateWindow(1920, 1080, "ImGui K-LiveCellImage", nullptr, nullptr);
  if (!m_Window) {
    glfwTerminate();
    return false;
  }
  glfwMakeContextCurrent(m_Window);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO();
  ImGui_ImplGlfw_InitForOpenGL(m_Window, true);
  ImGui_ImplOpenGL3_Init("#version 130");

  // 注册所有 UI 窗口组件
  m_UIWindows.push_back(std::make_unique<MainWindow>());

  return true;
}

void App::RenderUI() {
  for (auto &window : m_UIWindows) {
    if (window->IsOpen()) {
      window->OnImGuiRender();
    }
  }
}

void App::Run() {
  while (!glfwWindowShouldClose(m_Window)) {
    glfwPollEvents();

    int w, h;
    glfwGetFramebufferSize(m_Window, &w, &h);
    glViewport(0, 0, w, h);
    glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    RenderUI();

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(m_Window);
  }
}

void App::Shutdown() {
  if (m_Window) {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(m_Window);
    glfwTerminate();
    m_Window = nullptr;
  }
}
