#include "audio.h"
#include "common.h"
#include "net.h"
#include "render.h"

#include <SDL2/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {
volatile std::sig_atomic_t gServerStop = 0;

void handleServerSignal(int) { gServerStop = 1; }

void printUsage(const char* exe) {
    std::printf(
        "PAC-MAN // NEON NETWORK\n"
        "  %s                         Launch the graphical game\n"
        "  %s --server [options]      Run a headless dedicated server\n\n"
        "Server options:\n"
        "  --port N                   TCP port (default %d, auto-increments if busy)\n"
        "  --name \"ROOM NAME\"         Lobby name (max 20 characters)\n"
        "  --max N                    Player slots, 1-4 (default 4)\n"
        "  --help                     Show this help\n\n"
        "The first player who joins a dedicated server becomes its host.\n",
        exe, exe, kDefaultPort);
}

int runDedicatedServer(int argc, char** argv) {
    int port = kDefaultPort;
    int maxPlayers = kMaxPlayers;
    std::string name = "NEON ARCADE SERVER";
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        }
        if (arg == "--port" && i + 1 < argc) {
            port = std::atoi(argv[++i]);
        } else if (arg == "--name" && i + 1 < argc) {
            name = argv[++i];
        } else if (arg == "--max" && i + 1 < argc) {
            maxPlayers = std::atoi(argv[++i]);
        } else {
            std::fprintf(stderr, "Unknown server option: %s\n", arg.c_str());
            printUsage(argv[0]);
            return 2;
        }
    }
    if (port < 1 || port > 65535) {
        std::fprintf(stderr, "Invalid TCP port: %d\n", port);
        return 2;
    }
    std::signal(SIGINT, handleServerSignal);
    std::signal(SIGTERM, handleServerSignal);

    GameServer server;
    std::string error;
    if (!server.start(port, maxPlayers, name, &error)) {
        std::fprintf(stderr, "Could not start server: %s\n", error.c_str());
        return 1;
    }
    std::printf("PAC-MAN // NEON NETWORK dedicated server\n");
    std::printf("  room:  %s\n", name.c_str());
    std::printf("  LAN:   %s\n", server.address().c_str());
    std::printf("  local: 127.0.0.1:%d\n", server.port());
    std::printf("  TCP %d, UDP discovery %d, max %d players\n",
                server.port(), kDiscoveryPort, maxPlayers);
    std::printf("First player to join becomes host. Press Ctrl+C to stop.\n");
    std::fflush(stdout);

    while (!gServerStop)
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::printf("Stopping server...\n");
    server.stop();
    return 0;
}

constexpr float kTile = 22.0f;
constexpr float kMazeX = 90.0f;
constexpr float kMazeY = 106.0f;

