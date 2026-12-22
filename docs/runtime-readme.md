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

A level is one packfile (`<level>.vpp_pc`), and you drop it in `user_maps\single\`
in this folder, `user_maps\ruin\` for Ruin maps and `user_maps\infestation\` for Infestation maps (they show in those
modes' map lists). Delete it to remove it. Nothing else changes.

- **CUSTOM LEVELS** in the launcher lists them: **ADD...** puts one in (a `.vpp_pc`, or a `.zip` of them),
  **SWITCH OFF** leaves one out without deleting it, **REMOVE** sends one to the recycle bin,
  **FOLDER** opens `user_maps`. Picking a level shows its picture.
- Or drop levels on `RfaLevels.exe`.
- The launcher checks the levels before each start (`user_maps\.mount\mount.log` says what it found). Their missions
  are under **CUSTOM MISSIONS** in the game's main menu. Restart the game after adding one.
- The format is RFAL 2: [docs/rfal-2.md](https://github.com/FragsAreUs/RFA-Mod/blob/main/docs/rfal-2.md).

## Ruin modes

Wrecking Crew's mode list has two more modes, from Red Faction: Guerrilla's Wrecking Crew. Both are played like
Total Chaos:

- **WALKER**: the map's exos come to its exo spawn points, and the round is a minute longer.
- **RAMPAGE**: ten levels. Each level has a score to reach, and reaching it adds 20 seconds. The round starts at
  45 seconds.

Their best scores, and Rampage's best level, are kept in `user_maps\ruin_variants.txt`. They don't count toward
the map's Total Chaos high score.

## Infestation enemy set

The host's lobby has **ENEMY SET** under Starting Wave: **ALIENS** (the game's) or **CULTISTS**. With cultists,
each kind of alien in the waves is replaced by a cultist of about the same strength: shotguns and rifles for the
creepers and grunts, grenade launchers, nano rifles, imploders and rockets for the bigger ones. The choice is kept
in `rfa_mods.ini` (`[Infestation] EnemySet`).

## Uninstall

Delete the files this folder added to the game's folder, and clear the launch options if you set them. Nothing of
the game's own files is changed, and Steam's "Verify integrity of game files" leaves these alone.
