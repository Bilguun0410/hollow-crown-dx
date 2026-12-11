// Hollow Crown DX: desktop edition of the Hollow Crown action RPG.
//
//   hollow-crown [--connect host:port] [--dev]
//     --connect  prefill "Join" on the title screen with this server
//     --dev      F9 / F10 summon the Eclipse Titan / Bound Colossus (needs a
//                server started with --dev, or Host from the title screen);
//                F8 warps to the Proving Grounds (EXP Rush)
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "raylib.h"
#include "common/net.hpp"
#include "game/assets.hpp"
#include "game/net_client.hpp"
#include "game/sfx.hpp"
#include "game/state.hpp"
#include "game/ui.hpp"
#include "game/world.hpp"

using namespace hc;

int main(int argc, char** argv) {
  bool dev = false;
  std::string connectTo;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--dev")) dev = true;
    else if (!std::strcmp(argv[i], "--connect") && i + 1 < argc) connectTo = argv[++i];
    else if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
      std::printf("usage: hollow-crown [--connect host:port] [--dev]\n");
      return 0;
    }
  }

  SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT | FLAG_MSAA_4X_HINT);
  SetTraceLogLevel(LOG_WARNING);
  InitWindow(1280, 853, "Hollow Crown DX");
  SetWindowMinSize(800, 533);
  SetExitKey(KEY_NULL);  // Esc opens the menu
  SetTargetFPS(GetMonitorRefreshRate(GetCurrentMonitor()) > 0 ? GetMonitorRefreshRate(GetCurrentMonitor()) : 60);
  InitAudioDevice();
  net::init();

  if (!assets::init()) {
    while (!WindowShouldClose()) {
      BeginDrawing();
      ClearBackground(BLACK);
      DrawText("Could not find the 'assets' folder.", 40, 40, 24, RAYWHITE);
      DrawText("Run hollow-crown from its build folder, next to assets/.", 40, 80, 20, GRAY);
      EndDrawing();
    }
    CloseWindow();
    return 1;
  }
  sfx::init();
  {
    Image icon = LoadImage((assets::root() + "/assets/art/hud_avatar.png").c_str());
    if (icon.data) {
      ImageFormat(&icon, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
      ImageResize(&icon, 64, 64);
      SetWindowIcon(icon);
      UnloadImage(icon);
    }
  }

  RenderTexture2D view = LoadRenderTexture(VIEW_W, VIEW_H);
  SetTextureFilter(view.texture, TEXTURE_FILTER_POINT);

  A::detectSave();
  if (!connectTo.empty()) S().settings.server = connectTo;

  NetClient net;
  std::unique_ptr<WorldScene> scene;
  bool rebuild = false;
  events().start = [&] { rebuild = true; };
  events().respawn = [&] { rebuild = true; };

  while (!WindowShouldClose() && !A::quitRequested()) {
    double dt = std::min(GetFrameTime() * 1000.0, 50.0);
    std::vector<int> keys;
    for (int k; (k = GetKeyPressed()) != 0;) keys.push_back(k);
    for (int k : keys) {
      if (k == KEY_F11 || (k == KEY_ENTER && (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT)))) ToggleBorderlessWindowed();
      if (dev && k == KEY_F9 && events().debugSummon) events().debugSummon("eclipse");
      if (dev && k == KEY_F10 && events().debugSummon) events().debugSummon("bound");
      if (dev && k == KEY_F8 && events().debugWarp && S().screen == Screen::Playing) events().debugWarp();
    }

    if (rebuild) {
      rebuild = false;
      scene.reset();  // the old scene unhooks its events first
      scene = std::make_unique<WorldScene>(&net);
    }
    net.poll([&](const std::string& name, const net::json& msg) {
      if (scene) scene->onWorldBossEvent(name, msg);
    });
    A::tick();

    auto& s = S();
    if (s.screen == Screen::Title && scene) {  // back at the main menu: leave the world (and any server)
      scene.reset();
      net.disconnect();
    }
    // A pending level-up pick (perkOffer) freezes the world until chosen.
    bool paused = s.overlay != Overlay::None || !s.perkOffer.empty() || s.screen != Screen::Playing;
    if (scene && !paused) scene->update(dt, keys);

    BeginTextureMode(view);
    if (scene) scene->draw();
    else ClearBackground(rgb(0x0b0d12));
    EndTextureMode();

    BeginDrawing();
    ClearBackground(rgb(0x0b0d12));
    if (scene) {
      // Fit the 960x640 world view into the window, letterboxed (Phaser Scale.FIT).
      float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
      float k = std::min(sw / VIEW_W, sh / VIEW_H);
      Rectangle dst{(sw - VIEW_W * k) / 2, (sh - VIEW_H * k) / 2, VIEW_W * k, VIEW_H * k};
      DrawTexturePro(view.texture, {0, 0, (float)VIEW_W, -(float)VIEW_H}, dst, {0, 0}, 0, WHITE);
    }

    ui::beginFrame(keys);
    if (s.screen == Screen::Title) {
      ui::TitleChoice c = ui::titleScreen(&net);
      if (c.kind != ui::TitleChoice::None) {
        using O = ui::TitleChoice::Online;
        if (c.online == O::Join && !c.address.empty()) {
          s.settings.server = c.address;
          net.connect(c.address);
        } else if (c.online == O::Host) {
          std::string err;
          if (!net.host(DEFAULT_PORT, err, dev)) A::toast("Could not host", "info", "", err);
        } else {
          net.disconnect();
        }
        if (c.kind == ui::TitleChoice::NewGame) A::newGame(c.name, c.characterId);
        else A::continueGame();
      }
    } else {
      ui::hud(&net, scene.get());
      if (s.overlay == Overlay::Menu) ui::menu();
      if (s.overlay == Overlay::Shop) ui::shop();
      if (s.overlay == Overlay::Victory) ui::victory();
      if (s.overlay == Overlay::Rush) ui::rushSetup();
      if (s.overlay == Overlay::RushResult) ui::rushResult();
      if (s.bigMap && s.overlay == Overlay::None && s.screen == Screen::Playing) ui::worldMap(scene.get());
      if (s.screen == Screen::Playing && s.overlay == Overlay::None && !s.perkOffer.empty()) ui::perkPicker();
      if (s.screen == Screen::Dead) ui::gameOver();
    }
    ui::toasts();
    ui::hotkeys();
    ui::endFrame();
    EndDrawing();
  }

  A::saveNow();
  scene.reset();
  net.disconnect();
  UnloadRenderTexture(view);
  sfx::shutdown();
  assets::shutdown();
  CloseAudioDevice();
  CloseWindow();
  return 0;
}
