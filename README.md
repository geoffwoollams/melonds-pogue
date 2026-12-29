<p align="center"><img src=".github/melonds-pogue.svg" width="128" alt=""></p>

<h1 align="center">melonds-pogue</h1>

<p align="center"><i>Nintendo DS games for Pogue.</i></p>

Runs Nintendo DS games for [Pogue](https://github.com/geoffwoollams/pogue), without a launcher or settings window. The game opens in a
window of its own, with its own name, and the program ends when the game does.

It is one program for 64-bit Linux (glibc 2.35 or later), on x86-64. It needs OpenGL 3.3, in software if
need be, and no BIOS or firmware: free ones are built in, with the player's name, language and birthday set.

## Using it

```
melonds-pogue launch "My Game.nds" --set screens=beside
```

It plays `.nds` files, and `.zip` and `.7z` archives with one of them inside. Games for both the DS and the DSi run as they do on a DS; games
for the DSi alone don't run. The other commands, the keys and the buttons are in [Using it without Pogue](https://github.com/geoffwoollams/melonds-pogue/wiki/Using-it-without-Pogue), and all the
settings in [Settings](https://github.com/geoffwoollams/melonds-pogue/wiki/Settings).

`melonds-pogue update` gets the newest release and puts it in place of this one; saves, states and settings stay. Pogue updates
the copy it has by itself.

The two screens are one above the other or side by side, by the window's shape. The menu can also make one of them large, or give each a window
on a monitor of its own. The pen is the mouse, a touch screen, or the right stick with the right trigger.

The menu (screens, lid, save and load state, volume, screenshot, quit) opens with View+B on a controller or Shift+Esc. F11 or Alt+Enter goes
in and out of full screen.

Games with local wireless play together by themselves, between copies on one computer, on a local network, or over a VPN such as Tailscale:
choose the game's own wireless mode on each. A firewall has to let UDP ports 47750 to 47765 through. More is in
[Playing together](https://github.com/geoffwoollams/melonds-pogue/wiki/Playing-together).

Saves, states and `log.txt` live in `~/.local/share/pogue/runnerdata/melonds-pogue/`. Nothing is ever written beside a game. When something goes wrong, see
[Troubleshooting](https://github.com/geoffwoollams/melonds-pogue/wiki/Troubleshooting).

## Compared to melonDS

- Local wireless finds other copies by itself, on one computer, a local network or a VPN.
- For a game that isn't in the list, the kind of save memory is found from how the game uses it.
- Loading a saved state leaves the game's own save as it is, so an older state can't undo it.
- Saves in flash memory are erased and written more as the cartridge did it.
- A damaged or hostile game file can no longer make the console write past the end of the game's data.
- Nobody can take a player's place in a wireless game by repeating its greeting.
- The game goes on while a saved state is compressed and written.
- Controllers are found without opening every input device, so a game starts sooner, and a game in an archive is unpacked once.

## Thanks

Thank you to the [melonDS](https://github.com/melonDS-emu/melonDS) team, whose work this is built on. Thanks too to the developers of
[SDL](https://libsdl.org), [miniz](https://github.com/richgel999/miniz) and [7-Zip](https://www.7-zip.org).

## Licences

melonds-pogue's own work is under the GNU General Public License 3.0 or later ([LICENSE](LICENSE)), as melonDS is. A release has the
licences of everything in it in `THIRD-PARTY`, and the source beside it.

One term is added under section 7(b) of the GPL 3: the attribution **"Based on melonds-pogue by Geoff Woollams,
https://github.com/geoffwoollams/melonds-pogue"** must be kept in every copy, modified version and work based on it. [NOTICE](NOTICE)
says where. It is for melonds-pogue's own work, not melonDS's.

The source it is made from is in `upstream/`, as its authors have it but without parts that aren't needed, each under its own licence; only the compilers' own libraries aren't there. Our changes to it are in `patches/`.

There is no BIOS, firmware or game of Nintendo's in this repository or its releases. Nintendo DS is a trademark of Nintendo, which has no part in
this project.
