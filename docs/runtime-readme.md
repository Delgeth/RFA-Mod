# RFA-Mod Runtime

Plays custom levels and missions made with RFA-Mod in Red Faction: Armageddon (Steam). It is the part of RFA-Mod
that custom content needs: no mods and no editor.

## Install

1. Copy everything in this folder into the game's folder (in Steam: right-click the game, Manage, Browse local
   files), next to `RedFactionArmageddon_DX11.exe`.
2. Start `RFAModLauncher.exe`. To have Steam's Play open it instead of the game's own launcher, set the game's
   launch options (right-click the game, Properties) to
   `"<the game's folder>\RFAModLauncher.exe" %command%`.
3. **PLAY** starts the game with RFA-Mod. **PLAY WITHOUT MODS** and **DIRECTX 9** start it as the game's own
   launcher does.

Custom missions need the Path to War DLC: their pack is made from it.
`RfaLevels.exe` needs the .NET 10 runtime (https://dotnet.microsoft.com/download/dotnet/10.0, ".NET Runtime").

## Custom levels

- **CUSTOM LEVELS** in the launcher: **INSTALL...** a `.rfalevel` file, **UNINSTALL** one, and **PLAY FIRST** to
  choose which ones the game plays: it has room for four custom missions and hubs at a time.
- Or double-click a `.rfalevel` file (after choosing R in `RfaLevels.exe`'s menu once), or drop it on
  `RfaLevels.exe`.
- They are under **CUSTOM MISSIONS** in the game's main menu. Restart the game after installing.

## Uninstall

Delete the files this folder added to the game's folder, and clear the launch options if you set them. Nothing of
the game's own files is changed, and Steam's "Verify integrity of game files" leaves these alone.
