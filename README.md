# PAC-MAN // Neon Network

A native **C++17 + SDL2** Pac-Man arcade game with a wide neon cabinet layout, procedural graphics, synthesized audio, and LAN multiplayer. It is designed to be played on one computer with friends, on two computers on the same Wi-Fi, or on a dedicated server that everyone connects to.

This is the graphical C++ rebuild of the earlier Python/curses prototype. There are no external art, font, or audio files: everything is drawn and synthesized at runtime.

![Menu](screenshots/menu.png)

![Lobby](screenshots/lobby.png)

![Gameplay](screenshots/gameplay.png)

![Ghost Tag](screenshots/ghost-tag.png)

## Features

- Native resizable SDL2 window, 60 FPS game loop, high-DPI aware, fullscreen with `F11`.
- Classic 28×31 maze with neon glow, animated pellets, particles, score popups, screen shake, and CRT scanlines.
- **Co-op**, **Competitive**, and **Ghost Tag** modes for up to 4 players.
- **LAN multiplayer** with host/join, automatic room discovery, and manual IP entry as a fallback.
- **Dedicated headless server mode** for an always-on game room (`--server`).
- Server-authoritative 60 Hz simulation. Clients send input, not game state.
- Lobby chat, ready flags, host controls, spectators, and automatic host promotion.
- Custom 5×7 pixel font and fully procedural visuals.
- Synthesized waka-waka, power-pellet, ghost-eaten, death, level, and game-over sounds.

## Game Modes

| Mode | Players | How it works |
| --- | --- | --- |
| **Co-op** | 1–4 | Everyone is a Pac-Man. Lives and pellets are shared. Clear the maze together and advance to the next level. |
| **Competitive** | 2–4 | Everyone is a Pac-Man with 3 private lives. The last player standing wins; if the maze is cleared first, the highest score wins. |
| **Ghost Tag** | 2–4 | The first player is Pac-Man; everyone else controls a ghost and hunts them. Pac-Man has 3 lives and wins by clearing the maze. Ghosts win by catching Pac-Man 3 times. A catch is worth 300 points to that ghost. Power pellets make player ghosts frightened and edible too. |

In **Ghost Tag**, human-controlled ghosts leave the ghost house automatically, then use the normal movement keys. Their name floats above their ghost so everyone can tell who is who.

## Requirements

- macOS or Linux.
- A C++17 compiler (`clang++` or `g++`) and `make`.
- **SDL2 2.0.18 or newer**. Only SDL2 is required — not SDL2_ttf, SDL2_image, or SDL2_mixer.

### macOS

Install the compiler tools and SDL2 with Homebrew:

```sh
xcode-select --install
brew install sdl2
```

### Debian / Ubuntu

```sh
sudo apt update
sudo apt install build-essential libsdl2-dev
```

### Fedora

```sh
sudo dnf install gcc-c++ make SDL2-devel
```

### Arch Linux

```sh
sudo pacman -S base-devel sdl2
```

A dedicated server still needs SDL2 installed because the server and game share one executable, but `--server` does **not** open a window or need a monitor.

## Build & Run

From the project folder:

```sh
make
./pacman-neon
```

Or build and launch in one step:

```sh
make run
```

Clean rebuild:

```sh
make clean && make
```

## Play With a Friend

### Option 1: One player hosts (simplest)

Both computers should be on the same Wi-Fi/LAN.

1. One player chooses **HOST GAME**.
2. The lobby shows an address such as `192.168.1.20:55545`.
3. The other player chooses **JOIN GAME**.
4. The room normally appears automatically under **auto-discovery**.
5. If it does not appear, choose **ENTER IP** and type the exact address shown on the host's lobby.
6. The host picks **CO-OP**, **COMPETITIVE**, or **GHOST TAG** with `M` (or by clicking the mode box), then starts with `Enter`.
7. When the host quits, the room closes.

### Option 2: Run a dedicated server

This is the best option if you want a persistent room on a spare computer, home server, or VPS. Start it in a terminal:

```sh
./pacman-neon --server
```

Example with a custom room name, port, and player limit:

```sh
./pacman-neon --server --name "FRIENDS ARCADE" --port 55545 --max 4
```

The terminal prints the LAN address and port. Keep that process running.

- The **first player who joins becomes the host** and can change the mode and start rounds. If the host leaves, another player is promoted.
- Players still need to run the normal graphical game and use **JOIN GAME**.
- Auto-discovery works when the server and players are on the same LAN.
- For players outside your network, use **ENTER IP** with your public IP and forwarded TCP port (or use Tailscale, below).
- Stop the server with `Ctrl+C`.

Server options:

```text
./pacman-neon --server [--port N] [--name "ROOM NAME"] [--max N]
./pacman-neon --help
```

To keep a server running after you close the terminal, use `tmux`, `screen`, or a small Linux service. A quick background launch is:

