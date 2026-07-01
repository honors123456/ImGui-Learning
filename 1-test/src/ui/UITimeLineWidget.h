#pragma once
#include "imgui.h"

class TimeLineWidget {
public:
  void Render() {
    ImGui::SliderInt("current frame", &m_CurrentFrame, 0, m_MaxFrames);
    if (ImGui::Button("play")) {
      m_IsPlaying = true;
    }
  }

private:
  int m_CurrentFrame = 0; // 内部状态
  int m_MaxFrames = 100;
  bool m_IsPlaying = false;
};
