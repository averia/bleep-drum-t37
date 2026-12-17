#!/bin/bash
# Lanzador para macOS: arranca la app local de BLEEP DRUM (equivale al .bat de Windows).
cd "$(dirname "$0")" || exit 1

if ! command -v python3 >/dev/null 2>&1; then
  echo "Falta Python 3. Instálalo con: brew install python"; exit 1
fi

AVRDUDE_BIN="$(command -v avrdude)"
if [ -z "$AVRDUDE_BIN" ]; then
  echo "Falta avrdude. Instálalo con: brew install avrdude"; exit 1
fi
export AVRDUDE="$AVRDUDE_BIN"

# Si el avrdude.conf del sistema es de una versión antigua y avrdude no puede leerlo,
# se usa el .default que instala Homebrew junto a esta versión.
if ! "$AVRDUDE_BIN" -c '?' >/dev/null 2>&1; then
  for conf in "$(dirname "$(dirname "$AVRDUDE_BIN")")/etc/avrdude.conf.default" /usr/local/etc/avrdude.conf.default /opt/homebrew/etc/avrdude.conf.default; do
    if [ -f "$conf" ] && "$AVRDUDE_BIN" -C "$conf" -c '?' >/dev/null 2>&1; then
      export AVRDUDE_CONF="$conf"; break
    fi
  done
fi

exec python3 bleep_app.py
