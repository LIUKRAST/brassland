OUT    := ../.config/waybar/brassmusic.so
CFLAGS ?= -O2 -Wall -Wextra
PKGS   := gtk+-3.0

$(OUT): brassmusic.c waybar_cffi_module.h Makefile
	$(CC) $(CFLAGS) -shared -fPIC $$(pkg-config --cflags $(PKGS)) -o $(OUT).tmp brassmusic.c $$(pkg-config --libs $(PKGS))
	mv -f $(OUT).tmp $(OUT)

clean:
	rm -f $(OUT) $(OUT).tmp

.PHONY: clean
