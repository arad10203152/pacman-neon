#pragma once

#include "common.h"

#include <functional>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Tiny return wrapper used by the BFS helper.
struct DirectionHint {
    bool found = false;
    int dx = 0;
    int dy = 0;
};

struct Maze {
    int width = 0;
    int height = 0;
    int tunnelRow = -1;
    std::vector<std::string> rows;
    std::vector<IVec> playerSpawns;
    std::vector<IVec> ghostSpawns;
    std::vector<IVec> doors;
    IVec exitTile;
    std::unordered_map<int, uint8_t> pelletPoints;  // key = y * width + x
    std::unordered_set<int> powers;

    static Maze fromRows(const std::vector<std::string>& source);
    int key(int x, int y) const { return y * width + x; }
    char at(int x, int y) const;
    bool inside(int x, int y) const;
    bool walkable(int x, int y, bool ghost = false) const;
    int wrapX(int y, int x) const;
    IVec wrapped(int x, int y) const;
    bool isTunnel(int y) const { return y == tunnelRow; }
    DirectionHint nextStep(const IVec& start, const IVec& goal) const;
};

struct Mover {
    int tx = 0;
    int ty = 0;
    Dir dir = Dir::None;
    float progress = 0.0f;

    Vec2 position() const {
        return {static_cast<float>(tx + dirX(dir) * progress),
                static_cast<float>(ty + dirY(dir) * progress)};
    }
    bool moving() const { return dir != Dir::None; }
};

struct Player {
    int id = 0;
    std::string name;
    int color = 0;
    uint16_t score = 0;
    uint8_t lives = 3;
    bool alive = true;
    int spawnX = 0;
    int spawnY = 0;
    Mover mover;
    Dir queued = Dir::None;
    float invuln = 0.0f;
    bool isGhost = false;

    void reset(float invulnSeconds);
};

struct Ghost {
    int index = 0;
    int color = 0;
    int spawnX = 0;
    int spawnY = 0;
    int playerId = -1;
    bool human = false;
    Mover mover;
    Dir queued = Dir::None;
    uint8_t state = GHOST_WAITING;
    bool frightened = false;
    float timer = 0.0f;
};

class Game {
public:
    Game(const std::vector<std::string>& map, Mode mode,
         const std::vector<RosterEntry>& roster, uint32_t seed);

    void tick(float dt);
    void setInput(int playerId, Dir direction);
    void removePlayer(int playerId);

    bool over() const { return status_ == GameStatus::Over; }
    const std::string& winner() const { return winner_; }
    Mode mode() const { return mode_; }
    uint8_t level() const { return level_; }
    const Maze& maze() const { return maze_; }
    const std::vector<Player>& players() const { return players_; }

    // Copies state and clears queued one-shot events.
    StateView snapshot();

private:
    Maze maze_;
    Mode mode_;
    uint8_t level_ = 1;
    GameStatus status_ = GameStatus::Playing;
    std::string winner_;
    uint32_t tickCount_ = 0;
    float time_ = 0.0f;
    std::mt19937 rng_;

    std::unordered_map<int, uint8_t> pellets_;
    std::vector<Player> players_;
    std::vector<Ghost> ghosts_;
    std::vector<NetEvent> events_;

    int sharedLives_ = 5;
    float frightenedTimer_ = 0.0f;
    float ghostSpeed_ = 7.0f;
    float modeTimer_ = 7.0f;
    int modeIndex_ = 0;
    int ghostCombo_ = 0;

    Player* playerById(int id);
    Ghost* ghostByPlayer(int id);
    void spawnGhosts();
    void resetGhosts();
    void resetPlayers(float invuln);
    void setPhase(int index);
    void updateTimers(float dt);
    void movePlayers(float dt);
    void moveGhosts(float dt);
    bool choosePacman(Player& player);
    bool chooseHumanGhost(Ghost& ghost);
    void chooseGhost(Ghost& ghost);
    void eatAt(Player& player, int x, int y);
    void checkCollisions();
    void killPlayer(Player& player, Ghost* catcher = nullptr);
    void levelProgress();
    void finish(const std::string& winner);
    IVec ghostTarget(const Ghost& ghost) const;
    std::vector<Dir> ghostDirs(const Ghost& ghost) const;
    void advance(Mover& mover, float distance,
                 const std::function<bool(Mover&)>& choose);
    void emit(uint8_t kind, int x, int y, uint16_t points, int player);
};

// The classic map, with P/G markers for spawns.
const std::vector<std::string>& classicMap();
