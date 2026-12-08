#include "net.h"

#include "game.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <net/if.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <sstream>

namespace {
constexpr size_t kMaxPacket = 1 << 20;
constexpr size_t kMaxBuffer = 4 << 20;

void appendU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
}
void appendU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xff));
}

class Writer {
public:
    explicit Writer(uint8_t type) { u8(type); }
    void u8(uint8_t v) { b_.push_back(v); }
    void u16(uint16_t v) { appendU16(b_, v); }
    void u32(uint32_t v) { appendU32(b_, v); }
    void f32(float v) {
        uint32_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        u32(raw);
    }
    void str(const std::string& s) {
        size_t n = std::min<size_t>(s.size(), 255);
        u8(static_cast<uint8_t>(n));
        b_.insert(b_.end(), s.begin(), s.begin() + n);
    }
    std::vector<uint8_t> framed() const {
        std::vector<uint8_t> out;
        appendU32(out, static_cast<uint32_t>(b_.size()));
        out.insert(out.end(), b_.begin(), b_.end());
        return out;
    }

private:
    std::vector<uint8_t> b_;
};

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& data) : data_(data) {}
    bool good() const { return good_; }
    uint8_t u8() {
        if (!need(1)) return 0;
        return data_[pos_++];
    }
    uint16_t u16() {
        if (!need(2)) return 0;
        uint16_t v = static_cast<uint16_t>(data_[pos_]) |
                     (static_cast<uint16_t>(data_[pos_ + 1]) << 8);
        pos_ += 2;
        return v;
    }
    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = static_cast<uint32_t>(data_[pos_]) |
                     (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
                     (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
                     (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
        pos_ += 4;
        return v;
    }
    float f32() {
        uint32_t raw = u32();
        float v = 0.0f;
        std::memcpy(&v, &raw, sizeof(v));
        return v;
    }
    std::string str() {
        uint8_t n = u8();
        if (!need(n)) return {};
        std::string s(reinterpret_cast<const char*>(data_.data() + pos_), n);
        pos_ += n;
        return s;
    }
    const uint8_t* bytes(size_t n) {
        if (!need(n)) return nullptr;
        const uint8_t* p = data_.data() + pos_;
        pos_ += n;
        return p;
    }

private:
    bool need(size_t n) {
        if (!good_ || pos_ + n > data_.size()) {
            good_ = false;
            return false;
        }
        return true;
    }
    const std::vector<uint8_t>& data_;
    size_t pos_ = 0;
    bool good_ = true;
};

void setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
void setSocketOptions(int fd) {
#ifdef SO_NOSIGPIPE
    int noSigPipe = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe));
#endif
    int noDelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));
}

std::vector<uint8_t> makeStatePacket(const StateView& state) {
    Writer w(MSG_STATE);
    w.u32(state.tick);
    w.u8(static_cast<uint8_t>(state.mode));
    w.u8(state.level);
    w.u8(static_cast<uint8_t>(state.status));
    w.u8(state.sharedLives);
    w.u16(state.frightCs);
    w.u16(static_cast<uint16_t>(state.width));
    w.u16(static_cast<uint16_t>(state.height));
    w.u8(static_cast<uint8_t>(state.players.size()));
    for (const PlayerView& p : state.players) {
        w.u8(static_cast<uint8_t>(p.id));
        w.u8(static_cast<uint8_t>(p.color));
        w.str(p.name);
        w.u16(p.score);
        w.u8(p.lives);
        w.u8(p.flags);
        w.u8(p.dir);
        w.f32(p.x);
        w.f32(p.y);
    }
    w.u8(static_cast<uint8_t>(state.ghosts.size()));
    for (const GhostView& g : state.ghosts) {
        w.u8(g.index);
        w.u8(g.state);
        w.u8(g.flags);
        w.u8(g.dir);
        w.u8(g.playerId < 0 ? 255 : static_cast<uint8_t>(g.playerId));
        w.u8(static_cast<uint8_t>(g.color));
        w.str(g.name);
        w.f32(g.x);
        w.f32(g.y);
    }
    int bits = std::max(0, state.width * state.height);
    int bytes = (bits + 7) / 8;
    w.u16(static_cast<uint16_t>(bytes));
    std::vector<uint8_t> packed(static_cast<size_t>(bytes), 0);
    for (int key : state.pellets) {
        if (key < 0 || key >= bits) continue;
        packed[key / 8] |= static_cast<uint8_t>(1u << (key % 8));
    }
    for (uint8_t byte : packed) w.u8(byte);
    w.u8(static_cast<uint8_t>(state.events.size()));
    for (const NetEvent& e : state.events) {
        w.u8(e.kind);
        w.u8(static_cast<uint8_t>(e.x));
        w.u8(static_cast<uint8_t>(e.y));
        w.u16(e.points);
        w.u8(e.player);
    }
    return w.framed();
}

