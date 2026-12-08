#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTau = kPi * 2.0f;

struct Glyph {
    char c;
    uint8_t rows[7];
};

const Glyph kGlyphs[] = {
    {'A', {0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
    {'B', {0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110}},
    {'C', {0b01111, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b01111}},
    {'D', {0b11110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b11110}},
    {'E', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111}},
    {'F', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000}},
    {'G', {0b01111, 0b10000, 0b10000, 0b10111, 0b10001, 0b10001, 0b01111}},
    {'H', {0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
    {'I', {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b11111}},
    {'J', {0b00111, 0b00010, 0b00010, 0b00010, 0b10010, 0b10010, 0b01100}},
    {'K', {0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001}},
    {'L', {0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111}},
    {'M', {0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001}},
    {'N', {0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001}},
    {'O', {0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
    {'P', {0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000}},
    {'Q', {0b01110, 0b10001, 0b10001, 0b10001, 0b10101, 0b10010, 0b01101}},
    {'R', {0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001}},
    {'S', {0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110}},
    {'T', {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100}},
    {'U', {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
    {'V', {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100}},
    {'W', {0b10001, 0b10001, 0b10001, 0b10101, 0b10101, 0b10101, 0b01010}},
    {'X', {0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001}},
    {'Y', {0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100}},
    {'Z', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111}},
    {'0', {0b01110, 0b10011, 0b10101, 0b10101, 0b10101, 0b11001, 0b01110}},
    {'1', {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}},
    {'2', {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111}},
    {'3', {0b11111, 0b00010, 0b00100, 0b00010, 0b00001, 0b10001, 0b01110}},
    {'4', {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010}},
    {'5', {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110}},
    {'6', {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110}},
    {'7', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000}},
    {'8', {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110}},
    {'9', {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100}},
    {' ', {0, 0, 0, 0, 0, 0, 0}},
    {'.', {0, 0, 0, 0, 0, 0b00100, 0b00100}},
    {',', {0, 0, 0, 0, 0, 0b00100, 0b01000}},
    {':', {0, 0b00100, 0b00100, 0, 0b00100, 0b00100, 0}},
    {';', {0, 0b00100, 0b00100, 0, 0b00100, 0b01000, 0}},
    {'!', {0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0, 0b00100}},
    {'?', {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0, 0b00100}},
    {'-', {0, 0, 0, 0b11111, 0, 0, 0}},
    {'+', {0, 0b00100, 0b00100, 0b11111, 0b00100, 0b00100, 0}},
    {'=', {0, 0, 0b11111, 0, 0b11111, 0, 0}},
    {'/', {0b00001, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b10000}},
    {'\\', {0b10000, 0b10000, 0b01000, 0b00100, 0b00010, 0b00001, 0b00001}},
    {'\'', {0b00100, 0b00100, 0, 0, 0, 0, 0}},
    {'"', {0b01010, 0b01010, 0, 0, 0, 0, 0}},
    {'(', {0b00010, 0b00100, 0b01000, 0b01000, 0b01000, 0b00100, 0b00010}},
    {')', {0b01000, 0b00100, 0b00010, 0b00010, 0b00010, 0b00100, 0b01000}},
    {'[', {0b01110, 0b01000, 0b01000, 0b01000, 0b01000, 0b01000, 0b01110}},
    {']', {0b01110, 0b00010, 0b00010, 0b00010, 0b00010, 0b00010, 0b01110}},
    {'<', {0, 0b00010, 0b00100, 0b01000, 0b00100, 0b00010, 0}},
    {'>', {0, 0b01000, 0b00100, 0b00010, 0b00100, 0b01000, 0}},
    {'*', {0, 0b10101, 0b01110, 0b11111, 0b01110, 0b10101, 0}},
    {'%', {0b11001, 0b11010, 0b00100, 0b00100, 0b01000, 0b10110, 0b00110}},
    {'#', {0b01010, 0b01010, 0b11111, 0b01010, 0b11111, 0b01010, 0b01010}},
    {'@', {0b01110, 0b10001, 0b10111, 0b10101, 0b10111, 0b10000, 0b01110}},
    {'_', {0, 0, 0, 0, 0, 0, 0b11111}},
    {'|', {0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100}},
    {'~', {0, 0, 0b01000, 0b10101, 0b00010, 0, 0}},
    {'^', {0b00100, 0b01010, 0b10001, 0, 0, 0, 0}},
    {'$', {0b00100, 0b01111, 0b10100, 0b01110, 0b00101, 0b11110, 0b00100}},
    {'&', {0b01100, 0b10010, 0b10100, 0b01000, 0b10101, 0b10010, 0b01101}},
};

const Glyph* findGlyph(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    for (const Glyph& glyph : kGlyphs)
        if (glyph.c == ch) return &glyph;
    return nullptr;
}

void addQuad(std::vector<SDL_Vertex>& verts, std::vector<int>& indices,
             float x, float y, float w, float h, SDL_Color color) {
    int base = static_cast<int>(verts.size());
    SDL_Vertex v;
    v.color = color;
    v.tex_coord = {0.0f, 0.0f};
    v.position = {x, y};
    verts.push_back(v);
    v.position = {x + w, y};
    verts.push_back(v);
    v.position = {x + w, y + h};
    verts.push_back(v);
    v.position = {x, y + h};
    verts.push_back(v);
    indices.push_back(base + 0);
    indices.push_back(base + 1);
    indices.push_back(base + 2);
    indices.push_back(base + 0);
    indices.push_back(base + 2);
    indices.push_back(base + 3);
}

SDL_Color withAlpha(SDL_Color color, int alpha) {
    color.a = static_cast<Uint8>(std::clamp((static_cast<int>(color.a) * alpha) / 255, 0, 255));
    return color;
}

float directionAngle(uint8_t dir) {
    switch (static_cast<Dir>(dir)) {
        case Dir::Up: return -kPi / 2.0f;
        case Dir::Down: return kPi / 2.0f;
        case Dir::Left: return kPi;
        default: return 0.0f;
    }
}

bool wallAt(const std::vector<std::string>& rows, int x, int y) {
    if (y < 0 || y >= static_cast<int>(rows.size())) return false;
    if (x < 0 || x >= static_cast<int>(rows[y].size())) return false;
    return rows[y][x] == '#';
}

void addCircleGeometry(std::vector<SDL_Vertex>& verts, std::vector<int>& indices,
                       float cx, float cy, float radius, int segments, SDL_Color color) {
    int center = static_cast<int>(verts.size());
    SDL_Vertex v;
    v.color = color;
    v.tex_coord = {0.0f, 0.0f};
    v.position = {cx, cy};
    verts.push_back(v);
    for (int i = 0; i <= segments; ++i) {
        float a = static_cast<float>(i) * kTau / static_cast<float>(segments);
        SDL_Vertex p = v;
        p.position = {cx + std::cos(a) * radius, cy + std::sin(a) * radius};
        verts.push_back(p);
    }
    for (int i = 0; i < segments; ++i) {
        indices.push_back(center);
        indices.push_back(center + 1 + i);
        indices.push_back(center + 2 + i);
    }
}
}  // namespace

SDL_Color playerColor(int index) {
    static const SDL_Color colors[4] = {
        {255, 213, 74, 255}, {80, 226, 255, 255},
        {255, 112, 198, 255}, {91, 255, 153, 255},
    };
    return colors[((index % 4) + 4) % 4];
}

SDL_Color ghostColor(int index) {
    static const SDL_Color colors[4] = {
        {255, 59, 88, 255}, {255, 139, 215, 255},
        {78, 224, 255, 255}, {255, 177, 71, 255},
    };
    return colors[((index % 4) + 4) % 4];
}

bool Renderer::init(SDL_Window* window, SDL_Renderer* renderer) {
    (void)window;
    r_ = renderer;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "2");
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    buildBackground();
    buildScanlines();
    return true;
}

void Renderer::shutdown() {
    if (background_) SDL_DestroyTexture(background_);
    if (scanlines_) SDL_DestroyTexture(scanlines_);
    if (maze_) SDL_DestroyTexture(maze_);
    background_ = nullptr;
    scanlines_ = nullptr;
    maze_ = nullptr;
    r_ = nullptr;
}

void Renderer::beginFrame() {
    SDL_SetRenderDrawColor(r_, 3, 5, 13, 255);
    SDL_RenderClear(r_);
    drawBackground();
}

void Renderer::endFrame() { SDL_RenderPresent(r_); }

void Renderer::buildBackground() {
    background_ = SDL_CreateTexture(r_, SDL_PIXELFORMAT_RGBA8888,
                                    SDL_TEXTUREACCESS_TARGET, W, H);
    if (!background_) return;
    SDL_SetTextureBlendMode(background_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(r_, background_);
    SDL_SetRenderDrawColor(r_, 3, 5, 14, 255);
    SDL_RenderClear(r_);

    for (int y = 0; y < H; ++y) {
        float t = static_cast<float>(y) / static_cast<float>(H);
        int r = static_cast<int>(4 + 5 * (1.0f - t));
        int g = static_cast<int>(7 + 9 * (1.0f - t));
        int b = static_cast<int>(20 + 22 * (1.0f - t));
        SDL_SetRenderDrawColor(r_, static_cast<Uint8>(r), static_cast<Uint8>(g),
                               static_cast<Uint8>(b), 255);
        SDL_RenderDrawLine(r_, 0, y, W, y);
    }

    // Nebula glows.
    for (int layer = 0; layer < 8; ++layer) {
        float radius = 240.0f - layer * 26.0f;
        circle(1050.0f, 215.0f, radius, rgba(80, 20, 120, 7));
        circle(280.0f, 730.0f, radius * 0.9f, rgba(10, 70, 120, 7));
    }

    // Stars with a fixed seed so the sky does not flicker.
    std::mt19937 rng(1337);
    std::uniform_real_distribution<float> px(0.0f, static_cast<float>(W));
    std::uniform_real_distribution<float> py(0.0f, static_cast<float>(H));
    std::uniform_int_distribution<int> alpha(25, 150);
    std::uniform_int_distribution<int> size(1, 2);
    for (int i = 0; i < 420; ++i) {
        int s = size(rng);
        rect(px(rng), py(rng), static_cast<float>(s), static_cast<float>(s),
             rgba(170, 210, 255, alpha(rng)));
    }

    // A faint perspective grid gives the screen an arcade floor.
    for (int i = 0; i < 14; ++i) {
        float y = 740.0f + i * i * 0.8f;
        line(0, y, static_cast<float>(W), y, rgba(20, 80, 140, 20), 1.0f);
    }
    for (int i = -8; i <= 8; ++i) {
        line(static_cast<float>(W / 2), 900.0f,
             static_cast<float>(W / 2) + i * 160.0f, 690.0f,
             rgba(20, 80, 140, 18), 1.0f);
    }
    SDL_SetRenderTarget(r_, nullptr);
}

void Renderer::buildScanlines() {
    scanlines_ = SDL_CreateTexture(r_, SDL_PIXELFORMAT_RGBA8888,
                                   SDL_TEXTUREACCESS_TARGET, W, H);
    if (!scanlines_) return;
    SDL_SetTextureBlendMode(scanlines_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(r_, scanlines_);
    SDL_SetRenderDrawColor(r_, 0, 0, 0, 0);
    SDL_RenderClear(r_);
    for (int y = 0; y < H; y += 3) {
        SDL_SetRenderDrawColor(r_, 0, 0, 0, 22);
        SDL_RenderDrawLine(r_, 0, y, W, y);
    }
    // Soft edge vignette.
    for (int i = 0; i < 70; ++i) {
        int a = static_cast<int>(44.0f * (1.0f - i / 70.0f));
        SDL_SetRenderDrawColor(r_, 0, 0, 0, static_cast<Uint8>(a));
        SDL_RenderDrawLine(r_, 0, i, W, i);
        SDL_RenderDrawLine(r_, 0, H - i - 1, W, H - i - 1);
    }
    SDL_SetRenderTarget(r_, nullptr);
}

void Renderer::drawBackground() {
    if (background_) SDL_RenderCopy(r_, background_, nullptr, nullptr);
}

void Renderer::drawScanlines() {
    if (scanlines_) SDL_RenderCopy(r_, scanlines_, nullptr, nullptr);
}

void Renderer::rect(float x, float y, float w, float h, SDL_Color color) {
    SDL_SetRenderDrawColor(r_, color.r, color.g, color.b, color.a);
    SDL_FRect area{x, y, w, h};
    SDL_RenderFillRectF(r_, &area);
}

void Renderer::line(float x1, float y1, float x2, float y2, SDL_Color color,
                    float width) {
    if (width <= 1.01f) {
        SDL_SetRenderDrawColor(r_, color.r, color.g, color.b, color.a);
        SDL_RenderDrawLineF(r_, x1, y1, x2, y2);
        return;
    }
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * width * 0.5f;
    float ny = dx / len * width * 0.5f;
    std::vector<SDL_Vertex> verts;
    std::vector<int> indices;
    addQuad(verts, indices, 0, 0, 0, 0, color);
    verts[0].position = {x1 + nx, y1 + ny};
    verts[1].position = {x1 - nx, y1 - ny};
    verts[2].position = {x2 - nx, y2 - ny};
    verts[3].position = {x2 + nx, y2 + ny};
    SDL_RenderGeometry(r_, nullptr, verts.data(), 4, indices.data(), 6);
}

void Renderer::triangle(float x1, float y1, float x2, float y2, float x3, float y3,
                        SDL_Color color) {
    SDL_Vertex verts[3];
    for (int i = 0; i < 3; ++i) {
        verts[i].color = color;
        verts[i].tex_coord = {0.0f, 0.0f};
    }
    verts[0].position = {x1, y1};
    verts[1].position = {x2, y2};
    verts[2].position = {x3, y3};
    const int indices[3] = {0, 1, 2};
    SDL_RenderGeometry(r_, nullptr, verts, 3, indices, 3);
}

void Renderer::circle(float cx, float cy, float radius, SDL_Color color) {
    if (radius <= 0.0f || color.a == 0) return;
    std::vector<SDL_Vertex> verts;
    std::vector<int> indices;
    int segments = radius < 4.0f ? 12 : 28;
    addCircleGeometry(verts, indices, cx, cy, radius, segments, color);
    SDL_RenderGeometry(r_, nullptr, verts.data(), static_cast<int>(verts.size()),
                       indices.data(), static_cast<int>(indices.size()));
}

void Renderer::glowCircle(float cx, float cy, float radius, SDL_Color color, int layers) {
    for (int i = layers; i >= 1; --i) {
        float scale = 1.0f + i * 0.24f;
        circle(cx, cy, radius * scale, withAlpha(color, 26 + (layers - i) * 26));
    }
    circle(cx, cy, radius, color);
}

void Renderer::arc(float cx, float cy, float radius, float startAngle, float endAngle,
                   SDL_Color color) {
    float sweep = endAngle - startAngle;
    if (sweep <= 0.0f) return;
    int segments = std::max(3, static_cast<int>(std::ceil(sweep / kTau * 36.0f)));
    std::vector<SDL_Vertex> verts;
    std::vector<int> indices;
    int center = 0;
    SDL_Vertex v;
    v.color = color;
    v.tex_coord = {0.0f, 0.0f};
    v.position = {cx, cy};
    verts.push_back(v);
    for (int i = 0; i <= segments; ++i) {
        float a = startAngle + sweep * static_cast<float>(i) / static_cast<float>(segments);
        SDL_Vertex p = v;
        p.position = {cx + std::cos(a) * radius, cy + std::sin(a) * radius};
        verts.push_back(p);
    }
    for (int i = 0; i < segments; ++i) {
        indices.push_back(center);
        indices.push_back(center + 1 + i);
        indices.push_back(center + 2 + i);
    }
    SDL_RenderGeometry(r_, nullptr, verts.data(), static_cast<int>(verts.size()),
                       indices.data(), static_cast<int>(indices.size()));
}

void Renderer::ring(float cx, float cy, float radius, float thickness, SDL_Color color) {
    int segments = 40;
    std::vector<SDL_Vertex> verts;
    std::vector<int> indices;
    float inner = std::max(0.0f, radius - thickness);
    for (int i = 0; i <= segments; ++i) {
        float a = kTau * static_cast<float>(i) / static_cast<float>(segments);
        float c = std::cos(a);
        float s = std::sin(a);
        SDL_Vertex v;
        v.color = color;
        v.tex_coord = {0.0f, 0.0f};
        v.position = {cx + c * inner, cy + s * inner};
        verts.push_back(v);
        v.position = {cx + c * radius, cy + s * radius};
        verts.push_back(v);
    }
    for (int i = 0; i < segments; ++i) {
        int base = i * 2;
        indices.insert(indices.end(), {base, base + 1, base + 2,
                                       base + 1, base + 3, base + 2});
    }
    SDL_RenderGeometry(r_, nullptr, verts.data(), static_cast<int>(verts.size()),
                       indices.data(), static_cast<int>(indices.size()));
}

void Renderer::panel(float x, float y, float w, float h, SDL_Color accent) {
    rect(x + 3, y + 4, w, h, rgba(0, 0, 0, 80));
    rect(x, y, w, h, rgba(7, 13, 31, 226));
    line(x, y, x + w, y, withAlpha(accent, 55), 8.0f);
    line(x, y + h, x + w, y + h, withAlpha(accent, 55), 8.0f);
    line(x, y, x, y + h, withAlpha(accent, 55), 8.0f);
    line(x + w, y, x + w, y + h, withAlpha(accent, 55), 8.0f);
    line(x, y, x + w, y, accent, 1.5f);
    line(x, y + h, x + w, y + h, accent, 1.5f);
    line(x, y, x, y + h, accent, 1.5f);
    line(x + w, y, x + w, y + h, accent, 1.5f);
    // Corner brackets.
    float c = 16.0f;
    if (w > c * 2 && h > c * 2) {
        line(x + 6, y + 6, x + c, y + 6, accent, 3.0f);
        line(x + 6, y + 6, x + 6, y + c, accent, 3.0f);
        line(x + w - 6, y + 6, x + w - c, y + 6, accent, 3.0f);
        line(x + w - 6, y + 6, x + w - 6, y + c, accent, 3.0f);
        line(x + 6, y + h - 6, x + c, y + h - 6, accent, 3.0f);
        line(x + 6, y + h - 6, x + 6, y + h - c, accent, 3.0f);
        line(x + w - 6, y + h - 6, x + w - c, y + h - 6, accent, 3.0f);
        line(x + w - 6, y + h - 6, x + w - 6, y + h - c, accent, 3.0f);
    }
}

float Renderer::textWidth(const std::string& value, int scale) const {
    int maxCols = 0;
    int cols = 0;
    for (char ch : value) {
        if (ch == '\n') {
            maxCols = std::max(maxCols, cols);
            cols = 0;
        } else {
            ++cols;
        }
    }
    maxCols = std::max(maxCols, cols);
    if (maxCols == 0) return 0.0f;
    return static_cast<float>((maxCols * 6 - 1) * scale);
}

float Renderer::textHeight(const std::string& value, int scale) const {
    int lines = 1;
    for (char ch : value)
        if (ch == '\n') ++lines;
    return static_cast<float>((lines * 9 - 2) * scale);
}

void Renderer::text(float x, float y, const std::string& value, int scale,
                    SDL_Color color, bool glow, float glowRadius) {
    scale = std::max(1, scale);
    auto pass = [&](float offsetX, float offsetY, SDL_Color passColor) {
        std::vector<SDL_Vertex> verts;
        std::vector<int> indices;
        int line = 0;
        int col = 0;
        for (char ch : value) {
            if (ch == '\n') {
                ++line;
                col = 0;
                continue;
            }
            const Glyph* glyph = findGlyph(ch);
            if (glyph) {
                for (int row = 0; row < 7; ++row) {
                    for (int bit = 0; bit < 5; ++bit) {
                        if ((glyph->rows[row] & (1u << (4 - bit))) == 0) continue;
                        float px = x + offsetX + static_cast<float>((col * 6 + bit) * scale);
                        float py = y + offsetY + static_cast<float>((line * 9 + row) * scale);
                        addQuad(verts, indices, px, py, static_cast<float>(scale),
                                static_cast<float>(scale), passColor);
                    }
                }
            }
            ++col;
        }
        if (!indices.empty()) {
            SDL_RenderGeometry(r_, nullptr, verts.data(), static_cast<int>(verts.size()),
                               indices.data(), static_cast<int>(indices.size()));
        }
    };

    if (glow) {
        SDL_Color glowColor = withAlpha(color, 46);
        pass(-glowRadius, 0, glowColor);
        pass(glowRadius, 0, glowColor);
        pass(0, -glowRadius, glowColor);
        pass(0, glowRadius, glowColor);
        pass(0, 0, withAlpha(color, 42));
    }
    pass(0, 0, color);
}

void Renderer::textCentered(float cx, float y, const std::string& value, int scale,
                            SDL_Color color, bool glow, float glowRadius) {
    float width = textWidth(value, scale);
    text(cx - width * 0.5f, y, value, scale, color, glow, glowRadius);
}

std::vector<std::string> Renderer::wrapText(const std::string& value, int scale,
                                            float maxWidth) const {
    std::vector<std::string> lines;
    std::string line;
    std::string word;
    auto flushWord = [&]() {
        if (word.empty()) return;
        std::string candidate = line.empty() ? word : line + " " + word;
        if (textWidth(candidate, scale) <= maxWidth) {
            line = candidate;
        } else {
            if (!line.empty()) lines.push_back(line);
            line = word;
        }
        word.clear();
    };
    for (char ch : value) {
        if (ch == '\n') {
            flushWord();
            lines.push_back(line);
            line.clear();
        } else if (ch == ' ') {
            flushWord();
        } else {
            word.push_back(ch);
        }
    }
    flushWord();
    if (!line.empty()) lines.push_back(line);
    if (lines.empty()) lines.push_back("");
    return lines;
}

void Renderer::setMaze(const std::vector<std::string>& rows, float tileSize) {
    if (maze_) SDL_DestroyTexture(maze_);
    maze_ = nullptr;
    mazeRows_ = rows;
    mazeTile_ = tileSize;
    if (rows.empty()) return;
    int cols = static_cast<int>(rows[0].size());
    int height = static_cast<int>(rows.size());
    mazePixelW_ = static_cast<int>(std::round(cols * tileSize));
    mazePixelH_ = static_cast<int>(std::round(height * tileSize));
    maze_ = SDL_CreateTexture(r_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET,
                              mazePixelW_, mazePixelH_);
    if (!maze_) return;
    SDL_SetTextureBlendMode(maze_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(r_, maze_);
    SDL_SetRenderDrawColor(r_, 0, 0, 0, 0);
    SDL_RenderClear(r_);

    // Fill wall tiles with a deep midnight blue.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < cols; ++x) {
            if (rows[y][x] != '#') continue;
            float t = static_cast<float>(y) / static_cast<float>(height);
            SDL_Color fill = rgba(static_cast<int>(8 + t * 3),
                                  static_cast<int>(17 + t * 4),
                                  static_cast<int>(45 + t * 6), 255);
            rect(x * tileSize, y * tileSize, tileSize, tileSize, fill);
        }
    }

    // Edge outline: only sides that touch a non-wall tile. This produces the
    // classic single-line maze look, with a neon glow baked into the texture.
    const float inset = 1.0f;
    auto drawEdge = [&](float x1, float y1, float x2, float y2) {
        line(x1, y1, x2, y2, rgba(18, 82, 220, 38), 9.0f);
        line(x1, y1, x2, y2, rgba(40, 178, 255, 105), 4.5f);
        line(x1, y1, x2, y2, rgba(145, 250, 255, 255), 2.0f);
    };
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < cols; ++x) {
            if (rows[y][x] != '#') continue;
            float left = x * tileSize;
            float top = y * tileSize;
            float right = left + tileSize;
            float bottom = top + tileSize;
            if (!wallAt(rows, x, y - 1))
                drawEdge(left + inset, top + inset, right - inset, top + inset);
            if (!wallAt(rows, x, y + 1))
                drawEdge(left + inset, bottom - inset, right - inset, bottom - inset);
            if (!wallAt(rows, x - 1, y))
                drawEdge(left + inset, top + inset, left + inset, bottom - inset);
            if (!wallAt(rows, x + 1, y))
                drawEdge(right - inset, top + inset, right - inset, bottom - inset);
        }
    }

    // Ghost-house door.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < cols; ++x) {
            if (rows[y][x] != '-') continue;
            float yLine = y * tileSize + tileSize * 0.5f;
            line(x * tileSize + 2, yLine, (x + 1) * tileSize - 2, yLine,
                 rgba(255, 80, 180, 255), 2.5f);
            line(x * tileSize + 2, yLine, (x + 1) * tileSize - 2, yLine,
                 rgba(255, 80, 180, 50), 8.0f);
        }
    }

    // Outer frame glow.
    line(1, 1, mazePixelW_ - 1, 1, rgba(30, 120, 220, 50), 10.0f);
    line(1, 1, mazePixelW_ - 1, 1, rgba(100, 220, 255, 120), 2.0f);
    SDL_SetRenderTarget(r_, nullptr);
}

