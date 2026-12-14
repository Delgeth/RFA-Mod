# RFA-Mod Runtime

Plays custom levels and missions made with RFA-Mod in Red Faction: Armageddon (Steam). It is the part of RFA-Mod
that custom content needs: no mods and no editor.

## Install

1. Copy everything in this folder into the game's folder (in Steam: right-click the game, Manage, Browse local
   files), next to `RedFactionArmageddon_DX11.exe`.
2. Press Play in Steam as usual. The game's launcher now has **Start with RFA-Mod**, **Custom levels...** and
   **Install a level...** at its top left. Choose **DIRECTX 10 & 11**: the game starts with RFA-Mod.
   (DirectX 9 starts the game as it always did.)

Custom missions need the Path to War DLC: their pack is made from it.
`RfaLevels.exe` needs the .NET 10 runtime (https://dotnet.microsoft.com/download/dotnet/10.0, ".NET Runtime").

## Custom levels

- **Install a level...** in the game's launcher, double-clicking a `.rfalevel` file (after choosing R in
  `RfaLevels.exe`'s menu once), or dropping it on `RfaLevels.exe`.
- **Custom levels...** shows what is installed, uninstalls, and chooses which ones the game plays: it has room for
  four custom missions and hubs at a time.
- They are under **CUSTOM MISSIONS** in the game's main menu. Restart the game after installing.

## Uninstall

Delete the files this folder added to the game's folder (`msimg32.dll` alone stops the game's launcher using
RFA-Mod). Nothing of the game's own files is changed, and Steam's "Verify integrity of game files" leaves these
alone.