bool parseState(Reader& r, StateView& state) {
    state.tick = r.u32();
    state.mode = static_cast<Mode>(r.u8());
    state.level = r.u8();
    state.status = static_cast<GameStatus>(r.u8());
    state.sharedLives = r.u8();
    state.frightCs = r.u16();
    state.width = r.u16();
    state.height = r.u16();
    int count = r.u8();
    state.players.clear();
    for (int i = 0; i < count && r.good(); ++i) {
        PlayerView p;
        p.id = r.u8();
        p.color = r.u8();
        p.name = r.str();
        p.score = r.u16();
        p.lives = r.u8();
        p.flags = r.u8();
        p.alive = (p.flags & 1) != 0;
        p.invuln = (p.flags & 2) != 0;
        p.ghost = (p.flags & 4) != 0;
        p.dir = r.u8();
        p.x = r.f32();
        p.y = r.f32();
        state.players.push_back(p);
    }
    count = r.u8();
    state.ghosts.clear();
    for (int i = 0; i < count && r.good(); ++i) {
        GhostView g;
        g.index = r.u8();
        g.state = r.u8();
        g.flags = r.u8();
        g.frightened = (g.flags & 1) != 0;
        g.human = (g.flags & 2) != 0;
        g.dir = r.u8();
        int pid = r.u8();
        g.playerId = pid == 255 ? -1 : pid;
        g.color = r.u8();
        g.name = r.str();
        g.x = r.f32();
        g.y = r.f32();
        state.ghosts.push_back(g);
    }
    int bytes = r.u16();
    const uint8_t* packed = r.bytes(static_cast<size_t>(bytes));
    state.pellets.clear();
    if (packed) {
        for (int i = 0; i < bytes * 8; ++i) {
            if (packed[i / 8] & (1u << (i % 8))) state.pellets.insert(i);
        }
    }
    count = r.u8();
    state.events.clear();
    for (int i = 0; i < count && r.good(); ++i) {
        NetEvent e;
        e.kind = r.u8();
        e.x = static_cast<int8_t>(r.u8());
        e.y = static_cast<int8_t>(r.u8());
        e.points = r.u16();
        e.player = r.u8();
        state.events.push_back(e);
    }
    return r.good();
}

std::vector<uint8_t> makeLobbyPacket(const LobbyView& lobby) {
    Writer w(MSG_LOBBY);
    w.str(lobby.server);
    w.str(lobby.address);
    w.u8(static_cast<uint8_t>(lobby.mode));
    w.u8(static_cast<uint8_t>(lobby.maxPlayers));
    w.u8(lobby.hostId < 0 ? 255 : static_cast<uint8_t>(lobby.hostId));
    w.u8(static_cast<uint8_t>(lobby.players.size()));
    for (const LobbyPlayerView& p : lobby.players) {
        w.u8(static_cast<uint8_t>(p.id));
        w.str(p.name);
        w.u8(static_cast<uint8_t>(p.color));
        uint8_t flags = (p.host ? 1 : 0) | (p.ready ? 2 : 0) | (p.spectator ? 4 : 0);
        w.u8(flags);
    }
    return w.framed();
}

bool parseLobby(Reader& r, LobbyView& lobby) {
    lobby.server = r.str();
    lobby.address = r.str();
    lobby.mode = static_cast<Mode>(r.u8());
    lobby.maxPlayers = r.u8();
    int host = r.u8();
    lobby.hostId = host == 255 ? -1 : host;
    int count = r.u8();
    lobby.players.clear();
    for (int i = 0; i < count && r.good(); ++i) {
        LobbyPlayerView p;
        p.id = r.u8();
        p.name = r.str();
        p.color = r.u8();
        uint8_t flags = r.u8();
        p.host = (flags & 1) != 0;
        p.ready = (flags & 2) != 0;
        p.spectator = (flags & 4) != 0;
        lobby.players.push_back(p);
    }
    return r.good();
}

std::vector<uint8_t> makeChatPacket(const std::string& from, const std::string& text, int color) {
    Writer w(MSG_CHAT);
    w.str(from);
    w.str(text);
    w.u8(static_cast<uint8_t>(color));
    return w.framed();
}

std::vector<uint8_t> makeStartPacket(const StartInfo& info) {
    Writer w(MSG_START);
    w.u8(static_cast<uint8_t>(info.mode));
    w.u8(info.level);
    w.u16(static_cast<uint16_t>(info.width));
    w.u16(static_cast<uint16_t>(info.height));
    w.u8(static_cast<uint8_t>(info.map.size()));
    for (const std::string& row : info.map) w.str(row);
    w.u8(static_cast<uint8_t>(info.roster.size()));
    for (const RosterEntry& p : info.roster) {
        w.u8(static_cast<uint8_t>(p.id));
        w.str(p.name);
        w.u8(static_cast<uint8_t>(p.color));
    }
    return w.framed();
}

bool parseStart(Reader& r, StartInfo& info) {
    info.mode = static_cast<Mode>(r.u8());
    info.level = r.u8();
    info.width = r.u16();
    info.height = r.u16();
    int rows = r.u8();
    info.map.clear();
    for (int i = 0; i < rows && r.good(); ++i) info.map.push_back(r.str());
    int count = r.u8();
    info.roster.clear();
    for (int i = 0; i < count && r.good(); ++i) {
        RosterEntry p;
        p.id = r.u8();
        p.name = r.str();
        p.color = r.u8();
        info.roster.push_back(p);
    }
    return r.good();
}

std::string trimText(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) --end;
    return s.substr(start, end - start);
}

bool sendAll(int fd, const uint8_t* data, size_t size) {
    size_t sent = 0;
    while (sent < size) {
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags |= MSG_NOSIGNAL;
#endif
        ssize_t n = send(fd, data + sent, size - sent, flags);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        return false;
    }
    return true;
}