```sh
nohup ./pacman-neon --server --name "FRIENDS ARCADE" > pacman-server.log 2>&1 &
```

For a server that should start automatically after a reboot, run the same command from a systemd service or your hosting provider's process manager.

### Playing over the internet

LAN auto-discovery does not cross the internet. You have two practical choices:

**Recommended for beginners: Tailscale**

1. Install Tailscale on the server and on each player's computer.
2. Sign in to the same Tailscale network.
3. Start the game server normally.
4. Use **JOIN GAME → ENTER IP** and enter the server's Tailscale IP and port.

This avoids router configuration and works through most home networks.

**Port forwarding**

1. Forward **TCP 55545** on the router to the computer running the server. If you chose another `--port`, forward that port instead.
2. Players use **JOIN GAME → ENTER IP** and enter `YOUR_PUBLIC_IP:55545`.
3. Allow the game through the computer's firewall.
4. UDP 55546 is only needed for automatic LAN discovery; manual IP entry does not need it.

The game has no accounts, passwords, or encryption. Only share the address with people you trust. Tailscale is safer than exposing a port directly to the public internet; if you do port-forward, restrict the firewall rule to your friends' addresses where possible.

## Ports

- TCP game/control port: **55545** by default.
- UDP LAN discovery port: **55546**.

If TCP 55545 is already busy, a host started from the in-game menu automatically tries the next port and displays the actual address in the lobby. Use exactly the address shown.

## Controls

| Action | Keys |
| --- | --- |
| Move (Pac-Man or player ghost) | Arrow keys or WASD |
| Lobby / in-game chat | `T`, type, `Enter` to send, `Esc` to cancel |
| Edit player name | Click the name box or press `Tab` |
| Start round (host) | `Enter` or `S` |
| Toggle game mode (host) | `M` |
| Ready (guest) | `R` |
| Leave / back | `Esc` |
| Pause menu | `Esc` during a round |
| Fullscreen | `F11` |
| Select / join | `Enter`, or click with the mouse |

## Rules

- Eat every pellet to clear the maze.
- Power pellets turn active ghosts blue for a few seconds. Eat them for **200 → 400 → 800 → 1600** points.
- Co-op starts with **5 shared lives**.
- Competitive starts with **3 private lives** per player.
- Ghost Tag starts with **3 Pac-Man lives** and requires at least 2 players.
- Four AI ghosts use chase/scatter targeting in Co-op and Competitive. In Ghost Tag, the ghosts are the other human players.
- Later levels speed the ghosts up slightly.

## Visual & Audio Notes

Everything is rendered at runtime with SDL2 primitives and cached textures:

- Maze walls are drawn with layered glow passes.
- The starfield, nebula, perspective floor, and CRT overlay are pre-rendered once.
- Pac-Man is an animated arc; ghosts use custom body, eye, and skirt geometry.
- The font is a built-in 5×7 pixel font, so no font files are needed.
- Audio is generated by a small square/sine synthesizer through SDL audio.

## Project Structure

```
pacman-neon/
├── Makefile
├── README.md
├── LICENSE
├── src/
│   ├── main.cpp      application, screens, input, effects, dedicated-server CLI
│   ├── audio.cpp/h   procedural arcade synth
│   ├── common.h      shared types, modes, network constants
│   ├── game.cpp/h    maze, movement, pellets, ghosts, scoring, Ghost Tag
│   ├── net.cpp/h     TCP protocol, server, client, LAN discovery
│   └── render.cpp/h  SDL drawing, pixel font, maze/sprites, polish
└── screenshots/
```

## Troubleshooting

**“No rooms found.”**

Make sure both devices are on the same network, the host is in the lobby, and the firewall allows the game. Try **ENTER IP** with the exact address shown on the host lobby. Auto-discovery uses UDP and is often blocked on guest Wi-Fi, VPNs, and corporate networks.

**The host address shows a port other than 55545.**

Another process is using 55545, so the host moved to the next free port. Use the exact address shown.

**The lobby shows an address that does not work.**

The game prefers the main `en0`/Wi-Fi/Ethernet interface, but VPNs and virtual machines can still confuse address selection. Check your real LAN IP with `ipconfig getifaddr en0` on macOS or `hostname -I` on Linux, and use that with the displayed port. For internet play, Tailscale is usually easier than port forwarding.

**My friend joined as a spectator.**

Players who join mid-round spectate until the current round ends. They are promoted for the next round.

**Ghost Tag will not start.**

Ghost Tag needs at least two players: one Pac-Man and at least one ghost. Wait for another player to join, then start again.

**A dedicated server has no window.**

That is expected. `--server` is headless. Start the normal `./pacman-neon` client on each player's computer and join its address.

**No sound on the dedicated server.**

The server does not play audio. Audio is synthesized on each player's client.

**The game opens with a letterboxed window.**

The logical canvas is 1440×900 and scales while preserving aspect ratio. Use `F11` for fullscreen.

## License

MIT. See `LICENSE`.
