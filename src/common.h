#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

// Shared types between the simulation, network protocol, and renderer.

enum class Dir : int8_t { None = 0, Up = 1, Down = 2, Left = 3, Right = 4 };

inline int dirX(Dir d) {
    switch (d) {
        case Dir::Left: return -1;
        case Dir::Right: return 1;
        default: return 0;
    }
}
inline int dirY(Dir d) {
    switch (d) {
        case Dir::Up: return -1;
        case Dir::Down: return 1;
        default: return 0;
    }
}
inline Dir opposite(Dir d) {
    switch (d) {
        case Dir::Up: return Dir::Down;
        case Dir::Down: return Dir::Up;
        case Dir::Left: return Dir::Right;
        case Dir::Right: return Dir::Left;
        default: return Dir::None;
    }
}
inline Dir dirFromByte(uint8_t value) {
    if (value < 1 || value > 4) return Dir::None;
    return static_cast<Dir>(value);
}

struct IVec {
    int x = 0;
    int y = 0;
    bool operator==(const IVec& other) const { return x == other.x && y == other.y; }
    bool operator!=(const IVec& other) const { return !(*this == other); }
};

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

enum class Mode : uint8_t { Coop = 0, Competitive = 1, GhostTag = 2 };

inline const char* modeName(Mode mode) {
    switch (mode) {
        case Mode::Competitive: return "COMPETITIVE";
        case Mode::GhostTag: return "GHOST TAG";
        default: return "CO-OP";
    }
}

enum class GameStatus : uint8_t { Playing = 0, Over = 1 };

enum EventKind : uint8_t {
    EVENT_PELLET = 1,
    EVENT_POWER = 2,
    EVENT_GHOST = 3,
    EVENT_DEATH = 4,
    EVENT_LEVEL = 5,
    EVENT_OVER = 6,
    EVENT_OUT = 7,
};

struct NetEvent {
    uint8_t kind = 0;
    int8_t x = 0;
    int8_t y = 0;
    uint16_t points = 0;
    uint8_t player = 0;
};

enum GhostState : uint8_t { GHOST_WAITING = 0, GHOST_EXITING = 1, GHOST_ACTIVE = 2, GHOST_EATEN = 3 };

struct RosterEntry {
    int id = 0;
    std::string name;
    int color = 0;
};

struct PlayerView {
    int id = 0;
    int color = 0;
    std::string name;
    uint16_t score = 0;
    uint8_t lives = 0;
    uint8_t dir = 0;
    uint8_t flags = 0;  // bit0 alive, bit1 invulnerable, bit2 ghost player
    float x = 0.0f;
    float y = 0.0f;
    bool alive = true;
    bool invuln = false;
    bool ghost = false;
};

struct GhostView {
    uint8_t index = 0;
    uint8_t state = 0;
    uint8_t flags = 0;  // bit0 frightened, bit1 human-controlled
    uint8_t dir = 0;
    int playerId = -1;
    int color = 0;
    std::string name;
    float x = 0.0f;
    float y = 0.0f;
    bool frightened = false;
    bool human = false;
};

struct StateView {
    uint32_t tick = 0;
    Mode mode = Mode::Coop;
    uint8_t level = 1;
    GameStatus status = GameStatus::Playing;
    uint8_t sharedLives = 0;
    uint16_t frightCs = 0;  // centiseconds
    int width = 0;
    int height = 0;
    std::vector<PlayerView> players;
    std::vector<GhostView> ghosts;
    std::set<int> pellets;  // key = y * width + x
    std::vector<NetEvent> events;

    bool pelletAt(int x, int y) const {
        if (width <= 0) return false;
        return pellets.count(y * width + x) > 0;
    }
};

struct StartInfo {
    Mode mode = Mode::Coop;
    uint8_t level = 1;
    int width = 0;
    int height = 0;
    std::vector<std::string> map;
    std::vector<RosterEntry> roster;
};

struct LobbyPlayerView {
    int id = 0;
    std::string name;
    int color = 0;
    bool host = false;
    bool ready = false;
    bool spectator = false;
};

struct LobbyView {
    std::string server;
    std::string address;
    Mode mode = Mode::Coop;
    int maxPlayers = 4;
    int hostId = -1;
    std::vector<LobbyPlayerView> players;
};

struct ChatView {
    std::string from;
    std::string text;
    int color = 0;
};

struct EndResult {
    int id = 0;
    std::string name;
    uint16_t score = 0;
    int color = 0;
    bool ghost = false;
};

struct EndView {
    std::string winner;
    Mode mode = Mode::Coop;
    std::vector<EndResult> results;
};

// Network message ids.
enum NetMsg : uint8_t {
    MSG_HELLO = 1,
    MSG_WELCOME = 2,
    MSG_LOBBY = 3,
    MSG_START = 4,
    MSG_INPUT = 5,
    MSG_STATE = 6,
    MSG_CHAT = 7,
    MSG_END = 8,
    MSG_CONFIG = 9,
    MSG_READY = 10,
    MSG_START_REQ = 11,
    MSG_PING = 12,
    MSG_PONG = 13,
    MSG_ERROR = 14,
    MSG_LEAVE = 15,
};

constexpr int kProtocolVersion = 2;
constexpr int kDefaultPort = 55545;
constexpr int kDiscoveryPort = 55546;
constexpr const char* kDiscoveryMagic = "PACMAN_NEON_DISCOVER_V1";
constexpr const char* kDiscoveryReply = "PACMAN_NEON";
constexpr int kMaxPlayers = 4;
constexpr float kTickSeconds = 1.0f / 60.0f;

extern const char* kPlayerColorNames[4];
extern const char* kGhostColorNames[4];
