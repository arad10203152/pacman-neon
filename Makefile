CXX ?= c++
SDL2_PREFIX := $(shell brew --prefix 2>/dev/null)

ifeq ($(strip $(SDL2_PREFIX)),)
SDL2_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL2_LIBS := $(shell pkg-config --libs sdl2 2>/dev/null)
else
SDL2_CFLAGS := -I$(SDL2_PREFIX)/include
SDL2_LIBS := -L$(SDL2_PREFIX)/lib -lSDL2
endif

CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
CPPFLAGS += -Isrc $(SDL2_CFLAGS)
LDLIBS += $(SDL2_LIBS) -pthread

TARGET := pacman-neon
SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:.cpp=.o)

.PHONY: all run clean

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(CXXFLAGS) $(OBJ) -o $@ $(LDLIBS)

src/%.o: src/%.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(OBJ) $(TARGET)
