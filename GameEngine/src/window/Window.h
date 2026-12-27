#pragma once
#include <string>
#include <memory>
#include <chrono>
#include <GLFW/glfw3.h>

#include "../vulkan/VkRenderer.h"
#include "../tools/AudioManager.h"
#include "../vulkan/Callbacks.h"

class Window {
  public:
    bool init(int width, int height, std::string title);
    bool launchGame(std::string config);
    void mainLoop();
    void cleanup();

    GLFWwindow* getWindow();
    std::string getWindowTitle();
    void setWindowTitle(std::string newTitle);

  private:
    GLFWwindow *mWindow = nullptr;

    std::string mWindowTitle;

    AudioManager mAudioManager{}; // Renderer/scripts are destroyed before their audio service.
    std::unique_ptr<VkRenderer> mRenderer = nullptr;

};