struct Rect {
    float x, y, w, h;
    bool contains(float px, float py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

SDL_Color dim(SDL_Color color, int alpha) {
    color.a = static_cast<Uint8>(std::clamp(alpha, 0, 255));
    return color;
}

Mode nextMode(Mode mode) {
    switch (mode) {
        case Mode::Coop: return Mode::Competitive;
        case Mode::Competitive: return Mode::GhostTag;
        default: return Mode::Coop;
    }
}

std::string upper(std::string text) {
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

std::string defaultName() {
    const char* user = std::getenv("USER");
    std::string name = user ? user : "PLAYER";
    name = sanitizeText(name, 14);
    if (name.empty()) name = "PLAYER";
    return upper(name);
}

std::string fitName(const std::string& name) {
    std::string clean = sanitizeText(name, 14);
    if (clean.empty()) clean = "PLAYER";
    return upper(clean);
}

std::vector<std::string> splitAddress(const std::string& value) {
    std::vector<std::string> parts;
    std::string current;
    for (char c : value) {
        if (c == ':') {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    parts.push_back(current);
    return parts;
}

struct Particle {
    float x, y, vx, vy, life, maxLife, size;
    SDL_Color color;
};

struct Popup {
    float x, y, life;
    std::string text;
    SDL_Color color;
};

struct ChatLine {
    std::string text;
    SDL_Color color;
    bool system = false;
};
}  // namespace

class App {
public:
    int run();
    ~App();

private:
    enum class Phase { Menu, Join, Manual, Lobby, Playing, Results, Error };
    enum class Field { None, Name, Chat, Manual };

    SDL_Window* window_ = nullptr;
    SDL_Renderer* sdlRenderer_ = nullptr;
    Renderer renderer_;
    Audio audio_;
    bool running_ = true;
    bool fullscreen_ = false;
    float mouseX_ = -1;
    float mouseY_ = -1;

    Phase phase_ = Phase::Menu;
    int menuIndex_ = 0;
    std::string playerName_ = defaultName();
    Field field_ = Field::None;
    std::string chatInput_;
    std::string manualIp_;
    std::deque<ChatView> chatLog_;
    std::string errorMessage_;

    std::unique_ptr<GameServer> server_;
    NetClient client_;
    std::string serverAddress_;
    std::string joinHost_;
    int joinPort_ = kDefaultPort;
    bool waitingStart_ = false;
    float startRequestAt_ = -1.0f;

    LobbyView lobby_;
    StateView state_;
    bool hasState_ = false;
    EndView end_;
    uint32_t seenStartSerial_ = 0;
    bool spectator_ = false;
    bool isHost_ = false;
    int myId_ = -1;

    std::thread scanThread_;
    std::mutex scanMutex_;
    std::vector<ServerInfo> scanResults_;
    std::atomic<bool> scanDone_{false};
    bool scanning_ = false;
    int joinSelection_ = 0;

    float time_ = 0.0f;
    float shake_ = 0.0f;
    float flash_ = 0.0f;
    float bannerTimer_ = 0.0f;
    std::string banner_;
    std::vector<Particle> particles_;
    std::vector<Popup> popups_;
    bool paused_ = false;
    bool chatActive_ = false;
    int frameCount_ = 0;
    bool captureMode_ = false;
    std::string capturePath_;
    int captureFrame_ = 90;
    bool autoHost_ = false;
    bool autoStart_ = false;
    bool autoStartSent_ = false;
    int autoStartFrame_ = 45;
    bool autoJoin_ = false;
    Mode autoMode_ = Mode::Coop;
    bool autoModeRequested_ = false;
    bool autoModeSet_ = false;

    bool init();
    void saveScreenshot(const std::string& path);
    void shutdown();
    void loop();
    void update(float dt);
    void render();
    void handleEvent(const SDL_Event& event);
    void handleKeyDown(const SDL_KeyboardEvent& key);
    void handleText(const std::string& text);
    void handleClick(float x, float y);

    void startScan();
    void pollScan();
    void startHost();
    void connectToServer(const std::string& host, int port);
    void leaveToMenu();
    void updateModel();
    void processEvents();
    void resetRoundVisuals();

    void drawMenu();
    void drawJoin();
    void drawManual();
    void drawLobby();
    void drawPlaying();
    void drawResults();
    void drawError();
    void drawButton(const Rect& rect, const std::string& label, SDL_Color accent,
                    bool active, int scale = 3);
    void drawChatHistory(float x, float y, float width, int maxLines, int scale);
    void drawParticles();
    void drawPopups();
    void drawPauseOverlay();
    void drawChatInput(float x, float y, float width);
    void drawLives(float x, float y, int lives, SDL_Color color);
    void drawAttract(float y);
    void drawHeader();
    void spawnBurst(float x, float y, SDL_Color color, int count, float speed);
    void addPopup(float x, float y, const std::string& text, SDL_Color color);
    float mazeToPixelX(float tileX) const { return kMazeX + (tileX + 0.5f) * kTile; }
    float mazeToPixelY(float tileY) const { return kMazeY + (tileY + 0.5f) * kTile; }
};

App::~App() {
    if (scanThread_.joinable()) scanThread_.join();
    client_.close();
    if (server_) server_->stop();
    audio_.shutdown();
    renderer_.shutdown();
    if (sdlRenderer_) SDL_DestroyRenderer(sdlRenderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool App::init() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return false;
    SDL_DisplayMode display{};
    SDL_GetCurrentDisplayMode(0, &display);
    float scale = std::min(1.0f, std::min((display.w - 80.0f) / Renderer::W,
                                         (display.h - 80.0f) / Renderer::H));
    scale = std::max(scale, 0.55f);
    int windowW = static_cast<int>(Renderer::W * scale);
    int windowH = static_cast<int>(Renderer::H * scale);
    const char* captureEnv = std::getenv("PACMAN_CAPTURE");
    if (captureEnv && *captureEnv) {
        captureMode_ = true;
        capturePath_ = captureEnv;
        const char* frameEnv = std::getenv("PACMAN_CAPTURE_FRAME");
        if (frameEnv) captureFrame_ = std::max(2, std::atoi(frameEnv));
    }
    autoHost_ = std::getenv("PACMAN_AUTOHOST") != nullptr;
    autoStart_ = std::getenv("PACMAN_AUTOSTART") != nullptr;
    autoJoin_ = std::getenv("PACMAN_AUTOJOIN") != nullptr;
    if (const char* modeEnv = std::getenv("PACMAN_AUTOMODE")) {
        std::string value = modeEnv;
        if (value == "ghost" || value == "ghosttag") {
            autoMode_ = Mode::GhostTag;
            autoModeRequested_ = true;
        } else if (value == "competitive") {
            autoMode_ = Mode::Competitive;
            autoModeRequested_ = true;
        }
    }
    const char* startFrameEnv = std::getenv("PACMAN_AUTOSTART_FRAME");
    if (startFrameEnv) autoStartFrame_ = std::max(2, std::atoi(startFrameEnv));
    Uint32 windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (captureMode_ || std::getenv("PACMAN_HIDDEN")) windowFlags |= SDL_WINDOW_HIDDEN;
    window_ = SDL_CreateWindow("PAC-MAN // NEON NETWORK",
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               windowW, windowH, windowFlags);
    if (!window_) return false;
    if (captureMode_)
        sdlRenderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    else
        sdlRenderer_ = SDL_CreateRenderer(window_, -1,
                                          SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!sdlRenderer_)
        sdlRenderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (!sdlRenderer_) return false;
    SDL_RenderSetLogicalSize(sdlRenderer_, Renderer::W, Renderer::H);
    SDL_SetRenderDrawBlendMode(sdlRenderer_, SDL_BLENDMODE_BLEND);
    renderer_.init(window_, sdlRenderer_);
    if (!captureMode_) audio_.init();
    SDL_StartTextInput();
    return true;
}

void App::shutdown() {
    client_.close();
    if (server_) {
        server_->stop();
        server_.reset();
    }
    if (scanThread_.joinable()) scanThread_.join();
}

void App::startScan() {
    if (scanThread_.joinable()) {
        if (!scanDone_.load()) return;
        scanThread_.join();
    }
    {
        std::lock_guard<std::mutex> lock(scanMutex_);
        scanResults_.clear();
    }
    scanDone_ = false;
    scanning_ = true;
    joinSelection_ = 0;
    scanThread_ = std::thread([this]() {
        auto results = discoverServers(1.35f);
        {
            std::lock_guard<std::mutex> lock(scanMutex_);
            scanResults_ = std::move(results);
        }
        scanDone_ = true;
    });
}

void App::pollScan() {
    if (!scanDone_.load()) return;
    if (scanThread_.joinable()) scanThread_.join();
    {
        std::lock_guard<std::mutex> lock(scanMutex_);
        joinSelection_ = std::clamp(joinSelection_, 0,
                                    std::max(0, static_cast<int>(scanResults_.size()) - 1));
    }
    scanning_ = false;
    scanDone_ = false;
}

void App::startHost() {
    client_.close();
    if (server_) server_->stop();
    server_ = std::make_unique<GameServer>();
    std::string serverName = fitName(playerName_) + "'S ARCADE";
    std::string error;
    if (!server_->start(kDefaultPort, kMaxPlayers, serverName, &error)) {
        errorMessage_ = error;
        phase_ = Phase::Error;
        server_.reset();
        return;
    }
    serverAddress_ = server_->address();
    connectToServer("127.0.0.1", server_->port());
}

void App::connectToServer(const std::string& host, int port) {
    client_.close();
    std::string error;
    if (!client_.connectTo(host, port, fitName(playerName_), false, &error)) {
        errorMessage_ = error;
        phase_ = Phase::Error;
        return;
    }
    joinHost_ = host;
    joinPort_ = port;
    seenStartSerial_ = 0;
    hasState_ = false;
    state_ = StateView{};
    end_ = EndView{};
    lobby_ = LobbyView{};
    chatLog_.clear();
    particles_.clear();
    popups_.clear();
    chatActive_ = false;
    paused_ = false;
    waitingStart_ = false;
    startRequestAt_ = -1.0f;
    field_ = Field::None;
    phase_ = Phase::Lobby;
    chatLog_.push_back(ChatView{"SYSTEM", "CONNECTED. SHARE THE ROOM ADDRESS.", 1});
}

void App::leaveToMenu() {
    client_.close();
    if (server_) {
        server_->stop();
        server_.reset();
    }
    phase_ = Phase::Menu;
    menuIndex_ = 0;
    field_ = Field::None;
    chatActive_ = false;
    paused_ = false;
    waitingStart_ = false;
    startRequestAt_ = -1.0f;
    hasState_ = false;
    state_ = StateView{};
    lobby_ = LobbyView{};
    end_ = EndView{};
    serverAddress_.clear();
    chatLog_.clear();
    chatInput_.clear();
    particles_.clear();
    popups_.clear();
    spectator_ = false;
    isHost_ = false;
    seenStartSerial_ = 0;
}

void App::updateModel() {
    NetClient::Model model = client_.getModel();
    spectator_ = model.spectator;
    isHost_ = model.isHost;
    myId_ = model.myId;
    if (!model.disconnected && model.welcomed && model.hasLobby) {
        if (phase_ == Phase::Lobby) lobby_ = model.lobby;
    }
    if (model.startSerial != seenStartSerial_) {
        seenStartSerial_ = model.startSerial;
        if (model.hasStart && !model.start.map.empty()) {
            renderer_.setMaze(model.start.map, kTile);
            if (model.hasState) {
                state_ = model.state;
                hasState_ = true;
            }
            phase_ = Phase::Playing;
            waitingStart_ = false;
            paused_ = false;
            chatActive_ = false;
            field_ = Field::None;
            resetRoundVisuals();
            audio_.start();
        }
    }
    if (phase_ == Phase::Playing && model.hasState) {
        state_ = model.state;
        hasState_ = true;
    } else if ((phase_ == Phase::Results || phase_ == Phase::Lobby) && model.hasState) {
        state_ = model.state;
        hasState_ = true;
    }
    if (model.hasEnd && phase_ != Phase::Results) {
        end_ = model.end;
        phase_ = Phase::Results;
        paused_ = false;
        chatActive_ = false;
        field_ = Field::None;
        waitingStart_ = false;
    }
    for (const ChatView& chat : client_.takeChats()) {
        chatLog_.push_back(chat);
        while (chatLog_.size() > 80) chatLog_.pop_front();
    }
    processEvents();
    if (model.disconnected && phase_ != Phase::Menu && phase_ != Phase::Error) {
        errorMessage_ = model.error.empty() ? "CONNECTION LOST" : model.error;
        client_.close();
        if (server_) {
            server_->stop();
            server_.reset();
        }
        phase_ = Phase::Error;
    }
}

void App::processEvents() {
    auto events = client_.takeEvents();
    if (phase_ != Phase::Playing) return;
    for (const NetEvent& event : events) {
        float px = mazeToPixelX(static_cast<float>(event.x));
        float py = mazeToPixelY(static_cast<float>(event.y));
        SDL_Color color = playerColor(event.player % 4);
        switch (event.kind) {
            case EVENT_PELLET:
                spawnBurst(px, py, rgba(255, 232, 184, 255), 4, 42.0f);
                if (event.player == myId_) audio_.chomp();
                break;
            case EVENT_POWER:
                flash_ = 0.55f;
                spawnBurst(px, py, rgba(255, 210, 105, 255), 18, 120.0f);
                audio_.power();
                addPopup(px, py, "+" + std::to_string(event.points), rgba(255, 220, 120, 255));
                break;
            case EVENT_GHOST:
                shake_ = std::max(shake_, 4.0f);
                spawnBurst(px, py, color, 22, 150.0f);
                addPopup(px, py, "+" + std::to_string(event.points), color);
                audio_.ghost();
                break;
            case EVENT_DEATH:
                shake_ = 12.0f;
                flash_ = 0.28f;
                spawnBurst(px, py, rgba(255, 90, 120, 255), 30, 180.0f);
                addPopup(px, py, "OUCH", rgba(255, 120, 150, 255));
                audio_.death();
                break;
            case EVENT_LEVEL:
                banner_ = "LEVEL " + std::to_string(state_.level);
                bannerTimer_ = 2.2f;
                flash_ = 0.30f;
                audio_.level();
                break;
            case EVENT_OUT:
                spawnBurst(px, py, rgba(255, 255, 255, 220), 20, 100.0f);
                audio_.death();
                addPopup(px, py, "OUT", rgba(255, 255, 255, 220));
                break;
            case EVENT_OVER:
                banner_ = "GAME OVER";
                bannerTimer_ = 1.8f;
                audio_.gameOver();
                break;
            default:
                break;
        }
    }
}

void App::resetRoundVisuals() {
    particles_.clear();
    popups_.clear();
    shake_ = 0.0f;
    flash_ = 0.0f;
    bannerTimer_ = 0.0f;
    banner_.clear();
}

void App::update(float dt) {
    time_ += dt;
    pollScan();
    updateModel();
    shake_ = std::max(0.0f, shake_ - dt * 22.0f);
    flash_ = std::max(0.0f, flash_ - dt * 1.8f);
    bannerTimer_ = std::max(0.0f, bannerTimer_ - dt);
    if (waitingStart_ && startRequestAt_ >= 0.0f &&
        time_ - startRequestAt_ > 2.2f) {
        waitingStart_ = false;
        startRequestAt_ = -1.0f;
    }
    for (Particle& particle : particles_) {
        particle.life -= dt;
        particle.x += particle.vx * dt;
        particle.y += particle.vy * dt;
        particle.vy += 70.0f * dt;
        particle.vx *= 0.98f;
    }
    particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                   [](const Particle& p) { return p.life <= 0.0f; }),
                     particles_.end());
    for (Popup& popup : popups_) popup.life -= dt;
    popups_.erase(std::remove_if(popups_.begin(), popups_.end(),
                                [](const Popup& p) { return p.life <= 0.0f; }),
                  popups_.end());
}

void App::spawnBurst(float x, float y, SDL_Color color, int count, float speed) {
    std::mt19937 rng(static_cast<unsigned>(time_ * 100000.0f) ^ count);
    std::uniform_real_distribution<float> angle(0.0f, 6.2831853f);
    std::uniform_real_distribution<float> force(speed * 0.35f, speed);
    for (int i = 0; i < count; ++i) {
        float a = angle(rng);
        float v = force(rng);
        Particle p;
        p.x = x;
        p.y = y;
        p.vx = std::cos(a) * v;
        p.vy = std::sin(a) * v;
        p.maxLife = 0.35f + (i % 5) * 0.07f;
        p.life = p.maxLife;
        p.size = 1.5f + (i % 3);
        p.color = color;
        particles_.push_back(p);
    }
}

void App::addPopup(float x, float y, const std::string& text, SDL_Color color) {
    popups_.push_back(Popup{x, y, 0.9f, text, color});
}

void App::loop() {
    auto previous = std::chrono::steady_clock::now();
    while (running_) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) handleEvent(event);
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - previous).count();
        previous = now;
        dt = std::clamp(dt, 0.0f, 0.05f);
        update(dt);
        ++frameCount_;
        if (autoHost_ && frameCount_ == 3 && phase_ == Phase::Menu) startHost();
        if (autoJoin_ && frameCount_ == 3 && phase_ == Phase::Menu) {
            phase_ = Phase::Join;
            startScan();
        }
        if (autoJoin_ && phase_ == Phase::Join && !scanning_) {
            ServerInfo info;
            bool found = false;
            {
                std::lock_guard<std::mutex> lock(scanMutex_);
                if (!scanResults_.empty()) {
                    info = scanResults_.front();
                    found = true;
                }
            }
            if (found) {
                autoJoin_ = false;
                connectToServer(info.host, info.port);
            }
        }
        if (autoModeRequested_ && !autoModeSet_ && phase_ == Phase::Lobby &&
            isHost_ && frameCount_ > 20) {
            client_.sendConfig(autoMode_);
            autoModeSet_ = true;
        }
        if (autoStart_ && phase_ == Phase::Lobby && !autoStartSent_ && frameCount_ > autoStartFrame_) {
            client_.sendStart();
            waitingStart_ = true;
            startRequestAt_ = time_;
            autoStartSent_ = true;
        }
        render();
        if (captureMode_ && frameCount_ >= captureFrame_) {
            saveScreenshot(capturePath_);
            running_ = false;
        }
    }
}

