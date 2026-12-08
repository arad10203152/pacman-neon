#pragma once

#include "common.h"

#include <SDL2/SDL.h>

#include <string>
#include <vector>

inline SDL_Color rgba(int r, int g, int b, int a = 255) {
    return SDL_Color{static_cast<Uint8>(r), static_cast<Uint8>(g),
                     static_cast<Uint8>(b), static_cast<Uint8>(a)};
}

SDL_Color playerColor(int index);
SDL_Color ghostColor(int index);

class Renderer {
public:
    static constexpr int W = 1440;
    static constexpr int H = 900;

    bool init(SDL_Window* window, SDL_Renderer* renderer);
    void shutdown();

    SDL_Renderer* sdl() const { return r_; }
    void beginFrame();
    void endFrame();
    void drawBackground();
    void drawScanlines();

    void rect(float x, float y, float w, float h, SDL_Color color);
    void panel(float x, float y, float w, float h, SDL_Color accent);
    void line(float x1, float y1, float x2, float y2, SDL_Color color, float width = 1.0f);
    void circle(float cx, float cy, float radius, SDL_Color color);
    void glowCircle(float cx, float cy, float radius, SDL_Color color, int layers = 3);
    void arc(float cx, float cy, float radius, float startAngle, float endAngle,
             SDL_Color color);
    void triangle(float x1, float y1, float x2, float y2, float x3, float y3,
                  SDL_Color color);
    void ring(float cx, float cy, float radius, float thickness, SDL_Color color);

    void text(float x, float y, const std::string& value, int scale, SDL_Color color,
              bool glow = false, float glowRadius = 2.0f);
    void textCentered(float cx, float y, const std::string& value, int scale,
                      SDL_Color color, bool glow = false, float glowRadius = 2.0f);
    float textWidth(const std::string& value, int scale) const;
    float textHeight(const std::string& value, int scale) const;
    std::vector<std::string> wrapText(const std::string& value, int scale,
                                      float maxWidth) const;

    void setMaze(const std::vector<std::string>& rows, float tileSize);
    void drawMaze(float x, float y);
    void drawPellets(const StateView& state, float x, float y, float tileSize,
                     float time);
    void drawPacman(float x, float y, float radius, uint8_t dir, SDL_Color color,
                    float time, float alpha = 1.0f);
    void drawGhost(float x, float y, float radius, int index, uint8_t dir,
                   bool frightened, uint8_t state, float time, bool flash,
                   float alpha = 1.0f,
                   SDL_Color bodyOverride = SDL_Color{0, 0, 0, 0});

private:
    SDL_Renderer* r_ = nullptr;
    SDL_Texture* background_ = nullptr;
    SDL_Texture* scanlines_ = nullptr;
    SDL_Texture* maze_ = nullptr;
    std::vector<std::string> mazeRows_;
    float mazeTile_ = 22.0f;
    int mazePixelW_ = 0;
    int mazePixelH_ = 0;

    void buildBackground();
    void buildScanlines();
    void drawQuad(const SDL_Vertex* verts, int count);
};
