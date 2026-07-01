#pragma once

class UIWindow {
public:
    UIWindow(const char* name) : m_Name(name), m_IsOpen(true) {}
    virtual ~UIWindow() = default;

    // 纯虚函数：子类重写此函数来实现具体的 ImGui 渲染逻辑
    virtual void OnImGuiRender() = 0;

    void SetOpen(bool open) { m_IsOpen = open; }
    bool IsOpen() const { return m_IsOpen; }
    const char* GetName() const { return m_Name; }

protected:
    const char* m_Name;
    bool m_IsOpen;
};