void Renderer::drawMaze(float x, float y) {
    if (!maze_) return;
    SDL_FRect dst{x, y, static_cast<float>(mazePixelW_), static_cast<float>(mazePixelH_)};
    SDL_RenderCopyF(r_, maze_, nullptr, &dst);
}

void Renderer::drawPellets(const StateView& state, float x, float y, float tileSize,
                           float time) {
    if (state.width <= 0 || state.height <= 0) return;
    for (int row = 0; row < state.height; ++row) {
        for (int col = 0; col < state.width; ++col) {
            if (!state.pelletAt(col, row)) continue;
            bool power = row < static_cast<int>(mazeRows_.size()) &&
                         col < static_cast<int>(mazeRows_[row].size()) &&
                         mazeRows_[row][col] == 'o';
            float cx = x + (col + 0.5f) * tileSize;
            float cy = y + (row + 0.5f) * tileSize;
            if (power) {
                float pulse = 0.5f + 0.5f * std::sin(time * 5.0f + col + row);
                float radius = tileSize * (0.18f + 0.08f * pulse);
                glowCircle(cx, cy, radius, rgba(255, 218, 120, 190), 2);
                ring(cx, cy, radius * 1.9f, 1.5f, rgba(255, 160, 70, 90));
            } else {
                circle(cx, cy, tileSize * 0.105f, rgba(255, 239, 198, 255));
                circle(cx, cy, tileSize * 0.20f, rgba(255, 239, 198, 28));
            }
        }
    }
}