void App::handleEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_QUIT:
            running_ = false;
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_CLOSE) running_ = false;
            break;
        case SDL_KEYDOWN:
            handleKeyDown(event.key);
            break;
        case SDL_TEXTINPUT:
            handleText(event.text.text);
            break;
        case SDL_MOUSEMOTION: {
            float lx = 0, ly = 0;
            SDL_RenderWindowToLogical(sdlRenderer_, event.motion.x, event.motion.y, &lx, &ly);
            mouseX_ = lx;
            mouseY_ = ly;
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
            if (event.button.button == SDL_BUTTON_LEFT) {
                float lx = 0, ly = 0;
                SDL_RenderWindowToLogical(sdlRenderer_, event.button.x, event.button.y,
                                          &lx, &ly);
                mouseX_ = lx;
                mouseY_ = ly;
                handleClick(lx, ly);
            }
            break;
        default:
            break;
    }
}

void App::handleText(const std::string& text) {
    if (field_ == Field::None) return;
    for (char c : text) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || u > 126) continue;
        if (field_ == Field::Name && playerName_.size() < 14) playerName_.push_back(c);
        else if (field_ == Field::Chat && chatInput_.size() < 140) chatInput_.push_back(c);
        else if (field_ == Field::Manual && manualIp_.size() < 63) manualIp_.push_back(c);
    }
}

