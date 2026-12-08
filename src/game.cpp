#include "game.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <stdexcept>
#include <unordered_map>

const char* kPlayerColorNames[4] = {"YELLOW", "CYAN", "PINK", "GREEN"};
const char* kGhostColorNames[4] = {"BLINKY", "PINKY", "INKY", "CLYDE"};

namespace {
const Dir kDirs[4] = {Dir::Up, Dir::Down, Dir::Left, Dir::Right};

const std::vector<std::string> kClassicMap = {
    "############################",
    "#............##............#",
    "#.####.#####.##.#####.####.#",
    "#o####.#####.##.#####.####o#",
    "#.####.#####.##.#####.####.#",
    "#..........................#",
    "#.####.##.########.##.####.#",
    "#.####.##.########.##.####.#",
    "#......##....##....##......#",
    "######.#####.##.#####.######",
    "     #.#####.##.#####.#     ",
    "     #.##..........##.#     ",
    "     #.##.###--###.##.#     ",
    "######.##.#GGGGGG#.##.######",
    "      .   #GGGGGG#   .      ",
    "######.##.#GGGGGG#.##.######",
    "     #.##.########.##.#     ",
    "     #.##..........##.#     ",
    "     #.##.########.##.#     ",
    "######.##.########.##.######",
    "#............##............#",
    "#.####.#####.##.#####.####.#",
    "#.####.#####.##.#####.####.#",
    "#o..##....P.P..P.P....##..o#",
    "###.##.##.########.##.##.###",
    "###.##.##.########.##.##.###",
    "#......##....##....##......#",
    "#.##########.##.##########.#",
    "#.##########.##.##########.#",
    "#..........................#",
    "############################",
};

float phaseDuration(int index) {
    static const float durations[] = {7.0f, 20.0f, 7.0f, 20.0f, 5.0f, 100000.0f};
    return durations[std::clamp(index, 0, 5)];
}
}  // namespace

const std::vector<std::string>& classicMap() { return kClassicMap; }

Maze Maze::fromRows(const std::vector<std::string>& source) {
    Maze maze;
    maze.rows = source;
    maze.height = static_cast<int>(source.size());
    maze.width = maze.height > 0 ? static_cast<int>(source[0].size()) : 0;
    if (maze.height == 0 || maze.width == 0) throw std::runtime_error("empty map");

    for (int y = 0; y < maze.height; ++y) {
        if (static_cast<int>(maze.rows[y].size()) != maze.width)
            throw std::runtime_error("map rows must be equal width");
        if (maze.rows[y][0] == ' ' && maze.rows[y][1] == ' ' &&
            maze.rows[y][2] == ' ' && maze.rows[y][3] == ' ' &&
            maze.rows[y][4] == ' ' && maze.rows[y][5] == ' ' &&
            maze.rows[y][maze.width - 1] == ' ' &&
            maze.rows[y][maze.width - 2] == ' ' &&
            maze.rows[y][maze.width - 3] == ' ' &&
            maze.rows[y][maze.width - 4] == ' ' &&
            maze.rows[y][maze.width - 5] == ' ' &&
            maze.rows[y][maze.width - 6] == ' ') {
            maze.tunnelRow = y;
        }
        for (int x = 0; x < maze.width; ++x) {
            char c = maze.rows[y][x];
            if (c == 'P') maze.playerSpawns.push_back({x, y});
            else if (c == 'G') maze.ghostSpawns.push_back({x, y});
            else if (c == '-') maze.doors.push_back({x, y});
            else if (c == '.') maze.pelletPoints[maze.key(x, y)] = 10;
            else if (c == 'o') {
                maze.pelletPoints[maze.key(x, y)] = 50;
                maze.powers.insert(maze.key(x, y));
            }
        }
    }
    if (maze.playerSpawns.empty()) throw std::runtime_error("map needs player spawns");
    if (maze.ghostSpawns.empty()) throw std::runtime_error("map needs ghost spawns");
    if (maze.doors.empty()) throw std::runtime_error("map needs a ghost door");

    bool foundExit = false;
    for (const IVec& door : maze.doors) {
        for (int dy : {-1, 1}) {
            IVec candidate{door.x, door.y + dy};
            if (maze.walkable(candidate.x, candidate.y, true) &&
                maze.at(candidate.x, candidate.y) != '-') {
                maze.exitTile = candidate;
                foundExit = true;
                break;
            }
        }
        if (foundExit) break;
    }
    if (!foundExit) throw std::runtime_error("map has no ghost exit");
    return maze;
}

