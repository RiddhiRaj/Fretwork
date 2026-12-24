#!/usr/bin/env bash
# Verify yabridgectl paths, quoting and isolation without a system Wine prefix.
set -euo pipefail
umask 077
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
export HOME="$temp/user"
export FRETWORK_PLUGIN_HOME="$temp/My studio"
export WINELOADER="$temp/bin/wine"
tool=$1
managed="$FRETWORK_PLUGIN_HOME/bridge/.local/share/yabridge"
mkdir -p "$managed" "$temp/bin" "$HOME/.wine"
echo original > "$HOME/.wine/system.reg"
cat > "$WINELOADER" <<'WINE'
#!/usr/bin/env bash
set -eu
if [[ "$1" == --version ]]; then echo test-wine; exit; fi
[[ $WINEPREFIX == "$FRETWORK_PLUGIN_HOME/wine" && $1 == wineboot.exe ]]
mkdir -p "$WINEPREFIX/drive_c/Program Files/Common Files/VST3" "$WINEPREFIX/drive_c/windows"
echo boot >> "$WINEPREFIX/boots"
# Simulate wineserver saving the registry after wineboot returns.
(sleep 0.4; echo test-prefix > "$WINEPREFIX/system.reg") </dev/null >/dev/null 2>&1 &
WINE
cat > "$managed/yabridgectl" <<'CTL'
#!/usr/bin/env bash
set -eu
[[ $HOME == "$FRETWORK_PLUGIN_HOME/bridge" ]]
[[ $XDG_CONFIG_HOME == "$HOME/.config" ]]
[[ $XDG_DATA_HOME == "$HOME/.local/share" ]]
[[ $WINEPREFIX == "$FRETWORK_PLUGIN_HOME/wine" ]]
case $1 in
    add) echo "$2" >> "$HOME/folders" ;;
    list) if [[ -f "$HOME/folders" ]]; then cat "$HOME/folders"; fi ;;
    status) echo "Ready" ;;
    sync)
        [[ -s "$WINEPREFIX/system.reg" && -d "$WINEPREFIX/drive_c/windows" ]]
        echo "sync" >> "$HOME/syncs" ;;
    *) exit 1 ;;
esac
CTL
chmod 700 "$WINELOADER" "$managed/yabridgectl"
"$tool" --status | grep -Fq 'Ready'
"$tool" --defaults
"$tool" --defaults
custom="$temp/vendor's VSTs"
mkdir "$custom"
"$tool" --add "$custom"
"$tool" --sync
test "$(wc -l < "$FRETWORK_PLUGIN_HOME/bridge/folders")" == 2
test "$(wc -l < "$FRETWORK_PLUGIN_HOME/bridge/syncs")" == 4
test "$(wc -l < "$FRETWORK_PLUGIN_HOME/wine/boots")" == 1
grep -Fxq "$custom" "$FRETWORK_PLUGIN_HOME/bridge/folders"
grep -Fxq original "$HOME/.wine/system.reg"
test ! -e "$HOME/.vst3"
echo "Delayed registry save, prefix reuse, sync and custom folders passed."
