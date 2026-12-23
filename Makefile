CC      := x86_64-w64-mingw32-gcc
TARGET  := build/redmatter-speed.asi
SRC     := src/dllmain.c
CFLAGS  := -O2 -Wall -Wextra -Werror -std=c11 -fno-ident -s
LDFLAGS := -shared -Wl,--nxcompat,--dynamicbase,--high-entropy-va
LIBS    := -lkernel32

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRC)
	@mkdir -p build
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET) $(LDFLAGS) $(LIBS)

clean:
	rm -rf build