char Maze::at(int x, int y) const {
    if (y < 0 || y >= height) return '#';
    if (y == tunnelRow) x = wrapX(y, x);
    if (x < 0 || x >= width) return '#';
    return rows[y][x];
}

bool Maze::inside(int x, int y) const { return x >= 0 && x < width && y >= 0 && y < height; }

int Maze::wrapX(int y, int x) const {
    if (y != tunnelRow || width <= 0) return x;
    int wrapped = x % width;
    if (wrapped < 0) wrapped += width;
    return wrapped;
}

IVec Maze::wrapped(int x, int y) const { return {wrapX(y, x), y}; }

bool Maze::walkable(int x, int y, bool ghost) const {
    if (y < 0 || y >= height) return false;
    if (y == tunnelRow) x = wrapX(y, x);
    if (x < 0 || x >= width) return false;
    char c = rows[y][x];
    if (c == '#') return false;
    if (c == '-' && !ghost) return false;
    return true;
}

DirectionHint Maze::nextStep(const IVec& start, const IVec& goal) const {
    DirectionHint result;
    if (start == goal) return result;
    std::deque<IVec> queue;
    std::unordered_map<int, IVec> parent;
    std::unordered_map<int, Dir> firstDir;
    queue.push_back(start);
    parent[key(start.x, start.y)] = start;
    bool found = false;
    while (!queue.empty()) {
        IVec current = queue.front();
        queue.pop_front();
        if (current == goal) {
            found = true;
            break;
        }
        for (Dir dir : kDirs) {
            IVec next = wrapped(current.x + dirX(dir), current.y + dirY(dir));
            if (!walkable(next.x, next.y, true)) continue;
            int nk = key(next.x, next.y);
            if (parent.count(nk)) continue;
            parent[nk] = current;
            firstDir[nk] = (current == start) ? dir : firstDir[key(current.x, current.y)];
            queue.push_back(next);
        }
    }
    if (!found) return result;
    IVec current = goal;
    while (parent[key(current.x, current.y)] != start)
        current = parent[key(current.x, current.y)];
    Dir dir = firstDir[key(current.x, current.y)];
    result.found = true;
    result.dx = dirX(dir);
    result.dy = dirY(dir);
    return result;
}

void Player::reset(float invulnSeconds) {
    mover.tx = spawnX;
    mover.ty = spawnY;
    mover.dir = Dir::None;
    mover.progress = 0.0f;
    queued = Dir::None;
    invuln = invulnSeconds;
}

Game::Game(const std::vector<std::string>& map, Mode mode,
           const std::vector<RosterEntry>& roster, uint32_t seed)
    : maze_(Maze::fromRows(map)), mode_(mode), rng_(seed) {
    pellets_ = maze_.pelletPoints;
    sharedLives_ = mode_ == Mode::GhostTag ? 3 : 5;
    const bool tag = mode_ == Mode::GhostTag;
    int spawnIndex = 0;
    int ghostSpawnIndex = 0;
    for (size_t i = 0; i < roster.size(); ++i) {
        const RosterEntry& entry = roster[i];
        const bool ghostRole = tag && i > 0;
        IVec spawn;
        if (ghostRole) {
            spawn = maze_.ghostSpawns[ghostSpawnIndex % maze_.ghostSpawns.size()];
            ++ghostSpawnIndex;
        } else {
            spawn = maze_.playerSpawns[spawnIndex % maze_.playerSpawns.size()];
            ++spawnIndex;
        }
        Player player;
        player.id = entry.id;
        player.name = entry.name;
        player.color = entry.color;
        player.spawnX = spawn.x;
        player.spawnY = spawn.y;
        player.isGhost = ghostRole;
        player.lives = ghostRole ? 0
                                 : (mode_ == Mode::Competitive ? 3 : sharedLives_);
        player.score = 0;
        player.alive = true;
        player.reset(1.5f);
        players_.push_back(player);
    }
    spawnGhosts();
    resetGhosts();
    resetPlayers(1.5f);
    setPhase(0);
}

