// Dedicated Hollow Crown server: presence + co-op world bosses.
//   hollow-crown-server [--port 3000] [--dev]
// The PORT environment variable also sets the port (handy on hosting services).
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include "common/server_core.hpp"

static hc::Server* g_server = nullptr;

int main(int argc, char** argv) {
  int port = hc::DEFAULT_PORT;
  bool dev = false;
  if (const char* env = std::getenv("PORT")) port = std::atoi(env);
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--port") && i + 1 < argc) port = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--dev")) dev = true;
    else if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
      std::printf("usage: hollow-crown-server [--port N] [--dev]\n  --dev  lets clients summon hidden bosses (F9/F10 in game)\n");
      return 0;
    }
  }

  hc::Server server(dev, [](const std::string& line) {
    std::time_t t = std::time(nullptr);
    char stamp[16];
    std::strftime(stamp, sizeof stamp, "%H:%M:%S", std::localtime(&t));
    std::printf("[%s] %s\n", stamp, line.c_str());
    std::fflush(stdout);
  });
  std::string err;
  if (!server.start(port, err)) {
    std::fprintf(stderr, "Could not start: %s\n", err.c_str());
    return 1;
  }
  g_server = &server;
  std::signal(SIGINT, [](int) { if (g_server) g_server->stop(); });
  std::signal(SIGTERM, [](int) { if (g_server) g_server->stop(); });
  server.run();
  std::printf("server stopped\n");
  return 0;
}
