#include "GameServer.hpp"
#include "content/ContentRegistry.hpp"

#include <atomic>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

std::atomic<bool> g_running{true};

void handle_signal(int /*sig*/) {
    g_running.store(false);
}

} // namespace

int main(int argc, char* argv[]) {
    std::filesystem::path config_dir = "config";
    bool check_only = false;
    std::uint16_t port_override = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--check-config") {
            check_only = true;
        } else if (arg == "--config" && i + 1 < argc) {
            config_dir = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            try {
                const int parsed = std::stoi(argv[++i]);
                if (parsed < 1 || parsed > 65535) {
                    std::cerr << "[undying_server] Invalid --port value (must be 1..65535).\n";
                    return 1;
                }
                port_override = static_cast<std::uint16_t>(parsed);
            } catch (const std::exception&) {
                std::cerr << "[undying_server] Invalid --port value (expected integer).\n";
                return 1;
            }
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: undying_server [--config <dir>] [--port <udp_port>] [--check-config]\n";
            return 0;
        }
    }

    if (!std::filesystem::exists(config_dir) && argc > 0) {
        const auto exe_relative = std::filesystem::path(argv[0]).parent_path() / "config";
        if (std::filesystem::exists(exe_relative)) {
            config_dir = exe_relative;
        }
    }

    undying::ContentRegistry registry;
    try {
        registry.load_from_directory(config_dir);
    } catch (const std::exception& ex) {
        std::cerr << "[undying_server] Failed to load config from " << config_dir << ": " << ex.what() << "\n";
        return 1;
    }

    const auto& cfg = registry.server_config();
    std::cout << "[undying_server] Loaded content registry from " << config_dir << "\n"
              << "  Weapons:  " << registry.weapons().size() << "\n"
              << "  Soldiers: " << registry.soldiers().size() << "\n"
              << "  Enemies:  " << registry.enemies().size() << "\n"
              << "  Maps:     " << registry.maps().size() << "\n"
              << "  Chunks:   " << registry.chunks().size() << "\n"
              << "  Manifest: 0x" << std::hex << std::setw(16) << std::setfill('0') << registry.manifest_hash()
              << std::dec << "\n";

    if (check_only) {
        return 0;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    undying::server::GameServer server(registry);
    if (!server.start(port_override)) {
        return 1;
    }

    std::cout << "[undying_server] Listening on UDP port " << server.bound_port() << " (tick " << cfg.tick_rate_hz
              << " Hz, snapshots " << cfg.snapshot_rate_hz << " Hz). Press Ctrl+C to stop.\n";

    server.run_loop(g_running);
    std::cout << "[undying_server] Shutting down cleanly.\n";
    return 0;
}