void Game::spawnGhosts() {
    ghosts_.clear();
    if (mode_ == Mode::GhostTag) {
        int index = 0;
        for (const Player& player : players_) {
            if (!player.isGhost) continue;
            IVec spawn = maze_.ghostSpawns[index % maze_.ghostSpawns.size()];
            Ghost ghost;
            ghost.index = index;
            ghost.color = player.color;
            ghost.spawnX = spawn.x;
            ghost.spawnY = spawn.y;
            ghost.playerId = player.id;
            ghost.human = true;
            ghost.mover.tx = spawn.x;
            ghost.mover.ty = spawn.y;
            ghost.state = GHOST_WAITING;
            ghost.timer = 0.5f + index * 0.55f;
            ghosts_.push_back(ghost);
            ++index;
        }
        return;
    }
    int count = std::min<int>(4, static_cast<int>(maze_.ghostSpawns.size()));
    for (int i = 0; i < count; ++i) {
        IVec spawn = maze_.ghostSpawns[i];
        Ghost ghost;
        ghost.index = i;
        ghost.color = i;
        ghost.spawnX = spawn.x;
        ghost.spawnY = spawn.y;
        ghost.mover.tx = spawn.x;
        ghost.mover.ty = spawn.y;
        ghost.state = GHOST_WAITING;
        ghost.timer = 0.6f + i * 1.8f;
        ghosts_.push_back(ghost);
    }
}

void Game::resetGhosts() {
    for (Ghost& ghost : ghosts_) {
        ghost.mover.tx = ghost.spawnX;
        ghost.mover.ty = ghost.spawnY;
        ghost.mover.dir = Dir::None;
        ghost.mover.progress = 0.0f;
        ghost.state = GHOST_WAITING;
        ghost.frightened = false;
        ghost.queued = Dir::None;
        ghost.timer = ghost.human ? 0.5f + ghost.index * 0.55f
                                  : 0.6f + ghost.index * 1.8f;
    }
    frightenedTimer_ = 0.0f;
    ghostCombo_ = 0;
}

void Game::resetPlayers(float invuln) {
    for (Player& player : players_) {
        if (player.alive) player.reset(invuln);
    }
}

void Game::setPhase(int index) {
    modeIndex_ = std::clamp(index, 0, 5);
    modeTimer_ = phaseDuration(modeIndex_);
}

void Game::setInput(int playerId, Dir direction) {
    if (direction == Dir::None) return;
    Player* player = playerById(playerId);
    if (!player) return;
    if (mode_ == Mode::GhostTag && player->isGhost) {
        Ghost* ghost = ghostByPlayer(playerId);
        if (!ghost || ghost->state != GHOST_ACTIVE) return;
        Mover& mover = ghost->mover;
        if (mover.progress > 1e-5f && direction == opposite(mover.dir)) {
            mover.tx += dirX(mover.dir);
            mover.ty += dirY(mover.dir);
            mover.tx = maze_.wrapX(mover.ty, mover.tx);
            mover.progress = 1.0f - mover.progress;
            mover.dir = direction;
            ghost->queued = direction;
            return;
        }
        ghost->queued = direction;
        return;
    }
    if (!player->alive) return;
    Mover& mover = player->mover;
    if (mover.progress > 1e-5f && direction == opposite(mover.dir)) {
        mover.tx += dirX(mover.dir);
        mover.ty += dirY(mover.dir);
        mover.tx = maze_.wrapX(mover.ty, mover.tx);
        mover.progress = 1.0f - mover.progress;
        mover.dir = direction;
        player->queued = direction;
        return;
    }
    player->queued = direction;
}

Player* Game::playerById(int id) {
    for (Player& player : players_)
        if (player.id == id) return &player;
    return nullptr;
}

Ghost* Game::ghostByPlayer(int id) {
    for (Ghost& ghost : ghosts_)
        if (ghost.human && ghost.playerId == id) return &ghost;
    return nullptr;
}