std::vector<std::string> split(const std::string& s, char delimiter) {
    std::vector<std::string> parts;
    std::string current;
    for (char c : s) {
        if (c == delimiter) {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    parts.push_back(current);
    return parts;
}
}  // namespace

std::string sanitizeText(const std::string& input, size_t maxLength) {
    std::string clean;
    for (char c : input) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u >= 32 && u <= 126) clean.push_back(c);
        if (clean.size() >= maxLength) break;
    }
    return trimText(clean);
}

std::string localAddress() {
    struct ifaddrs* interfaces = nullptr;
    std::string fallback = "127.0.0.1";
    if (getifaddrs(&interfaces) != 0) return fallback;

    // Pick the interface a friend on the same Wi-Fi is most likely to reach.
    // en0 is the primary Wi-Fi/Ethernet interface on macOS; Linux typically
    // uses eth*/wlan*. Virtual machine, VPN and discovery-only interfaces are
    // deliberately ranked below physical LAN interfaces.
    std::string best;
    int bestScore = -1;
    for (struct ifaddrs* it = interfaces; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        if (!(it->ifa_flags & IFF_UP) || (it->ifa_flags & IFF_LOOPBACK)) continue;
        const char* name = it->ifa_name ? it->ifa_name : "";
        if (std::strncmp(name, "utun", 4) == 0 ||
            std::strncmp(name, "awdl", 4) == 0 ||
            std::strncmp(name, "llw", 3) == 0 ||
            std::strncmp(name, "lo", 2) == 0 ||
            std::strncmp(name, "gif", 3) == 0 ||
            std::strncmp(name, "stf", 3) == 0 ||
            std::strncmp(name, "tun", 3) == 0 ||
            std::strncmp(name, "tap", 3) == 0 ||
            std::strncmp(name, "bridge", 6) == 0 ||
            std::strncmp(name, "vmnet", 5) == 0 ||
            std::strncmp(name, "vmenet", 6) == 0 ||
            std::strncmp(name, "vboxnet", 7) == 0 ||
            std::strncmp(name, "docker", 6) == 0 ||
            std::strncmp(name, "ap", 2) == 0 ||
            std::strncmp(name, "pdp_ip", 6) == 0)
            continue;

        int score = 10;
        if (std::strcmp(name, "en0") == 0) score = 100;
        else if (std::strncmp(name, "en", 2) == 0) score = 90;
        else if (std::strncmp(name, "wlan", 4) == 0 ||
                 std::strncmp(name, "wlp", 3) == 0 ||
                 std::strncmp(name, "wl", 2) == 0 ||
                 std::strncmp(name, "wifi", 4) == 0) score = 80;
        else if (std::strncmp(name, "eth", 3) == 0) score = 75;

        char buffer[INET_ADDRSTRLEN] = {0};
        auto* addr = reinterpret_cast<struct sockaddr_in*>(it->ifa_addr);
        if (!inet_ntop(AF_INET, &addr->sin_addr, buffer, sizeof(buffer)))
            continue;
        if (std::strncmp(buffer, "169.254.", 8) == 0 ||
            std::strcmp(buffer, "0.0.0.0") == 0)
            continue;
        if (score > bestScore) {
            bestScore = score;
            best = buffer;
        }
    }
    freeifaddrs(interfaces);
    return best.empty() ? fallback : best;
}

std::vector<ServerInfo> discoverServers(float timeoutSeconds) {
    std::vector<ServerInfo> results;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return results;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    setNonBlocking(fd);
    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(kDiscoveryPort);
    inet_pton(AF_INET, "255.255.255.255", &dest.sin_addr);
    std::string magic = kDiscoveryMagic;
    sendto(fd, magic.data(), magic.size(), 0,
           reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
    dest.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(fd, magic.data(), magic.size(), 0,
           reinterpret_cast<sockaddr*>(&dest), sizeof(dest));

    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(static_cast<int>(timeoutSeconds * 1000));
    std::set<std::string> seen;
    while (std::chrono::steady_clock::now() < deadline) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(fd, &rf);
        timeval tv{0, 150000};
        int ready = select(fd + 1, &rf, nullptr, nullptr, &tv);
        if (ready <= 0) continue;
        char buffer[1024];
        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        ssize_t n = recvfrom(fd, buffer, sizeof(buffer) - 1, 0,
                             reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) continue;
        buffer[n] = '\0';
        std::string reply(buffer);
        if (reply.rfind(std::string(kDiscoveryReply) + "|", 0) != 0) continue;
        auto parts = split(reply, '|');
        if (parts.size() < 7) continue;
        ServerInfo info;
        info.name = parts[1];
        info.port = std::atoi(parts[2].c_str());
        info.players = std::atoi(parts[3].c_str());
        info.maxPlayers = std::atoi(parts[4].c_str());
        info.mode = static_cast<Mode>(std::atoi(parts[5].c_str()));
        info.playing = std::atoi(parts[6].c_str()) != 0;
        char host[INET_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET, &from.sin_addr, host, sizeof(host));
        info.host = host;
        std::string key = info.host + ":" + std::to_string(info.port);
        if (seen.insert(key).second) results.push_back(info);
    }
    close(fd);
    return results;
}

NetClient::~NetClient() { close(); }

