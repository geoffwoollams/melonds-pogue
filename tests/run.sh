#!/bin/bash
# Tests dist/melonds-pogue with small games of its own (tests/images.py): no real games, no window to see, no sound. About a minute.
# usage: tests/run.sh    SLOWER=N gives everything N times as long. What it made stays in build/tests/ to look at.
cd "$(dirname "$0")/.." || exit 1
work=$PWD/build/${WORK:-tests} program=${MELONDS_POGUE:-$PWD/dist/melonds-pogue} slower=${SLOWER:-1} failed=0 passed=0
rm -rf "$work"; mkdir -p "$work/games"
# no way to the real desktop, its D-Bus or its speakers, whatever a driver tries; nor to a real controller, only the scripts' own
export XDG_RUNTIME_DIR=$work/run; mkdir -m 700 "$XDG_RUNTIME_DIR"
export WAYLAND_DISPLAY=/nonexistent DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent PIPEWIRE_REMOTE=none PULSE_SERVER=unix:/nonexistent ALSA_CONFIG_PATH=/nonexistent
unset DISPLAY XAUTHORITY LANGUAGE LC_ALL LC_MESSAGES; export LANG=C.UTF-8
export SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0xffff/0xffff LP_NUM_THREADS=2
# the processor draws, not a graphics card: what this program would choose isn't there
export LIBGL_ALWAYS_SOFTWARE=1 __EGL_VENDOR_LIBRARY_FILENAMES=${__EGL_VENDOR_LIBRARY_FILENAMES:-/usr/share/glvnd/egl_vendor.d/50_mesa.json} __GLX_VENDOR_LIBRARY_NAME=mesa
export MELONDS_POGUE_PCI=$work/no-cards; mkdir "$MELONDS_POGUE_PCI"
# in a network of its own, so that no copy hears a real one
if [ -z "${ALONE:-}" ] && unshare -rn true 2> /dev/null; then ALONE=1 exec unshare -rn bash -c 'ip link set lo up; exec "$0" "$@"' "$0" "$@"; fi
python3 tests/images.py "$work/games"
before=$(cd "$work/games" && find . | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAILED: $1"; }
is() { [ "$2" = "$3" ] && ok || bad "$1: $2, not $3"; }
json() { python3 -I -c 'import json, sys
d = json.load(open(sys.argv[1]))
print(eval(sys.argv[2]))' "$1" "$2" 2>&1 | tail -1; }
# every start of the program goes by here: a signal that the test doesn't expect fails it all, also from a copy in the background
ended() { # NAME STATUS [EXPECTED]
    [ "$2" -le 128 ] || [ "$2" = "${3:-}" ] || echo "$1: ended by signal $(($2 - 128))" >> "$work/signals"
}
: > "$work/signals"
info() { # PATH EXPRESSION EXPECTED
    timeout $((30 * slower)) "$program" info "$work/games/$1" --icons "$work/icons" > "$work/info.json" 2> /dev/null
    ended "info $1" $?
    is "info $1: $2" "$(json "$work/info.json" "$2")" "$3"
}
wrong=$(python3 -I tests/words.py) && ok || bad "its own words: $wrong"
info "Test Game.nds" 'd[0]["name"], d[0]["id"], d[0]["region"], d[0]["homebrew"], len(d)' "('Test Game: The Second Line', 'TSTE', 'USA', False, 1)"
info "Test Game.nds" 'sorted(d[0]["names"].items())' "[('de', 'Prüfspiel'), ('en', 'Test Game: The Second Line'), ('es', 'Juego'), ('fr', \"Jeu d'essai\"), ('ja', 'テスト')]"
is "the icon" "$(python3 -I -c 'import struct, sys
print(struct.unpack(">II", open(sys.argv[1], "rb").read()[16:24]))' "$work/icons/TSTE.png" 2>&1 | tail -1)" "(32, 32)"
info flash.nds 'd[0]["region"]' Europe
info packed.zip 'd[0]["id"], d[0]["path"].split("/")[-1]' "('TSTE', 'packed.zip')"
[ ! -e "$work/games/packed.7z" ] || info packed.7z 'd[0]["id"]' TSTE
info changed.nds 'd[0]["id"]' TSTE
# packed in any way it is the same game, and only its beginning is unpacked to see that
for each in "Test Game" homebrew; do
    said='{k: d[0][k] for k in ("name", "id", "region", "names", "homebrew")}, open(d[0]["icon"], "rb").read()'
    of="ways/Test Game.nds" ways="deflate.zip stored.zip lzma2.7z lzma.7z ppmd.7z filter.7z copy.7z late/deflate.zip late/lzma2.7z"
    [ "$each" = "Test Game" ] || { of=homebrew/homebrew.nds ways="own.zip own.7z"; }
    "$program" info "$work/games/$of" --icons "$work/icons" > "$work/info.json" 2> /dev/null; ended "info $of" $?
    right=$(json "$work/info.json" "$said")
    [[ $right == *PNG* ]] && ok || bad "info $of: $right"
    for way in $ways; do [[ $way == *.7z && ! -e $work/games/ways/$way ]] || info "ways/$way" "$said" "$right"; done
done
info both.nds 'd[0]["id"]' BTHE
info homebrew.nds 'd[0]["homebrew"], d[0]["id"].rsplit("-", 1)[0]' "(True, 'test-game-the-second-line')"
info sub 'd[0]["name"]' "No Name"
info . 'len(d) >= 8, {x["system"] for x in d}' "(True, {'nds'})"
mkdir -p "$work/nothing"; info ../nothing 'd' "[]"
for each in dsi.nds:dsi-only cut.nds:damaged empty.nds:damaged noise.nds:damaged wild.nds:damaged text.txt:damaged noise.zip:damaged \
    noise.7z:damaged two.zip:several-games none.zip:not-ds cut.zip:damaged nothing.nds:missing; do
    info "odd/${each%:*}" 'd["error"]["code"]' "${each#*:}"
done
"$program" settings > "$work/settings.json"; ended settings $?; is settings "$(json "$work/settings.json" 'all("default" in x for x in d)')" True
"$program" controllers > "$work/controllers.json" 2> /dev/null; ended controllers $?; is controllers "$(json "$work/controllers.json" 'type(d).__name__')" list
"$program" update now 2> /dev/null; is "update takes nothing else" $? 2
mkdir -p "$work/pogue/a/runtime"; cp "$program" "$work/pogue/a/runtime/melonds-pogue"
is "Pogue's own copy" "$("$work/pogue/a/runtime/melonds-pogue" update 2>&1; echo $?)" "melonds-pogue: this one belongs to Pogue, which updates it
1"
"$program" nonsense 2> /dev/null; is "a command that isn't one" $? 2
"$program" launch 2> /dev/null; is "launch without a game" $? 2

# play NAME PATH EXPECTED-STATUS [OPTION...] < SCRIPT, whose @ is the test's own folder
play() {
    local name=$1 path=$2 status=$3; shift 3
    local dir=$work/$name; mkdir -p "$dir"; sed "s#@#$dir/#g" > "$dir/script"
    env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME="$dir" MELONDS_POGUE_DATA="${DATA:-$dir/data}" \
        MELONDS_POGUE_SCRIPT="$dir/script" timeout -k 5 $((${LIMIT:-60} * slower)) "$program" launch "$path" --windowed "$@" > "$dir/out" 2> "$dir/err"
    local got=$?
    ended "$name" $got "$status"; is "$name: exit status" $got "$status"
    [ $got = "$status" ]
}
code() { is "$1: code" "$(json "$work/$1/out" 'd["error"]["code"]')" "$2"; }
log() { grep -q "$2" "$work/$1/data/log.txt" && ok || bad "$1: no \"$2\" in log.txt"; }
colour() { python3 -I tests/colour.py "$@" 2> /dev/null || echo -1 -1 -1; }
sees() { # TEST/PICTURE ACROSS DOWN RED GREEN BLUE, each - for any
    local got want i=0 good=1; read -r -a got <<< "$(colour "$work/$1.png" "$2" "$3")"
    for want in "$4" "$5" "$6"; do
        [ "$want" = - ] || { [ $((got[i] - want)) -le 9 ] && [ $((got[i] - want)) -ge -9 ] || good=0; }
        i=$((i + 1))
    done
    [ $good = 1 ] && ok || bad "$1 at $2 $3 is ${got[*]}, not $4 $5 $6"
}
size() { python3 -I -c 'import struct, sys; print(*struct.unpack(">II", open(sys.argv[1], "rb").read()[16:24]))' "$1" 2>&1 | tail -1; }
part() { echo "$passed $failed" > "$work/$1.count"; }
game="$work/games/Test Game.nds"
# five bits of colour become eight: what the test game shows after A was pressed that often, with 8 more each time
red() { echo $(($1 * 255 / 31)); }

whole() { # RENDERER
    local renderer=$1
    play $renderer "$game" 0 --title "A Game" --set renderer=$renderer --set resolution=$([ $renderer = opengl ] && echo 2 || echo auto) <<'S'
60 press a 4
75 press a 4
90 shot @1.png
91 save 3
100 hold b
105 shot @2.png
106 release b
110 pen down 200 50
120 shot @3.png
121 pen move 20 100
130 shot @4.png
131 pen move 9999 9999
140 shot @5.png
141 pen up
150 shot @6.png
160 press a 4
170 shot @7.png
171 load 3
175 shot @8.png
200 quit
S
    sees $renderer/1 0.5 0.25 "$(red 2)" 0 -
    sees $renderer/1 0.5 0.75 - 0 0
    sees $renderer/2 0.5 0.75 - 0 "$(red 2)"
    sees $renderer/3 0.5 0.75 "$(red 25)" 255 0
    sees $renderer/4 0.5 0.75 "$(red 2)" 255 0
    sees $renderer/5 0.5 0.75 255 255 0
    sees $renderer/6 0.5 0.75 - 0 0
    sees $renderer/7 0.5 0.25 "$(red 3)" 0 -
    # nothing else is drawn into the game's picture
    is "$renderer: colours in both screens" "$(colour "$work/$renderer/6.png" 0.01 0.01 0.98 0.48) $(colour "$work/$renderer/6.png" 0.01 0.52 0.98 0.98)" "1 1"
    sees $renderer/8 0.5 0.25 "$(red 2)" 0 -
    # a state doesn't bring back an older save
    is "$renderer: the save" "$(od -An -tu1 -j16 -N1 "$work/$renderer/data/saves/TSTE/game.sav" | tr -d ' ')" 24
    is "$renderer: its size" "$(stat -c %s "$work/$renderer/data/saves/TSTE/game.sav")" 65536
    [ -s "$work/$renderer/data/states/TSTE/slot3.state" ] && ok || bad "$renderer: no state's file"
    # and it is there the next time
    DATA=$work/$renderer/data play $renderer-again "$game" 0 --set renderer=$renderer <<< "40 shot @1.png
41 quit"
    sees $renderer-again/1 0.5 0.25 "$(red 3)" 0 -
    part "$2"
}
{ passed=0 failed=0; whole opengl 11; } > "$work/11.log" 2>&1 &
{ passed=0 failed=0
play saves "$game" 0 <<< "60 press a 4
130 quit"
MELONDS_POGUE_DATA=$work/saves/data "$program" saves "$game" > "$work/saves.json"; ended saves $?
is saves "$(json "$work/saves.json" d)" "{'saves': ['saves/TSTE/game.sav'], 'shared': False}"
whole software 1; } > "$work/1.log" 2>&1 &

{ passed=0 failed=0
# each kind of memory in a cartridge, by the commands the game gives it
for each in flash:FLSP:3:262144:1048576 small:SMLJ:1:512:512; do
    IFS=: read -r name id _ least most <<< "$each"
    DATA=$work/kind-$name/data play "kind-$name" "$work/games/$name.nds" 0 <<< "60 press a 4
120 quit"
    DATA=$work/kind-$name/data play "kind-$name-2" "$work/games/$name.nds" 0 <<< "60 press a 4
120 shot @1.png
121 term"
    sees "kind-$name-2/1" 0.5 0.25 "$(red 2)" 0 -
    size=$(stat -c %s "$work/kind-$name/data/saves/$id/game.sav" 2> /dev/null || echo 0)
    [ "$size" -ge "$least" ] && [ "$size" -le "$most" ] && ok || bad "kind-$name: a save of $size bytes"
done
log kind-small "told to end"
for each in packed.zip packed.7z changed.nds both.nds homebrew.nds; do
    [ -e "$work/games/$each" ] || continue
    play "file-${each%.*}-${each##*.}" "$work/games/$each" 0 <<< "50 hold a
60 shot @1.png
61 quit"
    sees "file-${each%.*}-${each##*.}/1" 0.5 0.75 - 0 "$(red 1)"
done
part 2; } > "$work/2.log" 2>&1 &

{ passed=0 failed=0
# where the screens go: the lower one is blue while B and A are held
play layouts "$game" 0 --set screen_gap=0 --set main_screen=top <<'S'
30 hold a
30 hold b
30 hold start
40 screens above
45 shot @above.png
46 screens beside
50 shot @beside.png
51 swap
55 shot @swapped.png
56 screens large
60 shot @large.png
61 swap
65 shot @larger.png
66 size 900 400
70 screens auto
75 shot @wide.png
76 size 400 900
80 shot @high.png
81 lid closed
120 save 1
121 lid open
150 shot @open.png
160 press l3
165 shot @button.png
170 report
180 screens windows
190 shot @none.png
200 quit
S
low="- 0 $(red 11)" top="0 0 -"
sees layouts/above 0.5 0.75 $low; sees layouts/above 0.5 0.25 $top
sees layouts/beside 0.75 0.5 $low; sees layouts/beside 0.25 0.5 $top
sees layouts/swapped 0.25 0.5 $low; sees layouts/swapped 0.75 0.5 $top
sees layouts/large 0.4 0.4 $low; sees layouts/larger 0.4 0.4 $top
sees layouts/wide 0.75 0.5 $low; sees layouts/high 0.5 0.75 $low; sees layouts/open 0.5 0.75 $low; sees layouts/button 0.5 0.25 $low
is "kept for the next time" "$(cat "$work/layouts/data/screens")" "windows bottom"
play gap "$game" 0 --set screens=above --set screen_gap=100 <<< "30 hold a
40 shot @1.png
41 quit"
sees gap/1 0.5 0.5 0 0 0; is "a gap's size" "$(python3 -I -c 'print(round(int("'"$(size "$work/gap/1.png" | cut -d' ' -f2)"'") / int("'"$(size "$work/gap/1.png" | cut -d' ' -f1)"'") * 256 / 4))')" 121
play menu "$game" 0 --title "A Game" <<'S'
50 menu
70 window @menu.png
80 press b 4
110 hold rx 1
130 release rx
131 hold r2 1
140 shot @pen.png
141 window @ring.png
150 press l2 10
160 quit
S
sees menu/pen 0.5 0.75 - 255 0
# the volume is kept, whether the game is ended in the menu or the menu is closed first
volume() { cat "$work/volume-1/data/volume" 2> /dev/null || echo 100; }
play volume-1 "$game" 0 <<< "20 menu
60 press up 3
80 press up 3
100 press up 3
120 press left 3
140 press left 3
170 quit"
lower=$(volume); [ "$lower" -lt 100 ] && ok || bad "the volume, ended in the menu: $lower"
DATA=$work/volume-1/data play volume-2 "$game" 0 <<< "20 menu
60 press up 3
80 press up 3
100 press up 3
120 press right 3
140 press a 3
220 shot @later.png
221 quit"
# (written when the menu closed, not at the end)
[ "$work/volume-1/data/volume" -ot "$work/volume-2/later.png" ] && ok || bad "the volume isn't written before the game ends"
[ "$(volume)" -gt "$lower" ] && ok || bad "the volume, with the menu closed: $(volume), not more than $lower"
part 3; } > "$work/3.log" 2>&1 &

{ passed=0 failed=0
{ play crash "$game" 139 <<< "10 crash"; } 2> /dev/null # (bash would tell of it)
code crash crashed
# a fault the recompiler has nothing to do with goes on to this program's handler and ends the game, rather than coming back for ever
for each in sent wild thread; do
    { LIMIT=20 play crash/$each "$game" 139 --set recompiler=on <<< "10 crash $each"; } 2> /dev/null
    code crash/$each crashed; log crash/$each "^error crashed: signal 11 SIGSEGV at "
done
play dsi "$work/games/odd/dsi.nds" 1 <<< "1 quit"; code dsi dsi-only
play cut "$work/games/odd/cut.nds" 1 <<< "1 quit"; code cut damaged
for each in deflate.zip lzma2.7z; do
    [ ! -e "$work/games/ways/late/$each" ] || { play late-$each "$work/games/ways/late/$each" 1 <<< "1 quit"; code late-$each damaged; }
done
# what is put into a game's program stays inside its file, also at its end: the C library looks for it, where it can
checks=$(find /usr/lib/x86_64-linux-gnu /usr/lib64 /usr/lib -maxdepth 1 -name libc_malloc_debug.so.0 2> /dev/null | head -1)
for each in protected driver room; do
    LD_PRELOAD=$checks GLIBC_TUNABLES=glibc.malloc.check=3 play end-$each "$work/games/end/$each.nds" 0 <<< "10 quit"
done
play end-outside "$work/games/end/outside.nds" 0 <<< "20 save 1
30 load 1
40 quit"
log end-outside "^state 1: saved"; log end-outside "^state 1: loaded"
[ -n "$checks" ] || echo "no libc_malloc_debug here: the C library doesn't look for writing outside of a game"
log end-driver "no room for a DLDI driver"; log end-room "existing driver is: no driver"
play none "$work/games/none.nds" 1 <<< "1 quit"; code none missing
play several "$work/games" 1 <<< "1 quit"; code several several-games
play setting "$game" 1 --set resolution=99 <<< "1 quit"; code setting bad-setting
play setting2 "$game" 1 --set nothing=1 <<< "1 quit"; code setting2 bad-setting
play birthday "$game" 1 --set birthday=02-30 <<< "1 quit"; code birthday bad-setting
play player "$game" 1 --player keyboard=9 <<< "1 quit"; code player bad-player
play settings "$game" 0 --set birthday=02-29 --set player_name="A Name Of Many Letters" --set language=ja --set wireless=off <<< "5 quit"
DATA=/proc/nothing play folder "$game" 1 <<< "1 quit"; code folder data-folder
play option "$game" 2 --nonsense x <<< "1 quit"
mkdir -p "$work/window"
env SDL_VIDEO_DRIVER=nonsense MELONDS_POGUE_DATA="$work/window/data" timeout $((20 * slower)) "$program" launch "$game" > "$work/window/out" 2> /dev/null
is "window: exit status" $? 1; code window no-window
# the same game twice, with the same save
DATA=$work/twice play twice-1 "$game" 0 <<< "200 quit" &
for ((i = 0; i < 300 * slower; i++)); do grep -qs "^started" "$work/twice/log.txt" && break; sleep 0.1; done
DATA=$work/twice play twice-2 "$game" 1 <<< "1 quit"; code twice-2 already-running
wait $! && ok || bad "twice-1 ended wrongly"
# files of the player's that are broken
mkdir -p "$work/broken/data/saves/TSTE" "$work/broken/data/states/TSTE"
: > "$work/broken/data/saves/TSTE/game.sav"; echo x > "$work/broken/data/states/TSTE/slot1.state"
head -c 200000 /dev/urandom > "$work/broken/data/states/TSTE/slot2.state"; echo nonsense > "$work/broken/data/screens"
mkdir -p "$work/broken/data/states/TSTE/slot5.state/in-the-way"
play broken "$game" 0 <<< "10 save 4
11 save 5
20 load 1
21 load 2
22 load 3
60 press a 4
80 shot @1.png
81 quit"
[ -f "$work/broken/data/saves/TSTE/game.sav.damaged" ] && ok || bad "a broken save is kept"
log broken "^state 4: saved"; log broken "^state 5: error not saved"
sees broken/1 0.5 0.25 "$(red 1)" 0 -
# states that are cut short or changed: they are refused, and the game goes on
python3 -I tests/broken_states.py "$work/broken/data/states/TSTE/slot4.state" "$work/states/data/states/TSTE"
play states "$game" 0 <<< "$(for i in {1..5}; do echo "$((i * 12)) load $i"; done; echo 80 quit)"
is "broken states that were loaded" "$(grep -c ": loaded" "$work/states/data/log.txt")" 0
part 4; } > "$work/4.log" 2>&1 &
wait

# The main thread gets stuck, and the game is told to end: it has to be gone in MOST milliseconds, counted from the signal, or
# from the "hang" in the log where the script does what the player does. The save is written a second after "press a", or not at all
# stuck NAME MOST term|script [OPTION...] < SCRIPT
stuck() {
    local name=$1 most=$2 how=$3 dir=$work/$1; shift 3
    mkdir -p "$dir"; cat > "$dir/script"
    env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME="$dir" MELONDS_POGUE_DATA="$dir/data" \
        MELONDS_POGUE_SCRIPT="$dir/script" "$program" launch "$game" --windowed "$@" > "$dir/out" 2> "$dir/err" &
    local pid=$! start took got
    for ((i = 0; i < 600 * slower; i++)); do grep -qs "^hang" "$dir/data/log.txt" && break; sleep 0.05; done
    if [ "$how" = term ]; then sleep 0.5; start=${EPOCHREALTIME/./}; kill -TERM $pid; else start=${EPOCHREALTIME/./}; fi
    while kill -0 $pid 2> /dev/null; do [ $(((${EPOCHREALTIME/./} - start) / 1000)) -lt $((30000 * slower)) ] || kill -9 $pid; sleep 0.02; done
    wait $pid; got=$?; ended "$name" $got; took=$(((${EPOCHREALTIME/./} - start) / 1000))
    echo "$name: gone after $took ms" >> "$work/times"
    [ $got = 0 ] && [ $took -lt $((most * slower)) ] && ok || bad "$name: exit status $got after $took ms"
}
unwritten() { [ ! -e "$work/$1/data/saves/TSTE/game.sav" ] && ok || bad "$1: a save in the middle of being made was written"; }
written() { # (on a slow disk it is there a moment after the program has gone)
    for ((i = 0; i < 100 * slower; i++)); do [ -s "$work/$1/data/saves/TSTE/game.sav" ] && break; sleep 0.1; done
    is "$1: the save" "$(od -An -tu1 -j16 -N1 "$work/$1/data/saves/TSTE/game.sav" 2> /dev/null | tr -d ' ')" 8; }
{ passed=0 failed=0
stuck healthy 1500 term <<< "50 press a 4
150 hang picture 1"; written healthy
stuck frame 3000 term <<< "50 press a 4
150 hang frame"; written frame; log frame "ended by force"
stuck saving 3000 term <<< "50 press a 4
60 hang frame"; unwritten saving
stuck picture 3000 term <<< "50 hang picture"
stuck draw 3000 term <<< "50 hang draw"
stuck sound 3500 term <<< "50 hang sound"
part 5; } > "$work/5.log" 2>&1 &
{ passed=0 failed=0
stuck ending 3000 script <<< "50 hang end
51 quit"
# the disk doesn't answer the thread that writes the save
stuck disk 3500 term <<< "40 hang disk
50 press a 4"; written disk
stuck close 4500 script <<< "50 later 1 close
50 hang frame"
stuck button 4500 script <<< "50 later 1 button
50 hang frame"
part 6; } > "$work/6.log" 2>&1 &
{ passed=0 failed=0
stuck driver 4500 script <<< "50 later 1 button
50 hang picture"
stuck draw-close 4500 script <<< "50 later 1 close
50 hang draw"
stuck draw-button 4500 script <<< "50 later 1 button
50 hang draw"
# this opens the menu if the game is only held up, so it ends one that is frozen for ten seconds
stuck keys 13500 script <<< "50 later 1 keys
50 hang frame"
part 7; } > "$work/7.log" 2>&1 &

# Several copies share the controllers: three of one model and the keyboard, all used at the same time
model=ff00c23affff0000ffff000000007601
{ passed=0 failed=0
share() { # NAME WHAT-IS-HELD [OPTION...]
    local name=$1 want=$2 got; shift 2
    play "$name" "$game" 0 --set wireless=off "$@" <<'S'
pads 3 alike
20 hold 1:b
20 hold 2:a
20 hold 3:y
20 keydown F
26 held
27 release 1:b
27 release 2:a
27 release 3:y
27 keyup F
30 shake
40 hold 2:select
40 hold 2:a
50 held
51 release 2:select
51 release 2:a
60 press 2:a
80 held
90 quit
S
    got=$(sed -n 's/^held: \([0-9a-f]*\), pen [^,]*, \(.\).*/\1\2/p' "$work/$name/data/log.txt" | tr '\n' ' ')
    is "$name" "$got" "$want "
}
shakes() { is "$1: shakes" "$(sed -n 's/^script: rumble [1-9].* of //p' "$work/$1/data/log.txt" | sort -u | tr '\n' ' ')" "$2"; }
share all "c03g 0m 0g"; shakes all "1 2 3 "
share first "2g 0g 0g" --only-players --player $model=1; shakes first "1 "
share next "1g 0m 0g" --only-players --player "$model#2=1"; shakes next "2 "
share keyboard "400g 0g 0g" --only-players --player keyboard=1; shakes keyboard ""
share nobody "0g 0g 0g" --only-players; shakes nobody ""
part 8; } > "$work/8.log" 2>&1 &

# In a window of another program, on an X11 display that nobody sees
{ passed=0 failed=0
if ! command -v xvfb-run > /dev/null; then echo "no xvfb-run here: a part of a screen isn't tested"
else
    mkdir "$work/part"
    env SDL_VIDEO_DRIVER=x11 xvfb-run -a -s "-screen 0 1920x1080x24" python3 -I tests/part.py "$program" "$game" "$work/part" "$slower" > "$work/part/said" 2>&1
    grep -v '^[0-9]* [0-9]*$' "$work/part/said"
    read -r passed failed <<< "$(tail -n 1 "$work/part/said")"
    [[ $passed$failed =~ ^[0-9]+$ ]] || passed=0 failed=1
fi
part 9; } > "$work/9.log" 2>&1 &
wait

# Copies that find each other, whatever strangers send: names that differ, and nothing crashes
{ passed=0 failed=0
if [ -z "${ALONE:-}" ]; then echo "no network namespaces here: strangers aren't tested"
else
    # rooms NAME FRAMES: three copies that start one after the other
    rooms() {
        local each=() i
        for i in 1 2 3; do play "$1-$i" "$game" 0 --set player_name=Sam <<< "$(($2 + i * 20)) report
$(($2 + 20 + i * 20)) quit" & each+=($!); sleep 0.6; done
        for i in 1 2 3; do wait "${each[i - 1]}" && ok || bad "$1-$i ended wrongly"; done
    }
    rooms quiet 200
    is "names" "$(sed -n 's/^game: .* player //p' "$work"/quiet-*/data/log.txt | sort | tr '\n' ,)" "Sam,Sam 2,Sam 3,"
    log quiet-3 "wireless: found"
    python3 -I tests/stranger.py $((9 * slower)) > "$work/stranger" 2>&1 & stranger=$!
    rooms strange 400; wait $stranger
    grep -q "[1-9][0-9]* greetings heard" "$work/stranger" && ok || bad "the stranger heard nothing: $(cat "$work/stranger")"
    for i in 1 2 3; do log strange-$i "^report"; log strange-$i "^ended"; done
fi
part 10; } > "$work/10.log" 2>&1 &
{ passed=0 failed=0
# one of two copies is stopped for longer than the other waits for it, and carries on
alone() { # NAME, and a script: the program itself is $!
    local dir=$work/$1; mkdir -p "$dir"; cat > "$dir/script"
    env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME="$dir" MELONDS_POGUE_DATA="$dir/data" MELONDS_POGUE_SCRIPT="$dir/script" \
        "$program" launch "$game" --windowed > "$dir/out" 2> "$dir/err" &
}
alone stopped <<< "480 report
481 quit"; stopped=$!
alone waiting <<< "1100 quit"; waiting=$!
for ((i = 0; i < 60 * slower; ++i)); do
    grep -qs "^started" "$work/stopped/data/log.txt" && grep -qs "^started" "$work/waiting/data/log.txt" && break; sleep 0.5
done
sleep 1; kill -STOP $stopped; sleep 7; kill -CONT $stopped
for each in stopped waiting; do
    wait ${!each}; got=$?; ended $each $got; is "$each: exit status" $got 0
done
log stopped "^carried on after [6-9] seconds"
id=$(sed -n 's/^wireless: \(.*\) is gone: nothing was heard of it/\1/p' "$work/waiting/data/log.txt" | head -1)
is "waiting: found the other again" "$([ -n "$id" ] && grep -c "^wireless: found $id" "$work/waiting/data/log.txt")" 2
part 12; } > "$work/12.log" 2>&1 &
{ passed=0 failed=0
# somebody repeats the copies' greetings as if they were its own, from before the second one starts: they find each other all the same
if [ -z "${ALONE:-}" ]; then echo "no network namespaces here: a repeated greeting isn't tested"
else
    # (in a network apart from the other copies: the one who repeats needs the last port, and only these two should be heard)
    unshare -rn bash -c 'ip link set lo up; "$0" $1 > "$2/taker" 2>&1 & taker=$!
        start() {
            mkdir -p "$2/$3"; printf "%s" "$4" > "$2/$3/script"
            env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy HOME="$2/$3" MELONDS_POGUE_DATA="$2/$3/data" MELONDS_POGUE_SCRIPT="$2/$3/script" \
                timeout $((60 * $5)) "$1" launch "$6" --windowed --set player_name=Sam > "$2/$3/out" 2> "$2/$3/err"
            echo $? > "$2/$3/status"
        }
        start "$3" "$2" taken-1 "600 report
601 quit" $5 "$4" & first=$!
        sleep 2
        start "$3" "$2" taken-2 "240 report
241 quit" $5 "$4"
        wait $first; kill $taker; wait $taker' "$PWD/tests/taker.py" $((60 * slower)) "$work" "$program" "$game" "$slower"
    for n in 1 2; do
        got=$(cat "$work/taken-$n/status"); ended taken-$n $got; is "taken-$n: exit status" $got 0
    done
    grep -q "greetings heard, of 2 ports" "$work/taker" && ok || bad "nobody repeated a greeting: $(tail -n 1 "$work/taker")"
    # (there and back is measured only with one who answers)
    got=$(sed -n 's/^wireless: .*, \([0-9]*\) others, \([0-9.]*\) ms there.*/\1 \2/p' "$work/taken-2/data/log.txt")
    [[ $got == "1 "* && $got != "1 0.00" ]] && ok || bad "taken-2 met: ${got:-nobody} (others, milliseconds)"
    for n in 1 2; do is "taken-$n: found others" "$(grep -c "^wireless: found" "$work/taken-$n/data/log.txt")" 1; done
    # the second has ended by then, and nobody is taken for it
    grep -q "^wireless: .*, 0 others" "$work/taken-1/data/log.txt" && ok || bad "taken-1: somebody is there in place of one that ended"
fi
part 14; } > "$work/14.log" 2>&1 &
{ passed=0 failed=0
# On a Wayland desktop where libdecor draws the window's frame, that nobody sees: the window's first event is read by another thread
# before libdecor looks for it, and the window opens all the same
vulkan=$(ls /usr/share/vulkan/icd.d/lvp_icd*.json 2> /dev/null | head -1) dir=$work/late
if ! command -v gamescope > /dev/null || [ -z "$vulkan" ]; then echo "no gamescope with software Vulkan here: a late libdecor isn't tested"
elif ! cc -shared -fPIC tests/late.c -o "$work/late.so" -ldl; then bad "tests/late.c doesn't compile"
else
    mkdir -p "$dir"; mkdir -m 700 "$dir/run"; echo "60 quit" > "$dir/script"
    # gamescope ends with a status of its own, and wants a folder of its own for X11's sockets
    printf '#!/bin/bash\n"$@" > "%s/out" 2> "%s/err"\necho $? > "%s/status"\n' "$dir" "$dir" "$dir" > "$dir/start"; chmod +x "$dir/start"
    env -u WAYLAND_DISPLAY XDG_RUNTIME_DIR="$dir/run" HOME="$dir" VK_DRIVER_FILES="$vulkan" timeout -k 5 $((40 * slower)) \
        unshare -rm bash -c 'mkdir -p /tmp/.X11-unix; mount -t tmpfs -o mode=1777 none /tmp/.X11-unix; exec "$@"' x \
        gamescope --backend headless -W 1280 -H 800 -w 1280 -h 800 --expose-wayland -- "$dir/start" \
        env -u DISPLAY SDL_VIDEO_DRIVER=wayland SDL_AUDIO_DRIVER=dummy MELONDS_POGUE_DATA="$dir/data" MELONDS_POGUE_SCRIPT="$dir/script" \
        LATE_FILE="$dir/late" timeout -k 5 $((20 * slower)) env LD_PRELOAD="$work/late.so" "$program" launch "$game" --windowed > "$dir/gamescope.log" 2>&1
    got=$(cat "$dir/status" 2> /dev/null || echo 1)
    ended late $got; is "late: exit status" $got 0
    log late "^graphics: .*, wayland$"; log late "^ended"
    [ -s "$dir/late" ] && ok || bad "late: nothing was late"
fi
part 13; } > "$work/13.log" 2>&1 &
{ passed=0 failed=0
# a game that was just ended starts again at once, though the disk isn't done with what it saved last
if cc -shared -fPIC tests/slow.c -o "$work/slow.so"; then
    export SLOW_UNTIL=$work/slow-now
    LD_PRELOAD=$work/slow.so DATA=$work/slow play slow-1 "$game" 0 <<< "60 press a 4
70 quit"
    log2() { grep -q "$2" "$work/$1" && ok || bad "$1: no \"$2\""; }
    log2 slow/log.txt "ended by force"
    [ ! -e "$work/slow/saves/TSTE/game.sav" ] && ok || bad "slow-1: the disk wasn't slow"
    (sleep 2; touch "$SLOW_UNTIL") &
    LD_PRELOAD=$work/slow.so DATA=$work/slow play slow-2 "$game" 0 <<< "60 press a 4
120 shot @1.png
121 quit"
    log2 slow/log.txt "^the game was still ending"
    sees slow-2/1 0.5 0.25 "$(red 2)" 0 -
    # a state is written while the game goes on, and whatever needs it waits for it
    export SLOW_UNTIL=$work/slow-state-now SLOW_FILE=/slot
    (for ((i = 0; i < 600 * slower; i++)); do [ "$(grep -cs "^report" "$work/slow-state/data/log.txt")" = 2 ] && break; sleep 0.05; done; touch "$SLOW_UNTIL") &
    LD_PRELOAD=$work/slow.so play slow-state "$game" 0 <<< "29 report
30 save 1
60 report
61 load 1
70 save 2
70 quit"
    is "slow-state: in this order" "$(sed -n 's/^\(report\|state [0-9]*: [a-z]*\).*/\1/p' "$work/slow-state/data/log.txt" | tr '\n' ',')" \
        "report,report,state 1: saved,state 1: loaded,state 2: saved,"
    [ -s "$work/slow-state/data/states/TSTE/slot2.state" ] && ok || bad "slow-state: quitting lost a state"
    # also for longer than a stuck game has to end
    export SLOW_UNTIL=$work/slow-quit-now
    (for ((i = 0; i < 600 * slower; i++)); do grep -qs "^ended" "$work/slow-quit/data/log.txt" && break; sleep 0.05; done; sleep 3; touch "$SLOW_UNTIL") &
    LD_PRELOAD=$work/slow.so play slow-quit "$game" 0 <<< "30 save 1
31 quit"
    log slow-quit "^state 1: saved"
    [ -s "$work/slow-quit/data/states/TSTE/slot1.state" ] && ok || bad "slow-quit: quitting lost a state"
    # and if it is told to end, for some seconds; a game that is stuck too
    for each in term stuck; do
        export SLOW_UNTIL=$work/slow-$each-now
        (for ((i = 0; i < 600 * slower; i++)); do grep -qs "^told to end\|^hang" "$work/slow-$each/data/log.txt" && break; sleep 0.05; done; sleep 3.5; touch "$SLOW_UNTIL") &
        [ $each = term ] && what="31 term" || what="31 hang frame"
        [ $each = term ] || (for ((i = 0; i < 600 * slower; i++)); do grep -qs "^hang" "$work/slow-$each/data/log.txt" && break; sleep 0.05; done; pkill -TERM -f "^$program launch .*--title slow-$each") &
        LD_PRELOAD=$work/slow.so play slow-$each "$game" 0 --title slow-$each <<< "30 save 1
$what"
        [ -s "$work/slow-$each/data/states/TSTE/slot1.state" ] && ok || bad "slow-$each: being told to end lost a state"
    done
    grep -q "by force" "$work/slow-term/data/log.txt" && bad "slow-term: ended by force" || ok
    unset SLOW_UNTIL SLOW_FILE
else bad "tests/slow.c doesn't compile"; fi
part 15; } > "$work/15.log" 2>&1 &
wait

for i in {1..15}; do
    cat "$work/$i.log"
    read -r good wrong < "$work/$i.count" || { good=0 wrong=1; echo "FAILED: part $i didn't end"; }
    passed=$((passed + good)) failed=$((failed + wrong))
done
# and what a copy says itself, whoever started it
for each in $(grep -rl --include=log.txt --include=log.old.txt "^error crashed" "$work"); do
    [[ $each == "$work"/crash/* ]] || echo "${each#"$work"/}: it crashed" >> "$work/signals"
done
is "ended by signals nobody sent" "$(tr '\n' ';' < "$work/signals")" ""
is "the games are as they were" "$(cd "$work/games" && find . | sort | xargs -d '\n' stat -c '%n %s %Y' | sha256sum)" "$before"
# Several copies side by side: each made-up controller (pads.c) is for one of them
if ! command -v xvfb-run > /dev/null || ! command -v cc > /dev/null; then echo "no xvfb-run or no C compiler here: whose the controllers are isn't tested"
elif ! cc -shared -fPIC -O1 -o "$work/pads.so" tests/pads.c; then bad "tests/pads.c doesn't compile"
else
    mkdir "$work/players"
    env -u VK_DRIVER_FILES SCREEN=1920x1080 timeout -k 5 $((300 * slower)) tests/hidden-desktop.sh x11 env __GLX_VENDOR_LIBRARY_NAME=mesa LIBGL_ALWAYS_SOFTWARE=1 \
        python3 -I tests/players.py "$program" "$game" "$work/players" "$work/pads.so" > "$work/players.log" 2>&1
    grep -v '^[0-9]* [0-9]*$' "$work/players.log"
    read -r good wrong <<< "$(grep '^[0-9]* [0-9]*$' "$work/players.log" || echo "0 1")"
    passed=$((passed + good)) failed=$((failed + wrong))
fi
# The picture of the window and what the desktop knows it by
mkdir -p "$work/icon"
env -u VK_DRIVER_FILES HOME="$work/icon" XDG_CONFIG_HOME="$work/icon" XDG_CACHE_HOME="$work/icon/cache" SDL_AUDIO_DRIVER=dummy MELONDS_POGUE_DATA="$work/icon/data" \
    timeout -k 5 $((400 * ${slower:-1})) tests/hidden-desktop.sh x11 python3 -I tests/icon.py "$program" launch "$game" --windowed
case $? in 0) ok ;; 77) echo "(not tried: the window's picture or what the desktop knows it by, which needs an X server with xprop and xwininfo)" ;; *) bad "the window's picture or what the desktop knows it by" ;; esac
echo "$passed passed, $failed failed"
[ $failed = 0 ]