void Game::removePlayer(int id) {
    bool wasPacman = false;
    for (const Player& player : players_) {
        if (player.id == id) {
            wasPacman = !player.isGhost;
            break;
        }
    }
    players_.erase(std::remove_if(players_.begin(), players_.end(),
                                  [id](const Player& p) { return p.id == id; }),
                   players_.end());
    ghosts_.erase(std::remove_if(ghosts_.begin(), ghosts_.end(),
                                 [id](const Ghost& g) {
                                     return g.human && g.playerId == id;
                                 }),
                  ghosts_.end());
    if (status_ != GameStatus::Playing) return;
    if (players_.empty()) {
        finish("");
    } else if (mode_ == Mode::GhostTag) {
        if (wasPacman) {
            finish("");
            return;
        }
        bool ghostsLeft = !ghosts_.empty();
        if (!ghostsLeft) {
            for (const Player& player : players_)
                if (!player.isGhost) {
                    finish(player.name);
                    return;
                }
        }
    } else if (mode_ == Mode::Competitive) {
        int alive = 0;
        Player* last = nullptr;
        for (Player& p : players_)
            if (p.alive) {
                ++alive;
                last = &p;
            }
        if (alive <= 1) finish(last ? last->name : "");
    }
}

void Game::tick(float dt) {
    if (status_ != GameStatus::Playing) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    ++tickCount_;
    time_ += dt;
    updateTimers(dt);
    movePlayers(dt);
    if (status_ != GameStatus::Playing) return;
    moveGhosts(dt);
    checkCollisions();
    if (status_ == GameStatus::Playing && pellets_.empty()) levelProgress();
}

void Game::updateTimers(float dt) {
    for (Player& player : players_)
        if (player.invuln > 0.0f) player.invuln = std::max(0.0f, player.invuln - dt);

    if (frightenedTimer_ > 0.0f) {
        frightenedTimer_ = std::max(0.0f, frightenedTimer_ - dt);
        if (frightenedTimer_ == 0.0f) {
            for (Ghost& ghost : ghosts_) ghost.frightened = false;
            ghostCombo_ = 0;
        }
    }
    modeTimer_ -= dt;
    if (modeTimer_ <= 0.0f && modeIndex_ < 5) setPhase(modeIndex_ + 1);
}

void Game::advance(Mover& mover, float distance,
                   const std::function<bool(Mover&)>& choose) {
    int guard = 0;
    while (distance > 1e-6f && guard++ < 64) {
        if (!mover.moving()) {
            if (!choose(mover)) break;
        }
        float remaining = 1.0f - mover.progress;
        float step = std::min(distance, remaining);
        mover.progress += step;
        distance -= step;
        if (mover.progress >= 1.0f - 1e-5f) {
            mover.tx += dirX(mover.dir);
            mover.ty += dirY(mover.dir);
            mover.tx = maze_.wrapX(mover.ty, mover.tx);
            mover.progress = 0.0f;
            if (!choose(mover)) break;
        }
    }
}

void Game::movePlayers(float dt) {
    const float speed = 7.8f;
    for (Player& player : players_) {
        if (!player.alive || player.isGhost) continue;
        advance(player.mover, speed * dt, [this, &player](Mover&) {
            return choosePacman(player);
        });
    }
}

bool Game::chooseHumanGhost(Ghost& ghost) {
    Mover& mover = ghost.mover;
    if (ghost.queued != Dir::None) {
        IVec next = maze_.wrapped(mover.tx + dirX(ghost.queued),
                                  mover.ty + dirY(ghost.queued));
        if (maze_.walkable(next.x, next.y, true) &&
            maze_.at(next.x, next.y) != '-')
            mover.dir = ghost.queued;
    }
    if (mover.moving()) {
        IVec next = maze_.wrapped(mover.tx + dirX(mover.dir),
                                  mover.ty + dirY(mover.dir));
        if (!maze_.walkable(next.x, next.y, true) ||
            maze_.at(next.x, next.y) == '-') {
            mover.dir = Dir::None;
            return false;
        }
        return true;
    }
    return false;
}

bool Game::choosePacman(Player& player) {
    Mover& mover = player.mover;
    eatAt(player, mover.tx, mover.ty);
    if (player.queued != Dir::None) {
        IVec next = maze_.wrapped(mover.tx + dirX(player.queued),
                                  mover.ty + dirY(player.queued));
        if (maze_.walkable(next.x, next.y, false)) {
            mover.dir = player.queued;
        }
    }
    if (mover.moving()) {
        IVec next = maze_.wrapped(mover.tx + dirX(mover.dir),
                                  mover.ty + dirY(mover.dir));
        if (!maze_.walkable(next.x, next.y, false)) {
            mover.dir = Dir::None;
            return false;
        }
        return true;
    }
    return false;
}