bool NetClient::connectTo(const std::string& host, int port, const std::string& name,
                          bool spectate, std::string* error) {
    close();
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* result = nullptr;
    std::string portText = std::to_string(port);
    if (getaddrinfo(host.c_str(), portText.c_str(), &hints, &result) != 0 || !result) {
        if (error) *error = "CANNOT RESOLVE " + host;
        return false;
    }
    int fd = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(result);
        if (error) *error = "COULD NOT OPEN SOCKET";
        return false;
    }
    setSocketOptions(fd);
    setNonBlocking(fd);
    int rc = connect(fd, result->ai_addr, result->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) {
        freeaddrinfo(result);
        ::close(fd);
        if (error) *error = "CONNECTION FAILED";
        return false;
    }
    if (rc < 0) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(fd, &wf);
        timeval tv{3, 0};
        rc = select(fd + 1, nullptr, &wf, nullptr, &tv);
        int socketError = 0;
        socklen_t len = sizeof(socketError);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &socketError, &len);
        if (rc <= 0 || socketError != 0) {
            freeaddrinfo(result);
            ::close(fd);
            if (error) *error = "COULD NOT REACH SERVER";
            return false;
        }
    }
    freeaddrinfo(result);
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    fd_ = fd;
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        model_ = Model{};
        chats_.clear();
        events_.clear();
    }
    Writer hello(MSG_HELLO);
    hello.u8(kProtocolVersion);
    hello.str(sanitizeText(name, 14));
    hello.u8(spectate ? 1 : 0);
    auto packet = hello.framed();
    if (!sendAll(fd_, packet.data(), packet.size())) {
        ::close(fd_);
        fd_ = -1;
        if (error) *error = "HANDSHAKE FAILED";
        return false;
    }
    connected_ = true;
    running_ = true;
    reader_ = std::thread(&NetClient::readerLoop, this);
    return true;
}