void App::handleKeyDown(const SDL_KeyboardEvent& key) {
    SDL_Keycode code = key.keysym.sym;
    if (code == SDLK_F11 && !key.repeat) {
        fullscreen_ = !fullscreen_;
        SDL_SetWindowFullscreen(window_, fullscreen_ ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
        return;
    }
    if (code == SDLK_BACKSPACE) {
        if (field_ == Field::Name && !playerName_.empty()) playerName_.pop_back();
        else if (field_ == Field::Chat && !chatInput_.empty()) chatInput_.pop_back();
        else if (field_ == Field::Manual && !manualIp_.empty()) manualIp_.pop_back();
        return;
    }
    if (code == SDLK_RETURN || code == SDLK_KP_ENTER) {
        if (field_ == Field::Name) {
            field_ = Field::None;
            return;
        }
        if (field_ == Field::Chat) {
            std::string text = sanitizeText(chatInput_, 140);
            if (!text.empty()) client_.sendChat(text);
            chatInput_.clear();
            chatActive_ = false;
            field_ = Field::None;
            return;
        }
        if (field_ == Field::Manual) {
            field_ = Field::None;
            std::vector<std::string> parts = splitAddress(manualIp_);
            std::string host = parts.empty() ? manualIp_ : parts[0];
            int port = kDefaultPort;
            if (parts.size() >= 2 && !parts[1].empty()) port = std::atoi(parts[1].c_str());
            if (!host.empty()) connectToServer(host, port);
            return;
        }
    }
    if (code == SDLK_ESCAPE) {
        if (field_ != Field::None) {
            if (chatActive_) chatActive_ = false;
            field_ = Field::None;
            return;
        }
        if (phase_ == Phase::Lobby || phase_ == Phase::Playing ||
            phase_ == Phase::Results || phase_ == Phase::Join ||
            phase_ == Phase::Manual) {
            if (phase_ == Phase::Playing) {
                paused_ = !paused_;
            } else if (phase_ == Phase::Results) {
                leaveToMenu();
            } else {
                leaveToMenu();
            }
        } else if (phase_ == Phase::Error) {
            leaveToMenu();
        }
        return;
    }

    switch (phase_) {
        case Phase::Menu:
            if (code == SDLK_TAB) {
                field_ = field_ == Field::Name ? Field::None : Field::Name;
                return;
            }
            if (code == SDLK_UP) menuIndex_ = (menuIndex_ + 2) % 3;
            else if (code == SDLK_DOWN) menuIndex_ = (menuIndex_ + 1) % 3;
            else if (code == SDLK_RETURN || code == SDLK_KP_ENTER) {
                if (menuIndex_ == 0) startHost();
                else if (menuIndex_ == 1) {
                    phase_ = Phase::Join;
                    startScan();
                } else {
                    running_ = false;
                }
            }
            break;
        case Phase::Join: {
            int count = 0;
            {
                std::lock_guard<std::mutex> lock(scanMutex_);
                count = static_cast<int>(scanResults_.size());
            }
            if (code == SDLK_UP && count > 0) joinSelection_ = (joinSelection_ + count - 1) % count;
            else if (code == SDLK_DOWN && count > 0) joinSelection_ = (joinSelection_ + 1) % count;
            else if ((code == SDLK_RETURN || code == SDLK_KP_ENTER) && count > 0) {
                ServerInfo info;
                {
                    std::lock_guard<std::mutex> lock(scanMutex_);
                    info = scanResults_[joinSelection_];
                }
                connectToServer(info.host, info.port);
            } else if (code == SDLK_r) startScan();
            else if (code == SDLK_m) {
                phase_ = Phase::Manual;
                field_ = Field::Manual;
                manualIp_.clear();
            }
            break;
        }
        case Phase::Manual:
            break;
        case Phase::Lobby:
            if (code == SDLK_t) {
                chatActive_ = true;
                field_ = Field::Chat;
                chatInput_.clear();
            } else if (code == SDLK_m && isHost_ && !waitingStart_) {
                client_.sendConfig(nextMode(lobby_.mode));
            } else if (code == SDLK_r && !isHost_ && !spectator_) {
                bool ready = false;
                for (const LobbyPlayerView& p : lobby_.players)
                    if (p.id == client_.getModel().myId) ready = p.ready;
                client_.sendReady(!ready);
            } else if ((code == SDLK_RETURN || code == SDLK_KP_ENTER || code == SDLK_s) &&
                       isHost_ && !waitingStart_) {
                client_.sendStart();
                waitingStart_ = true;
                startRequestAt_ = time_;
            }
            break;
        case Phase::Playing: {
            if (code == SDLK_t && !paused_) {
                chatActive_ = true;
                field_ = Field::Chat;
                chatInput_.clear();
                return;
            }
            if (chatActive_ || paused_) {
                if (paused_ && code == SDLK_q) leaveToMenu();
                return;
            }
            Dir dir = Dir::None;
            if (code == SDLK_UP || code == SDLK_w) dir = Dir::Up;
            else if (code == SDLK_DOWN || code == SDLK_s) dir = Dir::Down;
            else if (code == SDLK_LEFT || code == SDLK_a) dir = Dir::Left;
            else if (code == SDLK_RIGHT || code == SDLK_d) dir = Dir::Right;
            if (dir != Dir::None && !spectator_) client_.sendInput(dir);
            break;
        }
        case Phase::Results:
            if ((code == SDLK_RETURN || code == SDLK_KP_ENTER || code == SDLK_s) &&
                isHost_ && !waitingStart_) {
                client_.sendStart();
                waitingStart_ = true;
                startRequestAt_ = time_;
            }
            break;
        case Phase::Error:
            if (code == SDLK_RETURN || code == SDLK_KP_ENTER) leaveToMenu();
            break;
    }
}

void App::handleClick(float x, float y) {
    if (phase_ == Phase::Menu) {
        Rect nameBox{200, 355, 410, 50};
        if (nameBox.contains(x, y)) {
            field_ = Field::Name;
            return;
        }
        field_ = Field::None;
        for (int i = 0; i < 3; ++i) {
            Rect button{200, 430.0f + i * 70.0f, 410, 54};
            if (!button.contains(x, y)) continue;
            menuIndex_ = i;
            if (i == 0) startHost();
            else if (i == 1) {
                phase_ = Phase::Join;
                startScan();
            } else {
                running_ = false;
            }
            return;
        }
    } else if (phase_ == Phase::Join) {
        int count = 0;
        {
            std::lock_guard<std::mutex> lock(scanMutex_);
            count = static_cast<int>(scanResults_.size());
        }
        for (int i = 0; i < count; ++i) {
            Rect card{250, 250.0f + i * 108.0f, 940, 92};
            if (card.contains(x, y)) {
                ServerInfo info;
                {
                    std::lock_guard<std::mutex> lock(scanMutex_);
                    info = scanResults_[i];
                }
                connectToServer(info.host, info.port);
                return;
            }
        }
        Rect rescan{250, 740, 280, 54};
        Rect manual{560, 740, 280, 54};
        Rect back{870, 740, 280, 54};
        if (rescan.contains(x, y)) startScan();
        else if (manual.contains(x, y)) {
            phase_ = Phase::Manual;
            field_ = Field::Manual;
            manualIp_.clear();
        } else if (back.contains(x, y)) leaveToMenu();
    } else if (phase_ == Phase::Manual) {
        Rect fieldRect{380, 415, 680, 56};
        if (fieldRect.contains(x, y)) {
            field_ = Field::Manual;
            return;
        }
        Rect connect{420, 515, 280, 54};
        Rect back{740, 515, 280, 54};
        if (connect.contains(x, y)) {
            std::vector<std::string> parts = splitAddress(manualIp_);
            std::string host = parts.empty() ? manualIp_ : parts[0];
            int port = kDefaultPort;
            if (parts.size() >= 2 && !parts[1].empty()) port = std::atoi(parts[1].c_str());
            if (!host.empty()) connectToServer(host, port);
        } else if (back.contains(x, y)) {
            leaveToMenu();
        }
    } else if (phase_ == Phase::Lobby) {
        Rect modeButton{790, 300, 520, 60};
        Rect start{100, 812, 300, 54};
        Rect ready{320, 812, 280, 54};
        Rect leave{1040, 812, 300, 54};
        if (modeButton.contains(x, y) && isHost_ && !waitingStart_) {
            client_.sendConfig(nextMode(lobby_.mode));
        } else if (start.contains(x, y) && isHost_ && !waitingStart_) {
            client_.sendStart();
            waitingStart_ = true;
            startRequestAt_ = time_;
        } else if (ready.contains(x, y) && !isHost_ && !spectator_) {
            bool isReady = false;
            for (const LobbyPlayerView& p : lobby_.players)
                if (p.id == client_.getModel().myId) isReady = p.ready;
            client_.sendReady(!isReady);
        } else if (leave.contains(x, y)) {
            leaveToMenu();
        }
    } else if (phase_ == Phase::Results) {
        Rect again{430, 700, 260, 54};
        Rect leave{750, 700, 260, 54};
        if (again.contains(x, y) && isHost_ && !waitingStart_) {
            client_.sendStart();
            waitingStart_ = true;
            startRequestAt_ = time_;
        } else if (leave.contains(x, y)) {
            leaveToMenu();
        }
    } else if (phase_ == Phase::Error) {
        Rect back{570, 640, 300, 54};
        if (back.contains(x, y)) leaveToMenu();
    }
}

void App::drawButton(const Rect& rect, const std::string& label, SDL_Color accent,
                     bool active, int scale) {
    bool hover = rect.contains(mouseX_, mouseY_);
    if (active || hover) {
        renderer_.rect(rect.x, rect.y, rect.w, rect.h, dim(accent, 32));
        renderer_.line(rect.x, rect.y, rect.x + rect.w, rect.y, accent, 5.0f);
        renderer_.line(rect.x, rect.y + rect.h, rect.x + rect.w, rect.y + rect.h,
                      accent, 5.0f);
        renderer_.line(rect.x, rect.y, rect.x, rect.y + rect.h, accent, 5.0f);
        renderer_.line(rect.x + rect.w, rect.y, rect.x + rect.w, rect.y + rect.h,
                      accent, 5.0f);
    } else {
        renderer_.rect(rect.x, rect.y, rect.w, rect.h, rgba(9, 16, 35, 210));
        renderer_.line(rect.x, rect.y, rect.x + rect.w, rect.y, dim(accent, 120), 2.0f);
        renderer_.line(rect.x, rect.y + rect.h, rect.x + rect.w, rect.y + rect.h,
                       dim(accent, 120), 2.0f);
        renderer_.line(rect.x, rect.y, rect.x, rect.y + rect.h, dim(accent, 120), 2.0f);
        renderer_.line(rect.x + rect.w, rect.y, rect.x + rect.w, rect.y + rect.h,
                       dim(accent, 120), 2.0f);
    }
    renderer_.textCentered(rect.x + rect.w * 0.5f,
                          rect.y + (rect.h - renderer_.textHeight(label, scale)) * 0.5f - 1,
                          label, scale, active || hover ? rgba(255, 255, 255, 255) : accent,
                          active || hover, 2.0f);
}

void App::drawMenu() {
    SDL_Color yellow = rgba(255, 213, 74, 255);
    SDL_Color cyan = rgba(90, 229, 255, 255);
    SDL_Color magenta = rgba(255, 91, 192, 255);
    renderer_.textCentered(Renderer::W / 2.0f, 62, "PAC-MAN", 16, yellow, true, 7.0f);
    renderer_.textCentered(Renderer::W / 2.0f, 215, "NEON NETWORK", 4, cyan, true, 3.0f);
    renderer_.textCentered(Renderer::W / 2.0f, 258,
                           "LOCAL ARCADE // CO-OP + COMPETITIVE + GHOST TAG // UP TO 4 PLAYERS",
                           2, rgba(190, 215, 255, 210));

    renderer_.panel(170, 300, 470, 360, cyan);
    renderer_.text(200, 320, "PLAYER NAME", 2, cyan, true, 1.0f);
    Rect nameBox{200, 355, 410, 50};
    renderer_.rect(nameBox.x, nameBox.y, nameBox.w, nameBox.h,
                   field_ == Field::Name ? rgba(30, 58, 90, 220) : rgba(8, 14, 30, 220));
    renderer_.line(nameBox.x, nameBox.y, nameBox.x + nameBox.w, nameBox.y,
                   field_ == Field::Name ? yellow : dim(cyan, 150), 2.0f);
    renderer_.line(nameBox.x, nameBox.y + nameBox.h, nameBox.x + nameBox.w,
                   nameBox.y + nameBox.h, field_ == Field::Name ? yellow : dim(cyan, 150),
                   2.0f);
    std::string name = playerName_.empty() ? "PLAYER" : playerName_;
    renderer_.text(nameBox.x + 16, nameBox.y + 14, name, 3,
                   playerName_.empty() ? rgba(140, 160, 190, 180) : rgba(255, 255, 255, 255));
    if (field_ == Field::Name && static_cast<int>(time_ * 2) % 2 == 0) {
        float caretX = nameBox.x + 16 + renderer_.textWidth(name, 3) + 3;
        renderer_.rect(caretX, nameBox.y + 13, 3, 25, yellow);
    }
    renderer_.text(200, 407, "TAB TO EDIT", 1, rgba(150, 175, 205, 180));

    drawButton({200, 430, 410, 54}, "HOST GAME", yellow, menuIndex_ == 0);
    drawButton({200, 500, 410, 54}, "JOIN GAME", cyan, menuIndex_ == 1);
    drawButton({200, 570, 410, 54}, "QUIT", rgba(255, 110, 140, 255), menuIndex_ == 2);

    renderer_.panel(700, 300, 570, 360, magenta);
    renderer_.text(735, 322, "LAN PARTY", 4, magenta, true, 2.0f);
    renderer_.text(735, 382, "HOST A ROOM ON THIS MACHINE", 2, rgba(225, 235, 255, 230));
    renderer_.text(735, 416, "FRIENDS JOIN BY AUTO-DISCOVERY", 2, rgba(225, 235, 255, 230));
    renderer_.text(735, 450, "OR TYPE THE ROOM ADDRESS", 2, rgba(225, 235, 255, 230));
    renderer_.text(735, 484, "NO ACCOUNTS. LAN OR INTERNET.", 2, cyan);
    renderer_.text(735, 518, "ARROWS / WASD TO MOVE", 2, rgba(160, 190, 220, 200));
    float ghostY = 586;
    for (int i = 0; i < 4; ++i) {
        renderer_.drawGhost(780 + i * 92, ghostY, 19,
                            i, static_cast<uint8_t>(Dir::Right), false,
                            GHOST_ACTIVE, time_ + i * 0.2f, false);
    }
    renderer_.drawPacman(1190, ghostY, 21, static_cast<uint8_t>(Dir::Left),
                         yellow, time_);
    renderer_.text(1115, 620, "WAKA", 1, dim(yellow, 200));

    drawAttract(806);
    renderer_.textCentered(Renderer::W / 2.0f, 866,
                           "ARROWS + ENTER / MOUSE TO SELECT    F11 FULLSCREEN",
                           1, rgba(130, 160, 200, 180));
}

void App::drawAttract(float y) {
    float t = std::fmod(time_ * 150.0f, Renderer::W + 360.0f) - 180.0f;
    for (int i = 0; i < 4; ++i) {
        float offset = (i + 1) * 56.0f;
        renderer_.drawGhost(t - offset, y, 15, i,
                            static_cast<uint8_t>(Dir::Right), false,
                            GHOST_ACTIVE, time_ + i * 0.3f, false);
    }
    renderer_.drawPacman(t, y, 18, static_cast<uint8_t>(Dir::Right),
                         rgba(255, 213, 74, 255), time_);
    for (int i = 0; i < 7; ++i) {
        float px = std::fmod(t + i * 24.0f, Renderer::W);
        renderer_.circle(px, y, 2.0f, rgba(255, 235, 190, 200));
    }
}

void App::drawJoin() {
    SDL_Color cyan = rgba(90, 229, 255, 255);
    SDL_Color yellow = rgba(255, 213, 74, 255);
    renderer_.textCentered(Renderer::W / 2.0f, 62, "JOIN A GAME", 12, cyan, true, 5.0f);
    renderer_.textCentered(Renderer::W / 2.0f, 188,
                           "START A ROOM ON A FRIEND'S MACHINE, THEN PICK IT BELOW",
                           2, rgba(180, 210, 240, 220));
    renderer_.panel(220, 210, 1000, 520, cyan);

    std::vector<ServerInfo> results;
    {
        std::lock_guard<std::mutex> lock(scanMutex_);
        results = scanResults_;
    }
    if (scanning_) {
        renderer_.textCentered(Renderer::W / 2.0f, 380, "SCANNING LOCAL NETWORK", 4,
                               yellow, true, 2.0f);
        float spin = time_ * 3.0f;
        for (int i = 0; i < 3; ++i) {
            float a = spin + i * 2.094f;
            renderer_.circle(Renderer::W / 2.0f + std::cos(a) * 34,
                             460 + std::sin(a) * 34, 6,
                             i == 0 ? yellow : dim(cyan, 150));
        }
    } else if (results.empty()) {
        renderer_.textCentered(Renderer::W / 2.0f, 350, "NO ROOMS FOUND", 5,
                               rgba(255, 110, 140, 255), true, 2.0f);
        renderer_.textCentered(Renderer::W / 2.0f, 420,
                               "MAKE SURE THE HOST IS IN THE LOBBY AND BOTH DEVICES ARE ON THE SAME WI-FI",
                               2, rgba(190, 210, 235, 220));
        renderer_.textCentered(Renderer::W / 2.0f, 456,
                               "YOU CAN ALSO ENTER THE HOST ADDRESS MANUALLY",
                               2, rgba(190, 210, 235, 220));
    } else {
        int count = std::min<int>(4, static_cast<int>(results.size()));
        for (int i = 0; i < count; ++i) {
            const ServerInfo& info = results[i];
            bool selected = i == joinSelection_;
            Rect card{250, 250.0f + i * 108.0f, 940, 92};
            bool hover = card.contains(mouseX_, mouseY_);
            renderer_.rect(card.x, card.y, card.w, card.h,
                           selected || hover ? rgba(30, 58, 90, 220)
                                             : rgba(8, 14, 30, 220));
            renderer_.line(card.x, card.y, card.x + card.w, card.y,
                           selected || hover ? yellow : dim(cyan, 100), 2.0f);
            renderer_.line(card.x, card.y + card.h, card.x + card.w, card.y + card.h,
                           selected || hover ? yellow : dim(cyan, 100), 2.0f);
            renderer_.line(card.x, card.y, card.x, card.y + card.h,
                           selected || hover ? yellow : dim(cyan, 100), 2.0f);
            renderer_.line(card.x + card.w, card.y, card.x + card.w, card.y + card.h,
                           selected || hover ? yellow : dim(cyan, 100), 2.0f);
            renderer_.text(card.x + 24, card.y + 18, upper(info.name), 3,
                           selected || hover ? yellow : cyan, false);
            renderer_.text(card.x + 24, card.y + 56,
                           upper(info.host + ":" + std::to_string(info.port)), 2,
                           rgba(180, 205, 230, 220));
            std::string status = std::to_string(info.players) + "/" +
                                 std::to_string(info.maxPlayers) + " PLAYERS";
            renderer_.text(card.x + 500, card.y + 22, status, 2,
                           rgba(225, 235, 255, 230));
            std::string mode = modeName(info.mode);
            renderer_.text(card.x + 500, card.y + 56,
                           mode + (info.playing ? " // IN PROGRESS" : " // LOBBY"), 2,
                           info.playing ? rgba(255, 170, 90, 230) : rgba(100, 255, 160, 230));
            renderer_.text(card.x + card.w - 130, card.y + 32, "JOIN >", 2, yellow);
        }
    }
    drawButton({250, 740, 280, 54}, "RESCAN", cyan, false, 2);
    drawButton({560, 740, 280, 54}, "ENTER IP", rgba(255, 213, 74, 255), false, 2);
    drawButton({870, 740, 280, 54}, "BACK", rgba(255, 110, 140, 255), false, 2);
    renderer_.textCentered(Renderer::W / 2.0f, 866,
                           "UP/DOWN TO SELECT   ENTER TO JOIN   R RESCAN   M MANUAL   ESC BACK",
                           1, rgba(130, 160, 200, 180));
}

void App::drawManual() {
    SDL_Color cyan = rgba(90, 229, 255, 255);
    SDL_Color yellow = rgba(255, 213, 74, 255);
    renderer_.textCentered(Renderer::W / 2.0f, 80, "CONNECT BY IP", 11, cyan, true, 4.0f);
    renderer_.textCentered(Renderer::W / 2.0f, 210,
                           "ASK THE HOST FOR THE ADDRESS SHOWN IN THEIR LOBBY",
                           2, rgba(190, 215, 240, 220));
    renderer_.panel(340, 270, 760, 350, cyan);
    renderer_.text(380, 300, "ROOM ADDRESS", 2, yellow);
    Rect fieldRect{380, 415, 680, 56};
    renderer_.rect(fieldRect.x, fieldRect.y, fieldRect.w, fieldRect.h,
                   rgba(8, 14, 30, 230));
    renderer_.line(fieldRect.x, fieldRect.y, fieldRect.x + fieldRect.w, fieldRect.y,
                   yellow, 2.0f);
    renderer_.line(fieldRect.x, fieldRect.y + fieldRect.h, fieldRect.x + fieldRect.w,
                   fieldRect.y + fieldRect.h, yellow, 2.0f);
    if (manualIp_.empty()) {
        renderer_.text(fieldRect.x + 16, fieldRect.y + 16, "192.168.1.20:55545", 3,
                       rgba(120, 145, 175, 180));
    } else {
        renderer_.text(fieldRect.x + 16, fieldRect.y + 16, manualIp_, 3,
                       rgba(255, 255, 255, 255));
    }
    if (field_ == Field::Manual && static_cast<int>(time_ * 2) % 2 == 0) {
        float caretX = fieldRect.x + 16 + renderer_.textWidth(manualIp_.empty()
                                                                  ? "192.168.1.20:55545"
                                                                  : manualIp_,
                                                              3) + 3;
        renderer_.rect(caretX, fieldRect.y + 15, 3, 26, yellow);
    }
    renderer_.text(380, 490, "TIP: PORT DEFAULTS TO 55545 WHEN OMITTED", 1,
                   rgba(150, 175, 205, 200));
    drawButton({420, 535, 280, 54}, "CONNECT", cyan, false, 2);
    drawButton({740, 535, 280, 54}, "BACK", rgba(255, 110, 140, 255), false, 2);
    renderer_.textCentered(Renderer::W / 2.0f, 700,
                           "TRY DISCOVERY FIRST - IT FINDS ROOMS ON YOUR WI-FI AUTOMATICALLY",
                           1, rgba(130, 160, 200, 200));
    renderer_.textCentered(Renderer::W / 2.0f, 860, "ENTER TO CONNECT   ESC BACK", 1,
                           rgba(130, 160, 200, 180));
}

void App::drawLobby() {
    SDL_Color cyan = rgba(90, 229, 255, 255);
    SDL_Color yellow = rgba(255, 213, 74, 255);
    SDL_Color magenta = rgba(255, 91, 192, 255);
    renderer_.text(90, 42, "LOBBY", 7, yellow, true, 3.0f);
    renderer_.text(90, 112, upper(lobby_.server.empty() ? "CONNECTING..." : lobby_.server),
                   2, rgba(210, 230, 255, 230));
    renderer_.text(1000, 50, isHost_ ? "YOU ARE THE HOST" : (spectator_ ? "SPECTATING" : "GUEST"),
                   2, isHost_ ? yellow : cyan);

    renderer_.panel(100, 180, 620, 380, cyan);
    renderer_.text(130, 205, "PLAYERS", 4, cyan, true, 2.0f);
    renderer_.text(620, 215, std::to_string(lobby_.players.size()) + "/" +
                   std::to_string(lobby_.maxPlayers), 2, rgba(190, 215, 240, 220));
    if (lobby_.players.empty()) {
        renderer_.textCentered(410, 340, "WAITING FOR THE SERVER...", 3, cyan, true, 1.0f);
    }
    for (size_t i = 0; i < lobby_.players.size() && i < 4; ++i) {
        const LobbyPlayerView& p = lobby_.players[i];
        float y = 270.0f + i * 68.0f;
        renderer_.rect(130, y, 560, 56, rgba(8, 16, 34, 190));
        SDL_Color color = playerColor(p.color);
        renderer_.drawPacman(162, y + 28, 14, static_cast<uint8_t>(Dir::Right),
                             color, time_ + i);
        renderer_.text(190, y + 10, upper(p.name), 3, color);
        std::string badge;
        if (p.host) badge = "HOST";
        else if (p.spectator) badge = "SPECTATOR";
        else if (p.ready) badge = "READY";
        else badge = "WAITING";
        SDL_Color badgeColor = p.host ? yellow
                               : p.spectator ? magenta
                               : p.ready ? rgba(100, 255, 160, 255)
                                         : rgba(150, 175, 205, 200);
        renderer_.text(590, y + 16, badge, 2, badgeColor);
    }
    if (lobby_.players.size() == 1) {
        renderer_.text(130, 500, "SHARE THE ADDRESS ON THE RIGHT WITH A FRIEND", 1,
                       rgba(150, 175, 205, 200));
    }

    renderer_.panel(760, 180, 580, 380, magenta);
    renderer_.text(790, 205, "GAME MODE", 4, magenta, true, 2.0f);
    Rect modeButton{790, 260, 520, 60};
    renderer_.rect(modeButton.x, modeButton.y, modeButton.w, modeButton.h,
                   rgba(8, 16, 34, 220));
    renderer_.line(modeButton.x, modeButton.y, modeButton.x + modeButton.w,
                   modeButton.y, magenta, 2.0f);
    renderer_.line(modeButton.x, modeButton.y + modeButton.h,
                   modeButton.x + modeButton.w, modeButton.y + modeButton.h,
                   magenta, 2.0f);
    renderer_.text(modeButton.x + 18, modeButton.y + 16,
                   modeName(lobby_.mode), 3, magenta);
    renderer_.text(modeButton.x + 300, modeButton.y + 20,
                   isHost_ ? "M TO CHANGE" : "HOST CHOOSES", 1,
                   rgba(180, 200, 225, 200));
    std::string modeHint;
    if (lobby_.mode == Mode::Coop)
        modeHint = "SHARED LIVES. SHARED PELLETS. WORK TOGETHER.";
    else if (lobby_.mode == Mode::Competitive)
        modeHint = "PRIVATE LIVES. RACE FOR PELLETS. LAST PAC STANDING.";
    else
        modeHint = "1 PAC-MAN VS UP TO 3 GHOSTS. HUNT OR CLEAR THE MAZE.";
    renderer_.text(790, 340, modeHint, 1, rgba(215, 230, 250, 220));
    if (lobby_.mode == Mode::GhostTag && lobby_.players.size() < 2) {
        renderer_.text(790, 362, "NEEDS AT LEAST 2 PLAYERS", 1,
                       rgba(255, 170, 90, 230));
    }
    renderer_.text(790, 380, "ROOM ADDRESS", 2, cyan);
    renderer_.text(790, 410,
                   lobby_.address.empty() ? serverAddress_ : lobby_.address,
                   3, yellow, true, 2.0f);
    renderer_.text(790, 458, "FRIEND: JOIN GAME > AUTO-DISCOVER", 1,
                   rgba(180, 200, 225, 210));
    renderer_.text(790, 480, "OR JOIN GAME > ENTER IP", 1, rgba(180, 200, 225, 210));

    renderer_.panel(100, 580, 1240, 214, cyan);
    renderer_.text(130, 598, "CHAT", 3, cyan, true, 1.0f);
    drawChatHistory(130, 630, 1180, 3, 2);
    if (chatActive_) drawChatInput(130, 744, 1180);

    if (isHost_) {
        drawButton({100, 812, 300, 54}, waitingStart_ ? "STARTING..." : "START ROUND",
                   yellow, false, 2);
    } else {
        bool ready = false;
        for (const LobbyPlayerView& p : lobby_.players)
            if (p.id == client_.getModel().myId) ready = p.ready;
        drawButton({320, 812, 280, 54}, ready ? "READY!" : "READY", cyan, ready, 2);
        renderer_.text(100, 830, "WAITING FOR HOST...", 1, rgba(150, 175, 205, 210));
    }
    drawButton({1040, 812, 300, 54}, "LEAVE", rgba(255, 110, 140, 255), false, 2);
    renderer_.textCentered(720, 878,
                           isHost_ ? "T CHAT   M MODE   ENTER START   ESC LEAVE"
                                   : "T CHAT   R READY   ESC LEAVE",
                           1, rgba(130, 160, 200, 180));
}

void App::drawChatInput(float x, float y, float width) {
    renderer_.rect(x, y, width, 44, rgba(8, 14, 30, 235));
    renderer_.line(x, y, x + width, y, rgba(90, 229, 255, 255), 2.0f);
    renderer_.line(x, y + 44, x + width, y + 44, rgba(90, 229, 255, 255), 2.0f);
    renderer_.text(x + 14, y + 14, ">", 2, rgba(255, 213, 74, 255));
    renderer_.text(x + 42, y + 14, chatInput_, 2, rgba(255, 255, 255, 255));
    if (static_cast<int>(time_ * 2) % 2 == 0) {
        float caret = x + 42 + renderer_.textWidth(chatInput_, 2) + 3;
        renderer_.rect(caret, y + 12, 3, 20, rgba(255, 213, 74, 255));
    }
    renderer_.text(x + width - 190, y + 16, "ENTER SEND / ESC", 1,
                   rgba(150, 175, 205, 200));
}

void App::drawChatHistory(float x, float y, float width, int maxLines, int scale) {
    std::vector<ChatLine> lines;
    for (auto it = chatLog_.rbegin(); it != chatLog_.rend() && static_cast<int>(lines.size()) < maxLines + 4; ++it) {
        bool system = upper(it->from) == "SYSTEM";
        SDL_Color color = system ? rgba(110, 225, 255, 220) : playerColor(it->color);
        std::string prefix = system ? "* " : upper(it->from) + ": ";
        for (const std::string& part : renderer_.wrapText(prefix + it->text, scale, width)) {
            lines.push_back(ChatLine{part, color, system});
        }
        if (static_cast<int>(lines.size()) >= maxLines + 4) break;
    }
    std::reverse(lines.begin(), lines.end());
    int start = std::max(0, static_cast<int>(lines.size()) - maxLines);
    float lineHeight = 18.0f * scale;
    for (int i = start; i < static_cast<int>(lines.size()); ++i) {
        renderer_.text(x, y + (i - start) * lineHeight, lines[i].text, scale,
                       lines[i].color, lines[i].system, 1.0f);
    }
}

void App::drawHeader() {
    renderer_.text(90, 24, "PAC-MAN", 4, rgba(255, 213, 74, 255), true, 2.0f);
    renderer_.text(92, 68, "NEON NETWORK", 1, rgba(90, 229, 255, 220));
    renderer_.text(1010, 30, modeName(state_.mode), 2, rgba(90, 229, 255, 255));
    renderer_.text(1010, 64, "LEVEL " + std::to_string(state_.level), 2,
                   rgba(255, 213, 74, 255));
    renderer_.text(1210, 30, spectator_ ? "SPECTATOR" : "LAN", 2,
                   spectator_ ? rgba(255, 91, 192, 255) : rgba(100, 255, 160, 255));
}

void App::drawLives(float x, float y, int lives, SDL_Color color) {
    int shown = std::clamp(lives, 0, 6);
    for (int i = 0; i < shown; ++i) {
        renderer_.drawPacman(x + i * 20, y, 7, static_cast<uint8_t>(Dir::Right),
                             color, time_);
    }
    if (lives > 6) renderer_.text(x + 6 * 20, y - 7, "X" + std::to_string(lives), 1, color);
}

void App::drawParticles() {
    for (const Particle& p : particles_) {
        float alpha = std::clamp(p.life / p.maxLife, 0.0f, 1.0f);
        SDL_Color color = p.color;
        color.a = static_cast<Uint8>(alpha * 235.0f);
        renderer_.circle(p.x, p.y, p.size * alpha + 0.5f, color);
    }
}

void App::drawPopups() {
    for (const Popup& p : popups_) {
        float alpha = std::clamp(p.life / 0.9f, 0.0f, 1.0f);
        SDL_Color color = p.color;
        color.a = static_cast<Uint8>(alpha * 255.0f);
        renderer_.textCentered(p.x, p.y - (1.0f - alpha) * 34.0f, p.text, 2,
                               color, true, 1.0f);
    }
}

void App::drawPlaying() {
    SDL_Color cyan = rgba(90, 229, 255, 255);
    SDL_Color yellow = rgba(255, 213, 74, 255);
    SDL_Color magenta = rgba(255, 91, 192, 255);
    float shakeX = 0.0f;
    float shakeY = 0.0f;
    if (shake_ > 0.1f) {
        shakeX = std::sin(time_ * 90.0f) * shake_;
        shakeY = std::cos(time_ * 77.0f) * shake_ * 0.6f;
    }
    drawHeader();
    renderer_.panel(70, 88, 660, 720, cyan);
    renderer_.panel(760, 88, 610, 720, magenta);

    float mx = kMazeX + shakeX;
    float my = kMazeY + shakeY;
    renderer_.drawMaze(mx, my);
    if (hasState_) renderer_.drawPellets(state_, mx, my, kTile, time_);

    for (const GhostView& ghost : state_.ghosts) {
        float px = mx + (ghost.x + 0.5f) * kTile;
        float py = my + (ghost.y + 0.5f) * kTile;
        bool flash = ghost.frightened && state_.frightCs < 200 &&
                     static_cast<int>(time_ * 8) % 2 == 0;
        SDL_Color ghostBody = ghost.human ? playerColor(ghost.color)
                                          : ghostColor(ghost.index);
        renderer_.drawGhost(px, py, kTile * 0.43f, ghost.index,
                            ghost.dir, ghost.frightened, ghost.state, time_, flash,
                            1.0f, ghostBody);
        if (ghost.human) {
            std::string label = upper(ghost.name);
            if (ghost.playerId == myId_) label = "YOU";
            renderer_.textCentered(px, py - kTile * 0.8f, label, 1,
                                   playerColor(ghost.color), true, 1.0f);
        }
    }
    for (const PlayerView& player : state_.players) {
        if (player.ghost) continue;
        float px = mx + (player.x + 0.5f) * kTile;
        float py = my + (player.y + 0.5f) * kTile;
        float alpha = 1.0f;
        if (player.invuln && static_cast<int>(time_ * 12) % 2 == 0) alpha = 0.35f;
        if (!player.alive) alpha = 0.18f;
        renderer_.drawPacman(px, py, kTile * 0.42f, player.dir,
                             playerColor(player.color), time_, alpha);
    }
    drawParticles();
    drawPopups();

    // Scoreboard.
    renderer_.text(790, 112, "SCOREBOARD", 3, cyan, true, 1.5f);
    const bool denseRows = state_.players.size() >= 4;
    const float rowHeight = denseRows ? 64.0f : 74.0f;
    const float rowStep = denseRows ? 76.0f : 88.0f;
    for (size_t i = 0; i < state_.players.size() && i < 4; ++i) {
        const PlayerView& p = state_.players[i];
        float y = 166.0f + i * rowStep;
        SDL_Color color = playerColor(p.color);
        renderer_.rect(786, y, 558, rowHeight, rgba(8, 16, 34, 190));
        const float iconY = y + rowHeight * 0.5f;
        if (p.ghost) {
            renderer_.drawGhost(816, iconY, 14, 0, static_cast<uint8_t>(Dir::Right),
                                false, GHOST_ACTIVE, time_ + i, false, 1.0f, color);
        } else {
            renderer_.drawPacman(816, iconY, 14, static_cast<uint8_t>(Dir::Right),
                                 color, time_ + i);
        }
        renderer_.text(842, y + 9, upper(p.name), 2, color);
        renderer_.text(1120, y + 9, std::to_string(p.score), 3,
                       rgba(255, 255, 255, 240));
        if (state_.mode == Mode::Competitive) {
            renderer_.text(842, y + 39, "LIVES", 1, rgba(150, 175, 205, 200));
            drawLives(900, y + 45, p.lives, color);
        } else if (state_.mode == Mode::GhostTag) {
            renderer_.text(842, y + 39, p.ghost ? "GHOST" : "PAC-MAN", 1,
                           p.ghost ? rgba(255, 150, 200, 220)
                                   : rgba(255, 220, 120, 230));
        }
        if (!p.alive) renderer_.text(1120, y + 44, "OUT", 1, rgba(255, 100, 130, 220));
    }

    float infoY = 166.0f + std::min<int>(4, static_cast<int>(state_.players.size())) *
                                 rowStep + 6.0f;
    if ((state_.mode == Mode::Coop || state_.mode == Mode::GhostTag) &&
        infoY < 500.0f) {
        renderer_.text(790, infoY, state_.mode == Mode::GhostTag ? "PAC-MAN LIVES"
                                                                : "SHARED LIVES",
                       1, rgba(150, 175, 205, 200));
        drawLives(955, infoY + 7, state_.sharedLives, yellow);
        infoY += 34.0f;
    }
    if (infoY < 492.0f) {
        renderer_.text(790, infoY, "GHOST CHAIN", 1, rgba(150, 175, 205, 200));
        const int points[4] = {200, 400, 800, 1600};
        for (int i = 0; i < 4; ++i) {
            float gx = 815.0f + i * 132.0f;
            float gy = infoY + 34.0f;
            renderer_.drawGhost(gx, gy, 10, i, static_cast<uint8_t>(Dir::Right),
                                true, GHOST_ACTIVE, time_ + i * 0.2f,
                                static_cast<int>(time_ * 8) % 2 == 0);
            renderer_.textCentered(gx, gy + 18.0f, std::to_string(points[i]), 1,
                                   rgba(190, 215, 240, 210));
        }
    }

    renderer_.text(790, 522, "MODE", 1, rgba(150, 175, 205, 200));
    renderer_.text(860, 516, modeName(state_.mode), 2, cyan);
    renderer_.text(790, 552, "LEVEL", 1, rgba(150, 175, 205, 200));
    renderer_.text(860, 546, std::to_string(state_.level), 2, yellow);
    renderer_.text(790, 582, "POWER", 1, rgba(150, 175, 205, 200));
    float power = std::clamp(state_.frightCs / 700.0f, 0.0f, 1.0f);
    renderer_.rect(860, 586, 450, 12, rgba(20, 30, 60, 220));
    if (power > 0.0f) renderer_.rect(860, 586, 450 * power, 12, magenta);

    renderer_.text(790, 622, "ROOM", 1, rgba(150, 175, 205, 200));
    renderer_.text(850, 618, upper(lobby_.server.empty() ? "LOCAL ARCADE" : lobby_.server),
                   2, rgba(220, 235, 255, 230));
    renderer_.text(790, 650, "ADDRESS", 1, rgba(150, 175, 205, 200));
    renderer_.text(870, 646, lobby_.address.empty() ? "LAN" : lobby_.address, 1,
                   rgba(150, 220, 255, 220));

    renderer_.text(790, 684, "CHAT", 1, cyan);
    drawChatHistory(790, 702, 550, 2, 1);
    if (chatActive_) {
        drawChatInput(790, 742, 550);
    } else {
        renderer_.text(790, 752, "T TO CHAT", 1, rgba(130, 160, 200, 200));
    }

    renderer_.textCentered(720, 838,
                           "ARROWS / WASD MOVE    T CHAT    ESC MENU    F11 FULLSCREEN",
                           1, rgba(130, 160, 200, 200));
    if (spectator_) {
        renderer_.text(90, 830, "SPECTATING - THE ROUND IS LIVE", 1, magenta);
    }

    if (bannerTimer_ > 0.0f) {
        float alpha = std::clamp(bannerTimer_, 0.0f, 1.0f);
        renderer_.textCentered(720, 370, banner_, 6,
                               rgba(255, 213, 74, static_cast<int>(alpha * 255)), true, 3.0f);
    }
    if (paused_) drawPauseOverlay();
}

void App::drawPauseOverlay() {
    renderer_.rect(0, 0, Renderer::W, Renderer::H, rgba(2, 4, 12, 190));
    renderer_.panel(420, 270, 600, 340, rgba(90, 229, 255, 255));
    renderer_.textCentered(720, 305, "PAUSED", 8, rgba(255, 213, 74, 255), true, 4.0f);
    renderer_.textCentered(720, 420, "THE NETWORK ROUND KEEPS RUNNING", 2,
                           rgba(190, 215, 240, 230));
    renderer_.textCentered(720, 456, "ESC RESUME    Q QUIT TO MENU", 2,
                           rgba(90, 229, 255, 230));
    drawButton({530, 515, 380, 54}, "RESUME", rgba(90, 229, 255, 255), false, 2);
}

void App::drawResults() {
    SDL_Color yellow = rgba(255, 213, 74, 255);
    SDL_Color cyan = rgba(90, 229, 255, 255);
    renderer_.textCentered(Renderer::W / 2.0f, 62, "ROUND OVER", 12,
                           rgba(255, 91, 192, 255), true, 5.0f);
    renderer_.panel(300, 180, 840, 590, cyan);
    std::string winner = end_.winner.empty() ? "THE GHOSTS WIN" : upper(end_.winner) + " WINS";
    renderer_.textCentered(720, 215, winner, 5, yellow, true, 3.0f);
    renderer_.textCentered(720, 282,
                           std::string(modeName(end_.mode)) + " RUN",
                           2, rgba(180, 210, 240, 220));
    for (size_t i = 0; i < end_.results.size() && i < 4; ++i) {
        const EndResult& result = end_.results[i];
        float y = 340.0f + i * 70.0f;
        SDL_Color color = playerColor(result.color);
        renderer_.rect(350, y, 740, 56, rgba(8, 16, 34, 200));
        if (result.ghost) {
            renderer_.drawGhost(382, y + 28, 14, 0, static_cast<uint8_t>(Dir::Right),
                                false, GHOST_ACTIVE, time_ + i, false, 1.0f, color);
        } else {
            renderer_.drawPacman(382, y + 28, 14, static_cast<uint8_t>(Dir::Right),
                                 color, time_ + i);
        }
        renderer_.text(414, y + 12, upper(result.name), 3, color);
        renderer_.text(940, y + 12, std::to_string(result.score), 3,
                       rgba(255, 255, 255, 240));
    }
    if (isHost_) {
        drawButton({430, 700, 260, 54}, waitingStart_ ? "STARTING..." : "PLAY AGAIN",
                   yellow, false, 2);
    } else {
        renderer_.textCentered(720, 716, "WAITING FOR THE HOST TO START AGAIN", 2,
                               rgba(180, 210, 240, 220));
    }
    drawButton({750, 700, 260, 54}, "LEAVE", rgba(255, 110, 140, 255), false, 2);
    renderer_.textCentered(720, 840, "ESC LEAVE", 1, rgba(130, 160, 200, 200));
}

void App::drawError() {
    renderer_.textCentered(Renderer::W / 2.0f, 90, "CONNECTION LOST", 11,
                           rgba(255, 91, 120, 255), true, 4.0f);
    renderer_.panel(360, 240, 720, 350, rgba(255, 91, 120, 255));
    renderer_.textCentered(720, 285, errorMessage_.empty() ? "THE SERVER WENT AWAY"
                                                          : upper(errorMessage_),
                           3, rgba(255, 225, 235, 240));
    renderer_.textCentered(720, 370, "MAKE SURE THE HOST IS STILL IN THE LOBBY", 2,
                           rgba(190, 210, 235, 220));
    renderer_.textCentered(720, 404, "THEN TRY AGAIN", 2, rgba(190, 210, 235, 220));
    drawButton({570, 520, 300, 54}, "BACK TO MENU", rgba(90, 229, 255, 255), false, 2);
    renderer_.textCentered(720, 700, "ENTER / ESC BACK", 1, rgba(130, 160, 200, 200));
}

void App::render() {
    renderer_.beginFrame();
    switch (phase_) {
        case Phase::Menu: drawMenu(); break;
        case Phase::Join: drawJoin(); break;
        case Phase::Manual: drawManual(); break;
        case Phase::Lobby: drawLobby(); break;
        case Phase::Playing: drawPlaying(); break;
        case Phase::Results: drawResults(); break;
        case Phase::Error: drawError(); break;
    }
    if (flash_ > 0.0f) {
        renderer_.rect(0, 0, Renderer::W, Renderer::H,
                       rgba(255, 245, 220, static_cast<int>(flash_ * 90.0f)));
    }
    renderer_.drawScanlines();
    renderer_.endFrame();
}

void App::saveScreenshot(const std::string& path) {
    int outW = 0, outH = 0;
    SDL_GetRendererOutputSize(sdlRenderer_, &outW, &outH);
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(
        0, outW, outH, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) return;
    if (SDL_RenderReadPixels(sdlRenderer_, nullptr, SDL_PIXELFORMAT_ARGB8888,
                             surface->pixels, surface->pitch) == 0) {
        SDL_SaveBMP(surface, path.c_str());
    }
    SDL_FreeSurface(surface);
}

int App::run() {
    if (!init()) return 1;
    loop();
    shutdown();
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--server") == 0)
        return runDedicatedServer(argc, argv);
    if (argc > 1 && (std::strcmp(argv[1], "--help") == 0 ||
                     std::strcmp(argv[1], "-h") == 0)) {
        printUsage(argv[0]);
        return 0;
    }
    if (argc > 1) {
        std::fprintf(stderr, "Unknown option: %s\n", argv[1]);
        printUsage(argv[0]);
        return 2;
    }
    App app;
    return app.run();
}