void Game::eatAt(Player& player, int x, int y) {
    int key = maze_.key(x, y);
    auto it = pellets_.find(key);
    if (it == pellets_.end()) return;
    uint8_t points = it->second;
    pellets_.erase(it);
    player.score = static_cast<uint16_t>(std::min<int>(65535, player.score + points));
    if (points >= 50) {
        frightenedTimer_ = std::max(2.0f, 7.0f - (level_ - 1) * 0.35f);
        ghostCombo_ = 0;
        for (Ghost& ghost : ghosts_)
            if (ghost.state == GHOST_ACTIVE || ghost.state == GHOST_EXITING)
                ghost.frightened = true;
        emit(EVENT_POWER, x, y, points, player.id);
    } else {
        emit(EVENT_PELLET, x, y, points, player.id);
    }
    if (pellets_.empty()) emit(EVENT_LEVEL, x, y, 0, player.id);
}

std::vector<Dir> Game::ghostDirs(const Ghost& ghost) const {
    std::vector<Dir> dirs;
    for (Dir dir : kDirs) {
        IVec next = maze_.wrapped(ghost.mover.tx + dirX(dir),
                                  ghost.mover.ty + dirY(dir));
        if (!maze_.walkable(next.x, next.y, true)) continue;
        if (maze_.at(next.x, next.y) == '-' && ghost.state != GHOST_EATEN &&
            ghost.state != GHOST_EXITING)
            continue;
        dirs.push_back(dir);
    }
    return dirs;
}

IVec Game::ghostTarget(const Ghost& ghost) const {
    if ((modeIndex_ % 2) == 0) {
        static const IVec corners[4] = {{maze_.width - 2, 1}, {1, 1},
                                        {maze_.width - 2, maze_.height - 2},
                                        {1, maze_.height - 2}};
        return corners[ghost.index % 4];
    }
    const Player* target = nullptr;
    int best = 1 << 30;
    for (const Player& player : players_) {
        if (!player.alive) continue;
        int distance = std::abs(player.mover.tx - ghost.mover.tx) +
                       std::abs(player.mover.ty - ghost.mover.ty);
        if (distance < best) {
            best = distance;
            target = &player;
        }
    }
    if (!target) return {maze_.width / 2, maze_.height / 2};
    int px = target->mover.tx;
    int py = target->mover.ty;
    int dx = dirX(target->mover.dir);
    int dy = dirY(target->mover.dir);
    switch (ghost.index) {
        case 0: return {px, py};
        case 1: return {px + dx * 4, py + dy * 4};
        case 2: return {px + dx * 2, py + dy * 2};
        default: {
            int distance = std::abs(px - ghost.mover.tx) + std::abs(py - ghost.mover.ty);
            if (distance > 8) return {px, py};
            return {ghost.index % 2 ? 1 : maze_.width - 2, 1};
        }
    }
}

