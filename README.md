# VOXEL Player

A plain black-and-white player for **.voxel** music on Windows: albums play without gaps, covers show right away
(.voxel stores them as JPEG XL; the player decodes them with the built-in libjxl), nothing else. One small program file, no installer needed, no administrator rights.

![VOXEL Player](docs/screenshot.png)

*Deutsch: [weiter unten](#deutsch).*

## Install

1. Download `voxel-player.exe` from [Releases](../../releases).
2. Double-click it. Windows may show "Windows protected your PC" because the program is new and not signed:
   click **More info**, then **Run anyway**.
3. Click **Install** in the top right corner of the player.

That is all. The player is now in the Start menu, and a double-click on a `.voxel` file plays it.

What *Install* does, for your user account only:
- copies the program to `%LOCALAPPDATA%\Programs\VOXEL Player\voxel-player.exe`,
- registers it for `.voxel` files (double-click plays, right-click offers *Add to play list*),
- adds *VOXEL Player* to the Start menu and to *Settings → Apps*, where you can remove it again.

### If a double-click opens something else

Windows lets only you choose the default program. If another program already opens `.voxel` files, the player opens
*Settings → Default apps* for you after installing. Otherwise do it yourself, once:

- right-click a `.voxel` file → **Open with** → **Choose another app** → **VOXEL Player** → **Always**, or
- *Settings → Apps → Default apps → VOXEL Player* → set it for `.voxel`.

### Remove

*Settings → Apps → Installed apps → VOXEL Player → Uninstall.* This removes the program, the Start-menu entry and the
file registration.

## Use

| | |
|---|---|
| Open files | **Open** (replaces the list), **Add**, drag files or folders onto the window, or double-click them in Explorer |
| Play a track | double-click it, or select it and press Enter |
| Play / pause | the round button, Space, or the media key on the keyboard |
| Previous / next | the buttons, Ctrl+← / Ctrl+→, or the media keys |
| Jump | click or drag on the bar, ← / → moves 5 seconds |
| Remove from the list | Delete, or right-click |
| Repeat the list | the button left of *previous* |

Tracks of an album follow each other without a gap. Opening several files at once from Explorer puts them all in
one list. Settings (volume, repeat) are kept.

## Build

Windows, CMake 3.20 or newer, a C++20 compiler (MinGW-w64 GCC or Visual Studio) and Ninja.

```
git clone --recursive https://github.com/XxKelvinx/VOXEL-Player.git
cmake -S VOXEL-Player -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The build uses the [LX-VOXEL](https://github.com/XxKelvinx/LX-VOXEL) decoder (submodule `external/LX-VOXEL`) and
[libjxl](https://github.com/libjxl/libjxl) for JPEG XL covers (downloaded by CMake). `-DVOXEL_PLAYER_LIBJXL=OFF`
builds without libjxl; JPEG XL covers then need the *JPEG XL Image Extension* of Windows.

Command line: `voxel-player.exe [--add] FILES...`, `--install`, `--uninstall` (with `--quiet`: no dialogs).

## Licence

The player's own code: MIT (see [LICENSE](LICENSE)). The LX-VOXEL decoder is under the
[LX-VOXEL Source License](https://github.com/XxKelvinx/LX-VOXEL/blob/main/LICENSE), libjxl under the BSD licence.

---

## Deutsch

Ein schlichter Player in Schwarz-Weiß für **.voxel**-Musik unter Windows. Alben laufen ohne Lücke zwischen den Titeln.
Cover (in .voxel immer JPEG XL, eingebauter Dekoder) erscheinen sofort. Mehr macht er nicht. Er ist eine einzige kleine Programmdatei
und braucht weder ein Installationsprogramm noch Administratorrechte.

### Installieren

1. `voxel-player.exe` unter [Releases](../../releases) herunterladen.
2. Doppelt darauf klicken. Windows meldet vielleicht „Der Computer wurde durch Windows geschützt“, weil das Programm
   neu und nicht signiert ist. Dann auf **Weitere Informationen** und **Trotzdem ausführen** klicken.
3. Im Player oben rechts auf **Install** klicken. (Der Player selbst ist englisch.)

Fertig. Der Player steht jetzt im Startmenü, und ein Doppelklick auf eine `.voxel`-Datei spielt sie ab.

*Install* macht Folgendes, nur für dein Benutzerkonto:
- Es kopiert das Programm nach `%LOCALAPPDATA%\Programs\VOXEL Player\voxel-player.exe`.
- Es meldet den Player für `.voxel`-Dateien an. Ein Doppelklick spielt ab, ein Rechtsklick bietet
  *Add to play list*.
- Es trägt *VOXEL Player* ins Startmenü und unter *Einstellungen → Apps* ein, wo du ihn wieder entfernen kannst.

### Wenn ein Doppelklick etwas anderes öffnet

Welches Programm eine Dateiart öffnet, legst bei Windows nur du selbst fest. Öffnet schon ein anderes Programm
`.voxel`-Dateien, zeigt der Player nach dem Installieren die Seite *Einstellungen → Standard-Apps*. Sonst stellst
du es einmal selbst ein:

- Rechtsklick auf eine `.voxel`-Datei → **Öffnen mit** → **Andere App auswählen** → **VOXEL Player** → **Immer**,
  oder
- *Einstellungen → Apps → Standard-Apps → VOXEL Player* → bei `.voxel` auswählen.

### Entfernen

*Einstellungen → Apps → Installierte Apps → VOXEL Player → Deinstallieren.* Das entfernt das Programm, den
Startmenü-Eintrag und die Anmeldung für `.voxel`.

### Bedienung

| | |
|---|---|
| Dateien öffnen | **Open** (ersetzt die Liste), **Add**, Dateien oder Ordner aufs Fenster ziehen, oder im Explorer doppelklicken |
| Titel abspielen | doppelt anklicken, oder auswählen und Enter drücken |
| Abspielen / Pause | runder Knopf, Leertaste oder Medientaste der Tastatur |
| Zurück / Weiter | die Knöpfe, Strg+← / Strg+→ oder die Medientasten |
| Springen | auf den Balken klicken oder ziehen, ← / → springt 5 Sekunden |
| Aus der Liste entfernen | Entf oder Rechtsklick |
| Liste wiederholen | der Knopf links neben dem Zurück-Knopf |

Die Titel eines Albums folgen ohne Lücke aufeinander. Wenn du im Explorer mehrere Dateien zugleich öffnest, landen
alle in einer Liste. Lautstärke und Wiederholen bleiben gespeichert.
