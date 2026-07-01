#pragma once
#include <GLFW/glfw3.h>
#include <vector>
#include <memory>

class UIWindow;

class App {
public:
    App();
    ~App();

    bool Init();
    void Run();
    void Shutdown();

private:
    void RenderUI();

private:
    GLFWwindow* m_Window = nullptr;
    std::vector<std::unique_ptr<UIWindow>> m_UIWindows;
};
