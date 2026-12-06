#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUTPUT_DIR="$SCRIPT_DIR/out"
MICROPYTHON_SOURCE="$SCRIPT_DIR/../micropython_src"

case "${1:-build}" in
    clean)
        rm -rf "$OUTPUT_DIR" "$SCRIPT_DIR/build-embed"
        rm -rf "$MICROPYTHON_SOURCE/ports/unix/build-standard"
        rm -rf "$MICROPYTHON_SOURCE/mpy-cross/build"
        ;;
    build)
        # GCC 15 diagnoses a MicroPython initializer as an error under mpy-cross's
        # -Werror. Pass the workaround only when the host compiler recognizes it.
        MPY_CFLAGS_EXTRA=
        if printf 'int main(void) { return 0; }\n' | \
            ${CC:-cc} -Werror -Wno-error=unterminated-string-initialization \
            -x c -fsyntax-only - >/dev/null 2>&1; then
            MPY_CFLAGS_EXTRA=-Wno-error=unterminated-string-initialization
        fi
        if command -v python3 >/dev/null 2>&1; then
            # mpy-cross is a host executable. Rebuild it locally when an existing
            # binary was linked against a newer glibc than the current system.
            MPY_CROSS="$MICROPYTHON_SOURCE/mpy-cross/build/mpy-cross"
            if [ -x "$MPY_CROSS" ] && ! "$MPY_CROSS" --version >/dev/null 2>&1; then
                echo "[MicroPython] mpy-cross non compatibile con questa glibc; lo ricompilo localmente."
                rm -rf "$MICROPYTHON_SOURCE/mpy-cross/build"
            fi
            rm -f "$SCRIPT_DIR/build-embed/frozen_content.c"
            make -C "$SCRIPT_DIR" -f Makefile.embed all build-embed/frozen_content.c CFLAGS_EXTRA="$MPY_CFLAGS_EXTRA"
            cp "$SCRIPT_DIR/build-embed/frozen_content.c" "$OUTPUT_DIR/embed/frozen_content.c"
        elif [ -f "$OUTPUT_DIR/embed/port/embed_util.c" ] && \
             [ -f "$OUTPUT_DIR/embed/genhdr/qstrdefs.generated.h" ] && \
             [ -f "$OUTPUT_DIR/embed/frozen_content.c" ]; then
            echo "[MicroPython] python3 non trovato; riuso i sorgenti embed già generati."
        else
            echo "Errore: serve python3 per generare MicroPython. Installa Python 3 oppure ripristina micropython/out/embed." >&2
            exit 1
        fi
        ;;
    *)
        echo "Usage: $0 [build|clean]" >&2
        exit 2
        ;;
esac
