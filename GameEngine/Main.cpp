#include <memory>
#include <string>

#include "src/window/Window.h"
#include "src/tools/Logger.h"

int main(int argc, char *argv[]) {

  std::unique_ptr<Window> w = std::make_unique<Window>();

  if (!w->init(1280, 720, "Game Engine")) {
    Logger::log(1, "%s error: Window init error\n", __FUNCTION__);
    return -1;
  }

  if (argc > 1 && std::string(argv[1]) == "--play") {
    if (argc != 3 || !w->launchGame(argv[2])) {
      Logger::log(1, "Could not launch Play; use --play <scene.acfg>\n");
      w->cleanup();
      return 1;
    }
  }
  w->mainLoop();

  w->cleanup();

  return 0;
}
