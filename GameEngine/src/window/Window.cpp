#include "Window.h"
#include "../tools/Logger.h"
#include "../vulkan/ModelInstanceCamData.h"

bool Window::init(int width, int height, std::string title) {
  if (!glfwInit()) {
    Logger::log(1, "%s: glfwInit() error\n", __FUNCTION__);
    return false;
  }

  if (!glfwVulkanSupported()) {
    glfwTerminate();
    Logger::log(1, "%s error: Vulkan is not supported\n", __FUNCTION__);
    return false;
  }

  /* Vulkan needs no context */
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

  mWindowTitle = title;
  mWindow = glfwCreateWindow(width, height, title.c_str(), nullptr, nullptr);
  
  if (!mWindow) {
    glfwTerminate();
    Logger::log(1, "%s error: Could not create window\n", __FUNCTION__);
    return false;
  }

  glfwMaximizeWindow(mWindow);
  glfwGetFramebufferSize(mWindow, &width, &height);
  mRenderer = std::make_unique<VkRenderer>(mWindow);

  /* allow to set window title in renderer */
  ModelInstanceCamData& rendererMICData = mRenderer->getModInstCamData();
  rendererMICData.micGetWindowTitleFunction = [this]() { return getWindowTitle(); };
  rendererMICData.micSetWindowTitleFunction = [this](std::string windowTitle) { setWindowTitle(windowTitle); };

  glfwSetWindowUserPointer(mWindow, mRenderer.get());
  glfwSetFramebufferSizeCallback(mWindow, [](GLFWwindow *win, int width, int height) {
      auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
      renderer->setSize(width, height);
    }
  );

  glfwSetKeyCallback(mWindow, [](GLFWwindow* win, int key, int scancode, int action, int mods) {
      auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
      renderer->handleKeyEvents(key, scancode, action, mods);
    }
  );

  glfwSetCharCallback(mWindow, [](GLFWwindow* win, unsigned int codepoint) {
      auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
      renderer->handleCharacter(static_cast<char32_t>(codepoint));
    }
  );

  glfwSetMouseButtonCallback(mWindow, [](GLFWwindow *win, int button, int action, int mods) {
      auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
      renderer->handleMouseButtonEvents(button, action, mods);
    }
  );

  glfwSetCursorPosCallback(mWindow, [](GLFWwindow *win, double xpos, double ypos) {
      auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
      renderer->handleMousePositionEvents(xpos, ypos);
    }
  );

  glfwSetScrollCallback(mWindow, [](GLFWwindow *win, double xOffset, double yOffset) {
    auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
    renderer->handleMouseWheelEvents(xOffset, yOffset);
    }
  );

  glfwSetWindowFocusCallback(mWindow, [](GLFWwindow *win, int focused) {
    auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
    renderer->handleWindowFocus(focused == GLFW_TRUE);
  });

  glfwSetWindowCloseCallback(mWindow, [](GLFWwindow *win) {
      auto renderer = static_cast<VkRenderer*>(glfwGetWindowUserPointer(win));
      renderer->requestExitApplication();
    }
  );

  if (!mRenderer->init(width, height)) {
    glfwTerminate();
    Logger::log(1, "%s error: Could not init Vulkan\n", __FUNCTION__);
    return false;

  }

  if (!mAudioManager.init()) {
    Logger::log(1, "%s error: unable to init audio, skipping\n", __FUNCTION__);
  }

  if (mAudioManager.isInitialized()) {
    mRenderer->attachAudio(mAudioManager);
    for (const char* extension : {"ogg", "mp3", "wav", "flac"}) {
      mAudioManager.loadMusicFromFolder("assets/music", extension);
    }
    if (!mAudioManager.loadWalkFootsteps("assets/sounds/Fantozzi-SandL1.wav")) {
      Logger::log(1, "%s warning: could not load walk footsteps, skipping\n", __FUNCTION__);
    }
    if (!mAudioManager.loadRunFootsteps("assets/sounds/Fantozzi-SandR3.wav")) {
      Logger::log(1, "%s warning: could not load run footsteps, skipping\n", __FUNCTION__);
    }
  }

  rendererMICData.micIsAudioManagerInitializedCallbackFunction = [this]() { return mAudioManager.isInitialized(); };
  rendererMICData.micPlayRandomMusicCallbackFunction = [this]() { mAudioManager.playRandomMusic(); };
  rendererMICData.micStopMusicCallbackFunction = [this]() { mAudioManager.stopMusic(); };
  rendererMICData.micPauseResumeMusicCallbackFunction = [this](bool pauseOrResume) { mAudioManager.pauseMusic(pauseOrResume); };
  rendererMICData.micGetMusicPlayListCallbackFunction = [this]() { return mAudioManager.getPlayList(); };
  rendererMICData.micIsMusicPausedCallbackFunction = [this]() { return mAudioManager.isMusicPaused(); };
  rendererMICData.micIsMusicPlayingCallbackFunction = [this]() { return mAudioManager.isMusicPlaying(); };
  rendererMICData.micGetMusicCurrentTrackCallbackFunction = [this]() { return mAudioManager.getCurrentTitle(); };
  rendererMICData.micPlayNextMusicTrackCallbackFunction = [this]() { mAudioManager.playNextTitle(); };
  rendererMICData.micPlayPrevMusicTrackCallbackFunction = [this]() { mAudioManager.playPrevTitle(); };
  rendererMICData.micPlayMusicTitleCallbackFunction = [this](std::string title) { mAudioManager.playTitle(title); };

  rendererMICData.micPlayWalkFootstepCallbackFunction = [this]() { mAudioManager.playWalkFootsteps(); };
  rendererMICData.micPlayRunFootstepCallbackFunction = [this]() { mAudioManager.playRunFootsteps(); };
  rendererMICData.micStopFootstepCallbackFunction = [this]() { mAudioManager.stopFootsteps(); };

  Logger::log(1, "%s: Window with Vulkan successfully initialized\n", __FUNCTION__);
  return true;
}

bool Window::launchGame(std::string config) { return mRenderer->launchGame(std::move(config)); }

void Window::mainLoop() {
  /* force VSYNC */
  glfwSwapInterval(1);

  std::chrono::time_point<std::chrono::steady_clock> loopStartTime = std::chrono::steady_clock::now();
  std::chrono::time_point<std::chrono::steady_clock> loopEndTime = std::chrono::steady_clock::now();
  float deltaTime = 0.0f;

  while (true) {
    if (!mRenderer->draw(deltaTime)) {
      break;
    }

    mAudioManager.updateMusic();
    glfwPollEvents();

    /* calculate the time we needed for the current frame, feed it to the next draw() call */
    loopEndTime =  std::chrono::steady_clock::now();

    /* delta time in seconds */
    deltaTime = std::chrono::duration_cast<std::chrono::microseconds>(loopEndTime - loopStartTime).count() / 1'000'000.0f;
    loopStartTime = loopEndTime;
  }
}

void Window::cleanup() {
  mRenderer->cleanup();

  mAudioManager.cleanup();

  glfwSetWindowShouldClose(mWindow, GLFW_TRUE);
  glfwDestroyWindow(mWindow);
  glfwTerminate();
  Logger::log(1, "%s: Terminating Window\n", __FUNCTION__);
}

std::string Window::getWindowTitle() {
  return mWindowTitle;
}

void Window::setWindowTitle(std::string newTitle) {
  mWindowTitle = newTitle;
  glfwSetWindowTitle(mWindow, mWindowTitle.c_str());
}