void Game::chooseGhost(Ghost& ghost) {
    Mover& mover = ghost.mover;
    if (ghost.state == GHOST_EATEN) {
        if (mover.tx == ghost.spawnX && mover.ty == ghost.spawnY) {
            ghost.state = GHOST_WAITING;
            ghost.timer = 2.2f;
            mover.dir = Dir::None;
            return;
        }
        DirectionHint hint = maze_.nextStep({mover.tx, mover.ty},
                                            {ghost.spawnX, ghost.spawnY});
        if (!hint.found) {
            mover.dir = Dir::None;
            return;
        }
        mover.dir = (hint.dx > 0) ? Dir::Right : (hint.dx < 0) ? Dir::Left
                   : (hint.dy > 0) ? Dir::Down : Dir::Up;
        return;
    }

    if (ghost.state == GHOST_EXITING) {
        if (mover.tx == maze_.exitTile.x && mover.ty == maze_.exitTile.y) {
            ghost.state = GHOST_ACTIVE;
            ghost.frightened = frightenedTimer_ > 0.0f;
        } else {
            DirectionHint hint = maze_.nextStep({mover.tx, mover.ty}, maze_.exitTile);
            if (!hint.found) {
                mover.dir = Dir::None;
                return;
            }
            mover.dir = (hint.dx > 0) ? Dir::Right : (hint.dx < 0) ? Dir::Left
                       : (hint.dy > 0) ? Dir::Down : Dir::Up;
            return;
        }
    }

    std::vector<Dir> dirs = ghostDirs(ghost);
    if (mover.moving()) {
        Dir reverse = opposite(mover.dir);
        std::vector<Dir> filtered;
        for (Dir dir : dirs)
            if (dir != reverse) filtered.push_back(dir);
        if (!filtered.empty()) dirs.swap(filtered);
    }
    if (dirs.empty()) {
        if (mover.moving()) mover.dir = opposite(mover.dir);
        else mover.dir = Dir::None;
        return;
    }
    if (ghost.frightened) {
        std::uniform_int_distribution<int> pick(0, static_cast<int>(dirs.size()) - 1);
        mover.dir = dirs[pick(rng_)];
        return;
    }
    IVec target = ghostTarget(ghost);
    Dir bestDir = dirs[0];
    int bestDistance = 1 << 30;
    for (Dir dir : dirs) {
        int nx = mover.tx + dirX(dir);
        int ny = mover.ty + dirY(dir);
        int distance = (nx - target.x) * (nx - target.x) + (ny - target.y) * (ny - target.y);
        if (distance < bestDistance) {
            bestDistance = distance;
            bestDir = dir;
        }
    }
    mover.dir = bestDir;
}

void Game::moveGhosts(float dt) {
    for (Ghost& ghost : ghosts_) {
        if (ghost.state == GHOST_WAITING) {
            ghost.timer -= dt;
            if (ghost.timer <= 0.0f) {
                ghost.state = GHOST_EXITING;
                ghost.frightened = false;
            }
            continue;
        }
        if (ghost.human && ghost.state == GHOST_ACTIVE) {
            float speed = ghost.frightened ? 5.4f : ghostSpeed_;
            advance(ghost.mover, speed * dt, [this, &ghost](Mover&) {
                return chooseHumanGhost(ghost);
            });
            continue;
        }
        float speed = ghostSpeed_;
        if (ghost.state == GHOST_EATEN) speed = 13.0f;
        else if (ghost.frightened) speed = 5.4f;
        advance(ghost.mover, speed * dt, [this, &ghost](Mover&) {
            chooseGhost(ghost);
            return ghost.mover.moving();
        });
    }
}

void Game::checkCollisions() {
    for (Player& player : players_) {
        if (player.isGhost || !player.alive || player.invuln > 0.0f) continue;
        Vec2 pp = player.mover.position();
        for (Ghost& ghost : ghosts_) {
            if (ghost.state == GHOST_WAITING || ghost.state == GHOST_EATEN)
                continue;
            Vec2 gp = ghost.mover.position();
            float dx = gp.x - pp.x;
            float dy = gp.y - pp.y;
            if (dx * dx + dy * dy > 0.60f * 0.60f) continue;
            if (ghost.frightened) {
                ghost.state = GHOST_EATEN;
                ghost.frightened = false;
                int points = 200 << std::min(ghostCombo_, 3);
                ++ghostCombo_;
                player.score = static_cast<uint16_t>(
                    std::min<int>(65535, player.score + points));
                emit(EVENT_GHOST, ghost.mover.tx, ghost.mover.ty,
                     static_cast<uint16_t>(points), player.id);
            } else {
                if (ghost.human && ghost.playerId >= 0) {
                    Player* catcher = playerById(ghost.playerId);
                    if (catcher) {
                        catcher->score = static_cast<uint16_t>(
                            std::min<int>(65535, catcher->score + 300));
                    }
                }
                killPlayer(player, &ghost);
                break;
            }
        }
        if (status_ != GameStatus::Playing) return;
    }
}