void NetClient::close() {
    running_ = false;
    connected_ = false;
    if (fd_ >= 0) shutdown(fd_, SHUT_RDWR);
    if (reader_.joinable()) reader_.join();
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void NetClient::sendPacket(const std::vector<uint8_t>& packet) {
    std::lock_guard<std::mutex> lock(sendMutex_);
    if (fd_ < 0 || !sendAll(fd_, packet.data(), packet.size())) {
        if (fd_ >= 0) markDisconnected("CONNECTION LOST");
    }
}

void NetClient::sendInput(Dir dir) {
    Writer w(MSG_INPUT);
    w.u8(static_cast<uint8_t>(dir));
    sendPacket(w.framed());
}
void NetClient::sendChat(const std::string& text) {
    Writer w(MSG_CHAT);
    w.str(sanitizeText(text, 140));
    sendPacket(w.framed());
}
void NetClient::sendConfig(Mode mode) {
    Writer w(MSG_CONFIG);
    w.u8(static_cast<uint8_t>(mode));
    sendPacket(w.framed());
}
void NetClient::sendReady(bool ready) {
    Writer w(MSG_READY);
    w.u8(ready ? 1 : 0);
    sendPacket(w.framed());
}
void NetClient::sendStart() {
    Writer w(MSG_START_REQ);
    sendPacket(w.framed());
}

NetClient::Model NetClient::getModel() const {
    std::lock_guard<std::mutex> lock(modelMutex_);
    return model_;
}
std::vector<ChatView> NetClient::takeChats() {
    std::lock_guard<std::mutex> lock(modelMutex_);
    std::vector<ChatView> out(chats_.begin(), chats_.end());
    chats_.clear();
    return out;
}
std::vector<NetEvent> NetClient::takeEvents() {
    std::lock_guard<std::mutex> lock(modelMutex_);
    std::vector<NetEvent> out(events_.begin(), events_.end());
    events_.clear();
    return out;
}
void NetClient::clearEnd() {
    std::lock_guard<std::mutex> lock(modelMutex_);
    model_.hasEnd = false;
}

void NetClient::markDisconnected(const std::string& reason) {
    connected_ = false;
    running_ = false;
    std::lock_guard<std::mutex> lock(modelMutex_);
    if (!model_.disconnected) {
        model_.disconnected = true;
        model_.error = reason;
    }
}

void NetClient::readerLoop() {
    std::vector<uint8_t> buffer;
    while (running_) {
        uint8_t chunk[8192];
        ssize_t n = recv(fd_, chunk, sizeof(chunk), 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            markDisconnected("SERVER DISCONNECTED");
            break;
        }
        buffer.insert(buffer.end(), chunk, chunk + n);
        if (buffer.size() > kMaxBuffer) {
            markDisconnected("INVALID DATA FROM SERVER");
            break;
        }
        while (buffer.size() >= 4) {
            uint32_t length = static_cast<uint32_t>(buffer[0]) |
                              (static_cast<uint32_t>(buffer[1]) << 8) |
                              (static_cast<uint32_t>(buffer[2]) << 16) |
                              (static_cast<uint32_t>(buffer[3]) << 24);
            if (length == 0 || length > kMaxPacket) {
                markDisconnected("BAD PACKET FROM SERVER");
                return;
            }
            if (buffer.size() < 4 + length) break;
            std::vector<uint8_t> packet(buffer.begin() + 4, buffer.begin() + 4 + length);
            buffer.erase(buffer.begin(), buffer.begin() + 4 + length);
            handlePacket(packet);
        }
    }
}

void NetClient::handlePacket(const std::vector<uint8_t>& packet) {
    Reader r(packet);
    uint8_t type = r.u8();
    switch (type) {
        case MSG_WELCOME: {
            int id = r.u8();
            int color = r.u8();
            bool host = r.u8() != 0;
            bool spectator = r.u8() != 0;
            std::string server = r.str();
            std::lock_guard<std::mutex> lock(modelMutex_);
            model_.welcomed = true;
            model_.myId = id;
            model_.myColor = color;
            model_.isHost = host;
            model_.spectator = spectator;
            model_.serverName = server;
            break;
        }
        case MSG_LOBBY: {
            LobbyView lobby;
            if (!parseLobby(r, lobby)) return;
            std::lock_guard<std::mutex> lock(modelMutex_);
            model_.lobby = lobby;
            model_.hasLobby = true;
            for (const LobbyPlayerView& p : lobby.players) {
                if (p.id == model_.myId) {
                    model_.isHost = p.host;
                    model_.spectator = p.spectator;
                }
            }
            break;
        }
        case MSG_START: {
            StartInfo info;
            if (!parseStart(r, info)) return;
            std::lock_guard<std::mutex> lock(modelMutex_);
            model_.start = info;
            model_.hasStart = true;
            model_.hasState = false;
            model_.hasEnd = false;
            ++model_.startSerial;
            break;
        }
        case MSG_STATE: {
            StateView state;
            if (!parseState(r, state)) return;
            std::lock_guard<std::mutex> lock(modelMutex_);
            model_.state = state;
            model_.hasState = true;
            for (const NetEvent& e : state.events) {
                if (events_.size() < 256) events_.push_back(e);
            }
            break;
        }
        case MSG_CHAT: {
            ChatView chat;
            chat.from = r.str();
            chat.text = r.str();
            chat.color = r.u8();
            std::lock_guard<std::mutex> lock(modelMutex_);
            chats_.push_back(chat);
            while (chats_.size() > 100) chats_.pop_front();
            break;
        }
        case MSG_END: {
            EndView end;
            end.winner = r.str();
            end.mode = static_cast<Mode>(r.u8());
            int count = r.u8();
            for (int i = 0; i < count && r.good(); ++i) {
                EndResult result;
                result.id = r.u8();
                result.name = r.str();
                result.score = r.u16();
                result.color = r.u8();
                result.ghost = r.u8() != 0;
                end.results.push_back(result);
            }
            std::lock_guard<std::mutex> lock(modelMutex_);
            model_.end = end;
            model_.hasEnd = true;
            break;
        }
        case MSG_ERROR: {
            std::string message = r.str();
            std::lock_guard<std::mutex> lock(modelMutex_);
            model_.error = message;
            break;
        }
        case MSG_PING: {
            Writer pong(MSG_PONG);
            sendPacket(pong.framed());
            break;
        }
        case MSG_LEAVE:
            markDisconnected("REMOVED FROM GAME");
            break;
        default:
            break;
    }
}

GameServer::~GameServer() { stop(); }

bool GameServer::start(int port, int maxPlayers, const std::string& name,
                       std::string* error) {
    stop();
    maxPlayers_ = std::clamp(maxPlayers, 1, kMaxPlayers);
    serverName_ = sanitizeText(name, 20);
    if (serverName_.empty()) serverName_ = "GAME NIGHT";
    std::replace(serverName_.begin(), serverName_.end(), '|', ' ');
    mode_ = Mode::Coop;
    nextId_ = 1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        if (error) *error = "COULD NOT OPEN SERVER SOCKET";
        return false;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    setSocketOptions(fd);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    int actualPort = port;
    bool bound = false;
    for (int attempt = 0; attempt < 12; ++attempt) {
        addr.sin_port = htons(static_cast<uint16_t>(actualPort));
        if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
            bound = true;
            break;
        }
        if (errno != EADDRINUSE) break;
        ++actualPort;
    }
    if (!bound) {
        if (error) *error = "PORT IS BUSY";
        close(fd);
        return false;
    }
    sockaddr_in boundAddr{};
    socklen_t boundLen = sizeof(boundAddr);
    getsockname(fd, reinterpret_cast<sockaddr*>(&boundAddr), &boundLen);
    port_ = ntohs(boundAddr.sin_port);
    if (listen(fd, 16) != 0) {
        if (error) *error = "COULD NOT LISTEN ON PORT";
        close(fd);
        return false;
    }
    setNonBlocking(fd);
    listenFd_ = fd;

    discoveryFd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (discoveryFd_ >= 0) {
        setsockopt(discoveryFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        setsockopt(discoveryFd_, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
        sockaddr_in udpAddr{};
        udpAddr.sin_family = AF_INET;
        udpAddr.sin_addr.s_addr = htonl(INADDR_ANY);
        udpAddr.sin_port = htons(kDiscoveryPort);
        if (bind(discoveryFd_, reinterpret_cast<sockaddr*>(&udpAddr), sizeof(udpAddr)) != 0) {
            close(discoveryFd_);
            discoveryFd_ = -1;
        } else {
            setNonBlocking(discoveryFd_);
        }
    }
    running_ = true;
    lastPing_ = std::chrono::steady_clock::now();
    thread_ = std::thread(&GameServer::run, this);
    return true;
}

void GameServer::stop() {
    running_ = false;
    if (thread_.joinable()) thread_.join();
    if (listenFd_ >= 0) {
        close(listenFd_);
        listenFd_ = -1;
    }
    if (discoveryFd_ >= 0) {
        close(discoveryFd_);
        discoveryFd_ = -1;
    }
    for (auto& client : clients_) {
        if (client->fd >= 0) close(client->fd);
        client->fd = -1;
    }
    clients_.clear();
    game_.reset();
    hasLastState_ = false;
}

std::string GameServer::address() const {
    return localAddress() + ":" + std::to_string(port_);
}

int GameServer::activePlayerCount() const {
    int count = 0;
    for (const auto& client : clients_)
        if (client->joined && !client->spectator) ++count;
    return count;
}

int GameServer::nextColor() const {
    bool used[4] = {false, false, false, false};
    for (const auto& client : clients_)
        if (client->joined && !client->spectator && client->color >= 0 && client->color < 4)
            used[client->color] = true;
    for (int i = 0; i < 4; ++i)
        if (!used[i]) return i;
    return static_cast<int>(nextId_) % 4;
}

GameServer::Client* GameServer::clientById(int id) {
    for (auto& client : clients_)
        if (client->id == id) return client.get();
    return nullptr;
}

void GameServer::acceptClients() {
    while (true) {
        sockaddr_in addr{};
        socklen_t len = sizeof(addr);
        int fd = accept(listenFd_, reinterpret_cast<sockaddr*>(&addr), &len);
        if (fd < 0) break;
        setSocketOptions(fd);
        setNonBlocking(fd);
        auto client = std::make_unique<Client>();
        client->fd = fd;
        client->id = 0;
        client->lastSeen = std::chrono::steady_clock::now();
        clients_.push_back(std::move(client));
    }
}

void GameServer::readClient(Client& client) {
    if (client.fd < 0) return;
    uint8_t chunk[8192];
    while (true) {
        ssize_t n = recv(client.fd, chunk, sizeof(chunk), 0);
        if (n > 0) {
            client.in.insert(client.in.end(), chunk, chunk + n);
            client.lastSeen = std::chrono::steady_clock::now();
            if (client.in.size() > kMaxBuffer) {
                dropClient(client);
                return;
            }
            continue;
        }
        if (n == 0) {
            dropClient(client);
            return;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        dropClient(client);
        return;
    }
    while (client.fd >= 0 && client.in.size() >= 4) {
        uint32_t length = static_cast<uint32_t>(client.in[0]) |
                          (static_cast<uint32_t>(client.in[1]) << 8) |
                          (static_cast<uint32_t>(client.in[2]) << 16) |
                          (static_cast<uint32_t>(client.in[3]) << 24);
        if (length == 0 || length > kMaxPacket) {
            dropClient(client);
            return;
        }
        if (client.in.size() < 4 + length) break;
        std::vector<uint8_t> packet(client.in.begin() + 4,
                                    client.in.begin() + 4 + length);
        client.in.erase(client.in.begin(), client.in.begin() + 4 + length);
        processMessage(client, packet);
    }
}

void GameServer::sendTo(Client& client, const std::vector<uint8_t>& packet) {
    if (client.fd < 0) return;
    client.out.insert(client.out.end(), packet.begin(), packet.end());
    if (client.out.size() - client.outOffset > kMaxBuffer) dropClient(client);
}

void GameServer::flushClient(Client& client) {
    if (client.fd < 0) return;
    while (client.outOffset < client.out.size()) {
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags |= MSG_NOSIGNAL;
#endif
        ssize_t n = send(client.fd, client.out.data() + client.outOffset,
                         client.out.size() - client.outOffset, flags);
        if (n > 0) {
            client.outOffset += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        dropClient(client);
        return;
    }
    client.out.clear();
    client.outOffset = 0;
}

void GameServer::flushAll() {
    for (auto& client : clients_) flushClient(*client);
}

void GameServer::broadcast(const std::vector<uint8_t>& packet, bool joinedOnly) {
    for (auto& client : clients_) {
        if (joinedOnly && !client->joined) continue;
        sendTo(*client, packet);
    }
}

void GameServer::broadcastLobby() {
    LobbyView lobby;
    lobby.server = serverName_;
    lobby.address = address();
    lobby.mode = mode_;
    lobby.maxPlayers = maxPlayers_;
    int hostId = -1;
    for (auto& client : clients_) {
        if (!client->joined) continue;
        LobbyPlayerView player;
        player.id = client->id;
        player.name = client->name;
        player.color = client->color;
        player.host = client->host;
        player.ready = client->ready;
        player.spectator = client->spectator;
        if (client->host && !client->spectator) hostId = client->id;
        lobby.players.push_back(player);
    }
    lobby.hostId = hostId;
    broadcast(makeLobbyPacket(lobby));
}

void GameServer::broadcastSystem(const std::string& text) {
    broadcastChat("SYSTEM", text, static_cast<int>(nextId_) % 4);
}

void GameServer::broadcastChat(const std::string& from, const std::string& text, int color) {
    broadcast(makeChatPacket(from, text, color));
}

void GameServer::processMessage(Client& client, const std::vector<uint8_t>& packet) {
    Reader r(packet);
    uint8_t type = r.u8();
    if (!client.joined) {
        if (type != MSG_HELLO) {
            dropClient(client);
            return;
        }
        uint8_t version = r.u8();
        std::string name = sanitizeText(r.str(), 14);
        bool wantsSpectator = r.u8() != 0;
        if (version != kProtocolVersion) {
            Writer err(MSG_ERROR);
            err.str("VERSION MISMATCH");
            sendTo(client, err.framed());
            dropClient(client);
            return;
        }
        if (name.empty()) name = "PLAYER";
        client.name = name;
        client.id = static_cast<int>(nextId_++);
        client.spectator = wantsSpectator || game_ != nullptr ||
                           activePlayerCount() >= maxPlayers_;
        client.color = client.spectator ? 0 : nextColor();
        client.joined = true;
        client.lastSeen = std::chrono::steady_clock::now();
        client.ready = false;
        reassignHost();
        Writer welcome(MSG_WELCOME);
        welcome.u8(static_cast<uint8_t>(client.id));
        welcome.u8(static_cast<uint8_t>(client.color));
        welcome.u8(client.host ? 1 : 0);
        welcome.u8(client.spectator ? 1 : 0);
        welcome.str(serverName_);
        sendTo(client, welcome.framed());
        if (game_) {
            sendStart(client);
            if (hasLastState_) sendTo(client, makeStatePacket(lastState_));
        } else {
            broadcastLobby();
        }
        broadcastSystem(name + " JOINED");
        return;
    }

    switch (type) {
        case MSG_INPUT: {
            uint8_t dir = r.u8();
            if (game_ && !client.spectator)
                game_->setInput(client.id, dirFromByte(dir));
            break;
        }
        case MSG_CHAT: {
            std::string text = sanitizeText(r.str(), 140);
            if (!text.empty()) broadcastChat(client.name, text, client.color);
            break;
        }
        case MSG_CONFIG: {
            if (!client.host || game_) break;
            Mode mode = static_cast<Mode>(r.u8());
            if (mode == Mode::Coop || mode == Mode::Competitive ||
                mode == Mode::GhostTag) {
                mode_ = mode;
                broadcastLobby();
            }
            break;
        }
        case MSG_READY: {
            if (!game_ && !client.spectator) {
                client.ready = r.u8() != 0;
                broadcastLobby();
            }
            break;
        }
        case MSG_START_REQ: {
            if (client.host && !game_ && activePlayerCount() > 0) startGame(client);
            break;
        }
        case MSG_PONG:
            client.lastSeen = std::chrono::steady_clock::now();
            break;
        case MSG_LEAVE:
            dropClient(client);
            break;
        case MSG_PING: {
            Writer pong(MSG_PONG);
            sendTo(client, pong.framed());
            break;
        }
        default:
            break;
    }
}

void GameServer::dropClient(Client& client) {
    if (client.fd >= 0) {
        close(client.fd);
        client.fd = -1;
    }
    bool wasJoined = client.joined;
    int id = client.id;
    std::string name = client.name;
    client.joined = false;
    if (game_ && wasJoined) game_->removePlayer(id);
    if (wasJoined && !name.empty()) broadcastSystem(name + " LEFT");
    reassignHost();
}

void GameServer::reassignHost() {
    Client* current = nullptr;
    for (auto& client : clients_)
        if (client->fd >= 0 && client->joined && !client->spectator && client->host)
            current = client.get();
    if (current) return;
    for (auto& client : clients_) client->host = false;
    for (auto& client : clients_) {
        if (client->fd >= 0 && client->joined && !client->spectator) {
            client->host = true;
            return;
        }
    }
}

void GameServer::promoteSpectators() {
    if (game_) return;
    for (auto& client : clients_) {
        if (!client->joined || !client->spectator) continue;
        if (activePlayerCount() >= maxPlayers_) break;
        client->spectator = false;
        client->color = nextColor();
        client->ready = false;
    }
    reassignHost();
}

void GameServer::startGame(Client&) {
    std::vector<RosterEntry> roster;
    int index = 0;
    for (auto& client : clients_) {
        if (!client->joined || client->spectator) continue;
        RosterEntry entry;
        entry.id = client->id;
        entry.name = client->name;
        entry.color = client->color >= 0 ? client->color : index % 4;
        client->color = entry.color;
        client->ready = false;
        roster.push_back(entry);
        ++index;
    }
    if (roster.empty()) return;
    if (mode_ == Mode::GhostTag && roster.size() < 2) {
        broadcastChat("SYSTEM", "GHOST TAG NEEDS AT LEAST 2 PLAYERS", 0);
        return;
    }
    std::random_device device;
    uint32_t seed = static_cast<uint32_t>(device()) ^
                    static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    game_ = std::make_unique<Game>(classicMap(), mode_, roster, seed);
    tickCount_ = 0;
    hasLastState_ = false;
    for (auto& client : clients_)
        if (client->joined) sendStart(*client);
    broadcastChat("SYSTEM", "ROUND START", 0);
    StateView state = game_->snapshot();
    sendState(state);
}

void GameServer::sendStart(Client& client) {
    if (!game_) return;
    StartInfo info;
    info.mode = game_->mode();
    info.level = game_->level();
    info.width = game_->maze().width;
    info.height = game_->maze().height;
    info.map = game_->maze().rows;
    for (const Player& player : game_->players()) {
        RosterEntry entry;
        entry.id = player.id;
        entry.name = player.name;
        entry.color = player.color;
        info.roster.push_back(entry);
    }
    sendTo(client, makeStartPacket(info));
}

void GameServer::sendState(const StateView& state) {
    lastState_ = state;
    hasLastState_ = true;
    broadcast(makeStatePacket(state));
}

void GameServer::sendEnd() {
    if (!game_) return;
    EndView end;
    end.winner = game_->winner();
    end.mode = game_->mode();
    for (const Player& player : game_->players()) {
        EndResult result;
        result.id = player.id;
        result.name = player.name;
        result.score = player.score;
        result.color = player.color;
        result.ghost = player.isGhost;
        end.results.push_back(result);
    }
    Writer w(MSG_END);
    w.str(end.winner);
    w.u8(static_cast<uint8_t>(end.mode));
    w.u8(static_cast<uint8_t>(end.results.size()));
    for (const EndResult& result : end.results) {
        w.u8(static_cast<uint8_t>(result.id));
        w.str(result.name);
        w.u16(result.score);
        w.u8(static_cast<uint8_t>(result.color));
        w.u8(result.ghost ? 1 : 0);
    }
    broadcast(w.framed());
    broadcastSystem("ROUND OVER");
}

void GameServer::handleDiscovery() {
    if (discoveryFd_ < 0) return;
    while (true) {
        char buffer[1024];
        sockaddr_in from{};
        socklen_t len = sizeof(from);
        ssize_t n = recvfrom(discoveryFd_, buffer, sizeof(buffer) - 1, 0,
                             reinterpret_cast<sockaddr*>(&from), &len);
        if (n <= 0) break;
        buffer[n] = '\0';
        if (std::string(buffer) != kDiscoveryMagic) continue;
        std::string reply = std::string(kDiscoveryReply) + "|" + serverName_ + "|" +
                            std::to_string(port_) + "|" +
                            std::to_string(activePlayerCount()) + "|" +
                            std::to_string(maxPlayers_) + "|" +
                            std::to_string(static_cast<int>(mode_)) + "|" +
                            (game_ ? "1" : "0");
        sendto(discoveryFd_, reply.data(), reply.size(), 0,
               reinterpret_cast<sockaddr*>(&from), len);
    }
}

void GameServer::run() {
    auto last = std::chrono::steady_clock::now();
    float accumulator = 0.0f;
    lastPing_ = last;
    while (running_) {
        fd_set rf;
        fd_set wf;
        FD_ZERO(&rf);
        FD_ZERO(&wf);
        int maxFd = -1;
        if (listenFd_ >= 0) {
            FD_SET(listenFd_, &rf);
            maxFd = std::max(maxFd, listenFd_);
        }
        if (discoveryFd_ >= 0) {
            FD_SET(discoveryFd_, &rf);
            maxFd = std::max(maxFd, discoveryFd_);
        }
        for (auto& client : clients_) {
            if (client->fd < 0) continue;
            FD_SET(client->fd, &rf);
            maxFd = std::max(maxFd, client->fd);
            if (client->outOffset < client->out.size()) FD_SET(client->fd, &wf);
        }
        timeval tv{0, 1000};
        int ready = select(maxFd + 1, &rf, &wf, nullptr, &tv);
        if (!running_) break;
        if (ready > 0) {
            if (listenFd_ >= 0 && FD_ISSET(listenFd_, &rf)) acceptClients();
            if (discoveryFd_ >= 0 && FD_ISSET(discoveryFd_, &rf)) handleDiscovery();
            for (auto& client : clients_) {
                if (client->fd >= 0 && FD_ISSET(client->fd, &rf)) readClient(*client);
            }
        }

        bool removed = false;
        for (auto it = clients_.begin(); it != clients_.end();) {
            if ((*it)->fd < 0) {
                it = clients_.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        if (removed) {
            reassignHost();
            if (!game_) promoteSpectators();
            broadcastLobby();
        }

        auto now = std::chrono::steady_clock::now();
        float elapsed = std::chrono::duration<float>(now - last).count();
        last = now;
        elapsed = std::clamp(elapsed, 0.0f, 0.25f);
        accumulator += elapsed;
        bool ticked = false;
        int guard = 0;
        while (accumulator >= kTickSeconds && guard++ < 12) {
            accumulator -= kTickSeconds;
            if (game_) {
                game_->tick(kTickSeconds);
                ++tickCount_;
                ticked = true;
            }
        }
        if (game_ && ticked) {
            StateView state = game_->snapshot();
            if (state.status == GameStatus::Over) {
                sendState(state);
                sendEnd();
                game_.reset();
                hasLastState_ = false;
                promoteSpectators();
                broadcastLobby();
            } else {
                sendState(state);
            }
        }

        flushAll();

        if (now - lastPing_ > std::chrono::seconds(10)) {
            Writer ping(MSG_PING);
            auto packet = ping.framed();
            for (auto& client : clients_)
                if (client->joined) sendTo(*client, packet);
            lastPing_ = now;
        }
        for (auto& client : clients_) {
            if (client->joined &&
                now - client->lastSeen > std::chrono::seconds(35)) {
                dropClient(*client);
            }
        }
    }
}
