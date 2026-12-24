CC      := x86_64-w64-mingw32-gcc
TARGET  := build/redmatter-speed.asi
SRC     := src/dllmain.c
CFLAGS  := -O2 -Wall -Wextra -Werror -std=c11 -fno-ident -s
LDFLAGS := -shared -Wl,--nxcompat,--dynamicbase,--high-entropy-va
LIBS    := -lkernel32

VERSION ?=
ZIP_NAME := $(if $(VERSION),redmatter-speed-$(VERSION).zip,redmatter-speed.zip)
ZIP_PATH := dist/$(ZIP_NAME)
PLUGIN_DIR := hypnos/Binaries/Win64/Plugins

.PHONY: all clean package verify-imports

all: $(TARGET)

$(TARGET): $(SRC)
	@mkdir -p build
	$(CC) $(CFLAGS) $(SRC) -o $(TARGET) $(LDFLAGS) $(LIBS)

verify-imports: $(TARGET)
	@set -e; \
	dlls=$$(x86_64-w64-mingw32-objdump -p $(TARGET) | awk '/DLL Name:/ {print tolower($$3)}' | sort -u); \
	echo "Imported DLLs:"; echo "$$dlls"; \
	for d in $$dlls; do \
		case "$$d" in \
			kernel32.dll|msvcrt.dll) ;; \
			*) echo "ERROR: unexpected non-system DLL import: $$d" >&2; exit 1 ;; \
		esac; \
	done

package: $(TARGET) verify-imports
	@mkdir -p dist
	@rm -f $(ZIP_PATH) $(ZIP_PATH).sha256
	@python3 -c 'import sys, zipfile; \
		zpath, target, pdir = sys.argv[1], sys.argv[2], sys.argv[3]; \
		files = [ \
			("LICENSE", "LICENSE"), \
			("README.md", "README.md"), \
			(target, f"{pdir}/redmatter-speed.asi"), \
			("redmatter-speed.ini", f"{pdir}/redmatter-speed.ini"), \
		]; \
		zf = zipfile.ZipFile(zpath, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9); \
		[zf.write(src, arc) for src, arc in files]; \
		zf.close()' "$(ZIP_PATH)" "$(TARGET)" "$(PLUGIN_DIR)"
	@(cd dist && sha256sum "$(ZIP_NAME)" > "$(ZIP_NAME).sha256")
	@echo "Packaged $(ZIP_PATH):"
	@unzip -l "$(ZIP_PATH)"
	@cat "$(ZIP_PATH).sha256"

clean:
	rm -rf build dist
