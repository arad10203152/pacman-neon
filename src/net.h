#pragma once

#include "common.h"
#include "game.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ServerInfo {
    std::string name;
    std::string host;
    int port = kDefaultPort;
    int players = 0;
    int maxPlayers = kMaxPlayers;
    Mode mode = Mode::Coop;
    bool playing = false;
};

std::vector<ServerInfo> discoverServers(float timeoutSeconds = 1.2f);
std::string localAddress();

class NetClient {
public:
    struct Model {
        bool welcomed = false;
        bool disconnected = false;
        int myId = -1;
        int myColor = 0;
        bool isHost = false;
        bool spectator = false;
        std::string serverName;
        LobbyView lobby;
        bool hasLobby = false;
        StartInfo start;
        bool hasStart = false;
        uint32_t startSerial = 0;
        StateView state;
        bool hasState = false;
        EndView end;
        bool hasEnd = false;
        std::string error;
    };

    NetClient() = default;
    ~NetClient();
    NetClient(const NetClient&) = delete;
    NetClient& operator=(const NetClient&) = delete;

    bool connectTo(const std::string& host, int port, const std::string& name,
                   bool spectate, std::string* error);
    void close();

    void sendInput(Dir dir);
    void sendChat(const std::string& text);
    void sendConfig(Mode mode);
    void sendReady(bool ready);
    void sendStart();

    bool connected() const { return connected_.load(); }
    Model getModel() const;
    std::vector<ChatView> takeChats();
    std::vector<NetEvent> takeEvents();
    void clearEnd();

private:
    int fd_ = -1;
    std::atomic<bool> connected_{false};
    std::atomic<bool> running_{false};
    std::thread reader_;
    mutable std::mutex modelMutex_;
    Model model_;
    std::deque<ChatView> chats_;
    std::deque<NetEvent> events_;
    std::mutex sendMutex_;

    void sendPacket(const std::vector<uint8_t>& packet);
    void readerLoop();
    void handlePacket(const std::vector<uint8_t>& packet);
    void markDisconnected(const std::string& reason);
};

class GameServer {
public:
    GameServer() = default;
    ~GameServer();
    GameServer(const GameServer&) = delete;
    GameServer& operator=(const GameServer&) = delete;

    bool start(int port, int maxPlayers, const std::string& name, std::string* error);
    void stop();
    int port() const { return port_; }
    std::string address() const;

private:
    struct Client {
        int fd = -1;
        int id = 0;
        std::string name;
        int color = 0;
        bool host = false;
        bool ready = false;
        bool spectator = false;
        bool joined = false;
        std::vector<uint8_t> in;
        std::vector<uint8_t> out;
        size_t outOffset = 0;
        std::chrono::steady_clock::time_point lastSeen;
    };

    std::thread thread_;
    std::atomic<bool> running_{false};
    int listenFd_ = -1;
    int discoveryFd_ = -1;
    int port_ = kDefaultPort;
    int maxPlayers_ = kMaxPlayers;
    std::string serverName_;
    std::vector<std::unique_ptr<Client>> clients_;
    std::unique_ptr<Game> game_;
    Mode mode_ = Mode::Coop;
    uint32_t nextId_ = 1;
    uint32_t tickCount_ = 0;
    StateView lastState_;
    bool hasLastState_ = false;
    std::chrono::steady_clock::time_point lastPing_;

    void run();
    void acceptClients();
    void readClient(Client& client);
    void processMessage(Client& client, const std::vector<uint8_t>& packet);
    void flushClient(Client& client);
    void flushAll();
    void dropClient(Client& client);
    void broadcast(const std::vector<uint8_t>& packet, bool joinedOnly = true);
    void sendTo(Client& client, const std::vector<uint8_t>& packet);
    void broadcastLobby();
    void broadcastSystem(const std::string& text);
    void broadcastChat(const std::string& from, const std::string& text, int color);
    void startGame(Client& host);
    void sendStart(Client& client);
    void sendState(const StateView& state);
    void sendEnd();
    void handleDiscovery();
    void reassignHost();
    void promoteSpectators();
    int activePlayerCount() const;
    int nextColor() const;
    Client* clientById(int id);
};

std::string sanitizeText(const std::string& input, size_t maxLength);