void Renderer::drawPacman(float x, float y, float radius, uint8_t dir, SDL_Color color,
                          float time, float alpha) {
    color.a = static_cast<Uint8>(std::clamp(static_cast<int>(255 * alpha), 0, 255));
    glowCircle(x, y, radius * 1.35f, withAlpha(color, 90), 2);
    float angle = directionAngle(dir);
    float mouth = 0.16f + 0.20f * (0.5f + 0.5f * std::sin(time * 17.0f));
    if (dir == 0) mouth = 0.30f;
    arc(x, y, radius, angle + mouth, angle + kTau - mouth, color);
    // A tiny specular dot makes the disc feel round.
    circle(x - radius * 0.18f, y - radius * 0.24f, radius * 0.14f,
           rgba(255, 255, 255, 70));
}

void Renderer::drawGhost(float x, float y, float radius, int index, uint8_t dir,
                         bool frightened, uint8_t state, float time, bool flash,
                         float alpha, SDL_Color bodyOverride) {
    SDL_Color body = bodyOverride.a != 0 ? bodyOverride : ghostColor(index);
    if (frightened) body = flash ? rgba(245, 248, 255, 255) : rgba(43, 76, 235, 255);
    body.a = static_cast<Uint8>(std::clamp(static_cast<int>(255 * alpha), 0, 255));
    bool eaten = state == GHOST_EATEN;
    if (!eaten) {
        glowCircle(x, y, radius * 1.35f, withAlpha(body, 85), 2);
        arc(x, y, radius, kPi, kTau, body);
        rect(x - radius, y, radius * 2.0f, radius * 0.68f, body);
        float baseY = y + radius * 0.66f;
        float wobble = std::sin(time * 8.0f + index) * radius * 0.08f;
        for (int i = 0; i < 4; ++i) {
            float left = x - radius + i * (radius * 0.5f);
            float mid = left + radius * 0.25f;
            triangle(left, baseY, left + radius * 0.5f, baseY,
                     mid, baseY + radius * 0.30f + wobble, body);
        }
    } else {
        // Eaten ghosts are just a pair of glowing eyes racing home.
        body = rgba(210, 235, 255, 160);
        glowCircle(x, y, radius * 0.8f, rgba(90, 180, 255, 40), 1);
    }

    SDL_Color eyeWhite = rgba(250, 252, 255, 245);
    SDL_Color pupil = rgba(22, 34, 130, 255);
    float eyeY = y - radius * 0.10f;
    float eyeRadius = radius * 0.27f;
    float ex = radius * 0.34f;
    circle(x - ex, eyeY, eyeRadius, eyeWhite);
    circle(x + ex, eyeY, eyeRadius, eyeWhite);
    if (!frightened) {
        int dx = 0;
        int dy = 0;
        switch (static_cast<Dir>(dir)) {
            case Dir::Up: dy = -1; break;
            case Dir::Down: dy = 1; break;
            case Dir::Left: dx = -1; break;
            case Dir::Right: dx = 1; break;
            default: break;
        }
        circle(x - ex + dx * radius * 0.10f, eyeY + dy * radius * 0.10f,
               eyeRadius * 0.48f, pupil);
        circle(x + ex + dx * radius * 0.10f, eyeY + dy * radius * 0.10f,
               eyeRadius * 0.48f, pupil);
    } else if (!flash) {
        // Wavy frightened mouth.
        float my = y + radius * 0.34f;
        line(x - radius * 0.42f, my, x - radius * 0.20f, my - radius * 0.12f,
             eyeWhite, 1.5f);
        line(x - radius * 0.20f, my - radius * 0.12f, x, my, eyeWhite, 1.5f);
        line(x, my, x + radius * 0.20f, my - radius * 0.12f, eyeWhite, 1.5f);
        line(x + radius * 0.20f, my - radius * 0.12f, x + radius * 0.42f, my,
             eyeWhite, 1.5f);
    }
}