void Game::killPlayer(Player& player, Ghost* catcher) {
    (void)catcher;
    if (player.invuln > 0.0f || !player.alive) return;
    emit(EVENT_DEATH, player.mover.tx, player.mover.ty, 0, player.id);
    if (mode_ == Mode::Coop || mode_ == Mode::GhostTag) {
        if (sharedLives_ > 0) --sharedLives_;
        if (sharedLives_ <= 0) {
            finish("");
            return;
        }
    } else {
        if (player.lives > 0) --player.lives;
        if (player.lives == 0) {
            player.alive = false;
            emit(EVENT_OUT, player.mover.tx, player.mover.ty, 0, player.id);
            int alive = 0;
            Player* last = nullptr;
            for (Player& p : players_)
                if (p.alive) {
                    ++alive;
                    last = &p;
                }
            if (alive <= 1) {
                finish(last ? last->name : "");
                return;
            }
            resetGhosts();
            return;
        }
    }
    player.reset(2.6f);
    resetGhosts();
}

void Game::levelProgress() {
    if (mode_ == Mode::GhostTag) {
        for (const Player& player : players_) {
            if (!player.isGhost) {
                finish(player.name);
                return;
            }
        }
        finish("");
        return;
    }
    if (mode_ == Mode::Competitive) {
        Player* winner = nullptr;
        for (Player& player : players_) {
            if (!player.alive) continue;
            if (!winner || player.score > winner->score ||
                (player.score == winner->score && player.lives > winner->lives))
                winner = &player;
        }
        finish(winner ? winner->name : "");
        return;
    }
    ++level_;
    pellets_ = maze_.pelletPoints;
    ghostSpeed_ = std::min(9.0f, 7.0f + (level_ - 1) * 0.25f);
    setPhase(0);
    resetGhosts();
    resetPlayers(2.2f);
    emit(EVENT_LEVEL, 0, 0, 0, 0);
}

void Game::finish(const std::string& winner) {
    if (status_ == GameStatus::Over) return;
    status_ = GameStatus::Over;
    winner_ = winner;
    emit(EVENT_OVER, 0, 0, 0, 0);
}

void Game::emit(uint8_t kind, int x, int y, uint16_t points, int player) {
    NetEvent event;
    event.kind = kind;
    event.x = static_cast<int8_t>(x);
    event.y = static_cast<int8_t>(y);
    event.points = points;
    event.player = static_cast<uint8_t>(player);
    events_.push_back(event);
}

StateView Game::snapshot() {
    StateView state;
    state.tick = tickCount_;
    state.mode = mode_;
    state.level = level_;
    state.status = status_;
    state.sharedLives = static_cast<uint8_t>(sharedLives_);
    state.frightCs = static_cast<uint16_t>(std::max(0.0f, frightenedTimer_) * 100.0f);
    state.width = maze_.width;
    state.height = maze_.height;
    for (const Player& player : players_) {
        PlayerView view;
        view.id = player.id;
        view.color = player.color;
        view.name = player.name;
        view.score = player.score;
        view.lives = (mode_ == Mode::Coop || mode_ == Mode::GhostTag)
                         ? static_cast<uint8_t>(sharedLives_)
                         : player.lives;
        view.alive = player.alive;
        view.ghost = player.isGhost;
        view.dir = static_cast<uint8_t>(player.mover.dir);
        Vec2 pos = player.mover.position();
        view.x = pos.x;
        view.y = pos.y;
        view.flags = (view.alive ? 1 : 0) | (player.invuln > 0.0f ? 2 : 0) |
                     (player.isGhost ? 4 : 0);
        state.players.push_back(view);
    }
    for (const Ghost& ghost : ghosts_) {
        GhostView view;
        view.index = static_cast<uint8_t>(ghost.index);
        view.state = ghost.state;
        view.frightened = ghost.frightened;
        view.dir = static_cast<uint8_t>(ghost.mover.dir);
        view.human = ghost.human;
        view.playerId = ghost.playerId;
        view.color = ghost.color;
        if (ghost.human) {
            Player* owner = playerById(ghost.playerId);
            if (owner) view.name = owner->name;
        }
        Vec2 pos = ghost.mover.position();
        view.x = pos.x;
        view.y = pos.y;
        view.flags = (ghost.frightened ? 1 : 0) | (ghost.human ? 2 : 0);
        state.ghosts.push_back(view);
    }
    state.pellets.clear();
    for (const auto& entry : pellets_) state.pellets.insert(entry.first);
    state.events = events_;
    events_.clear();
    return state;
}
