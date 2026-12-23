// Hollow Crown DX: desktop edition of the Hollow Crown action RPG.
//
//   hollow-crown [--connect host:port] [--dev]
//     --connect  prefill "Join" on the title screen with this server
//     --econ-sim [kills/min] [minutes]  prints the 2-hour Gold income/sink model and exits
//     --ttk-test <job> [warp]  time-to-kill test at levels 1/25/50/100, writes ttk_<job>.csv and exits
//     --balance-test [level]   every job's damage and survival vs its Class target (default level 100), writes balance_<level>.csv
//     --dev      F2 training dummy, F3/F4 cycle Main/Sub element, F5 reaction self-test, F6 drops test gear, F12 economy materials + Forge.
//                F7 gains a level (build testing). F9 / F10 summon the Eclipse Titan / Bound Colossus (needs a
//                server started with --dev, or Host from the title screen);
//                F8 warps to the Proving Grounds (EXP Rush); Shift+F8 in a Rift slays every Rift enemy (Guardian included)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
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
#include "game/progression.hpp"
#include "game/enemies.hpp"
#include "game/ui.hpp"
#include "game/world.hpp"
#include "game/pad.hpp"

using namespace hc;

namespace hc { int runEconSim(double killsPerMin, int minutes); }

int main(int argc, char** argv) {
  bool dev = false;
  std::string connectTo, ttkJob, botName, botJob, botAddr;
  int botLevel = 40;
  bool botLead = false;
  int ttkWarp = 8, balanceLevel = 0;
  std::string balanceOnly;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--dev")) dev = true, S().dev = true;
    else if (!std::strcmp(argv[i], "--connect") && i + 1 < argc) connectTo = argv[++i];
    else if (!std::strcmp(argv[i], "--bot") && i + 4 < argc) {  // dev: co-op test bot: --bot <name> <job> <level> <host:port> [lead]
      botName = argv[++i], botJob = argv[++i], botLevel = std::atoi(argv[++i]), botAddr = argv[++i];
      if (i + 1 < argc && !std::strcmp(argv[i + 1], "lead")) botLead = true, i++;
      dev = true, S().dev = true, S().noSave = true;
    } else if (!std::strcmp(argv[i], "--ttk-test") && i + 1 < argc) {  // dev: time-to-kill test for one job, then exit
      ttkJob = argv[++i];
      if (i + 1 < argc && std::atoi(argv[i + 1]) > 0) ttkWarp = std::atoi(argv[++i]);
      dev = true, S().dev = true, S().noSave = true;
    } else if (!std::strcmp(argv[i], "--balance-test")) {  // dev: every job's damage and survival vs its Class target, then exit
      balanceLevel = 100;
      if (i + 1 < argc && std::atoi(argv[i + 1]) > 0) balanceLevel = std::atoi(argv[++i]);
      ttkJob = "balance", ttkWarp = 12;
      if (i + 1 < argc && argv[i + 1][0] != '-') balanceOnly = argv[++i];
      dev = true, S().dev = true, S().noSave = true;
    } else if (!std::strcmp(argv[i], "--econ-sim")) {  // dev: two hours of income vs sinks, then exit
      double kpm = i + 1 < argc ? std::atof(argv[i + 1]) : 0;
      int mins = i + 2 < argc ? std::atoi(argv[i + 2]) : 0;
      return runEconSim(kpm > 0 ? kpm : 6, mins > 0 ? mins : 120);
    }
    else if (!std::strcmp(argv[i], "--save-test")) return A::saveSelfTest() ? 0 : 1;  // dev: save file safety checks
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
  bool ttkStarted = false;

  NetClient net;
  net.onTradeOpen = [] {
    if (!S().bot.on) A::openOverlay(Overlay::Trade);
  };
  std::unique_ptr<WorldScene> scene;
  bool rebuild = false;
  events().start = [&] { rebuild = true; };
  events().respawn = [&] { rebuild = true; };
  if (!ttkJob.empty()) A::newGame("Tester", ttkJob);
  if (!botName.empty()) {
    A::newGame(botName, botJob);
    referenceLoadout(S(), botJob, botLevel);
    A::refreshKit();
    S().hero.hp = A::getStats()["maxHp"], S().hero.mp = A::getStats()["maxMp"];
    S().bot.on = true, S().bot.lead = botLead;
    S().pendingPerks = 0, S().perkOffer.clear();
    net.connect(botAddr);
    std::printf("COOP bot %s (%s, Lv. %d) -> %s%s\n", botName.c_str(), botJob.c_str(), botLevel, botAddr.c_str(), botLead ? " lead" : "");
    std::fflush(stdout);
  }

  while (!WindowShouldClose() && !A::quitRequested()) {
    double dt = std::min(GetFrameTime() * 1000.0, 50.0);
    std::vector<int> keys;
    for (int k; (k = GetKeyPressed()) != 0;) keys.push_back(k);
    pad::poll(keys);  // gamepad buttons arrive as the same key codes
    for (int k : keys) {
      if (k == KEY_F11 || (k == KEY_ENTER && (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT)))) ToggleBorderlessWindowed();
      if (dev && k == KEY_F9 && events().debugSummon) events().debugSummon("eclipse");
      if (dev && k == KEY_F10 && events().debugSummon) events().debugSummon("bound");
      bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
      if (dev && k == KEY_F7 && S().screen == Screen::Playing && shift) {  // Main and Sub to job Lv. 50 (evolution tests)
        for (auto* id : {&S().hero.build.mainJob, &S().hero.build.subJob})
          if (!id->empty()) S().hero.build.jobLevels[*id].level = JOB_MAX_LEVEL, S().hero.build.jobLevels[*id].exp = 0;
        A::checkEvolutions();
      } else if (dev && k == KEY_F7 && S().screen == Screen::Playing) A::gainExp(A::expToNext(S().hero.level) - S().hero.exp);
      if (dev && k == KEY_F12 && S().screen == Screen::Playing) {  // economy test: materials, then the Forge
        auto& st = S();
        st.wallet["gold"] += 5000, st.wallet["essence"] += 300, st.wallet["seals"] += 2;
        for (const char* e : {"fire", "water", "wind", "lightning", "earth", "light", "dark"}) st.mats[std::string("shard_") + e] += 25;
        A::openForge();
      }
      bool shiftDown = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
      if (dev && k == KEY_F8 && shiftDown && events().debugArena && S().screen == Screen::Playing) events().debugArena(k);
      else if (dev && k == KEY_F8 && events().debugWarp && S().screen == Screen::Playing) events().debugWarp();
      if (dev && k >= KEY_F2 && k <= KEY_F6 && events().debugArena && S().screen == Screen::Playing) events().debugArena(k);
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
    if (scene && !ttkJob.empty()) {  // --ttk-test: start once the world exists, run several steps a frame, quit when done
      if (!ttkStarted) {
        if (balanceLevel > 0) scene->startBalanceTest(balanceLevel, balanceOnly);
        else scene->startTtkTest(ttkJob);
        ttkStarted = true;
      }
      for (int i = 1; i < ttkWarp && scene->ttkActive(); i++) scene->update(1000.0 / 60, {});
      if (scene->ttkDone()) A::quitGame();
    }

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
        if (c.kind == ui::TitleChoice::NewGame) A::newGame(c.name, c.mainJob, c.look);
        else A::continueGame();
      }
    } else {
      ui::hud(&net, scene.get());
      if (s.overlay == Overlay::Menu) ui::menu();
      if (s.overlay == Overlay::Shop) ui::shop();
      if (s.overlay == Overlay::Forge) ui::forge();
      if (s.overlay == Overlay::Reveal) ui::reveal();
      if (s.overlay == Overlay::Social) ui::social(&net);
      if (s.overlay == Overlay::Trade) ui::tradeWindow(&net);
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
