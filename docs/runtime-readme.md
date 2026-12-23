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

## Infestation enemy set

The host's lobby has **ENEMY SET** under Starting Wave: **ALIENS** (the game's) or **CULTISTS**. With cultists,
each kind of alien in the waves is replaced by a cultist of about the same strength: shotguns and rifles for the
creepers and grunts, grenade launchers, nano rifles, imploders and rockets for the bigger ones. The choice is kept
in `rfa_mods.ini` (`[Infestation] EnemySet`).

## Anarchy (being built)

Red Faction: Guerrilla's free-for-all. **Main menu > Red Faction: Armageddon > Multiplayer > Anarchy (offline,
bots)** opens the offline lobby with Anarchy's own list: MAP SELECT (the Infestation maps), **MATCH OPTIONS** (**TIME LIMIT**, **KILL LIMIT**, **BOTS**: none to 24, filling the player slots under you, each with an emblem and a card you can open from its slot, the list scrolling with up and down once there are more than fit; **BOT DIFFICULTY**: how hard they hit and how well they aim; **WEAPON**: one you're given as the match starts and after each death, or STANDARD for the level's own), Customization, Options and Launch Game. In the match there are no waves; the bots (the multiplayer characters, with shotguns, grenade launchers and
sledgehammers) come at the map's spawn points, fight you and each other, and come back a few seconds after they die.
The HUD shows your kills and the time left (no lives counter). Hold **Tab** (or a gamepad's **Back**) for the scoreboard: everyone's
score, kills and deaths, best first, with the time left. The kill feed shows bots' kills of each other too, and names the bots (Corvallis, Sgt. Winters, Snake,
Snipes; Snake 2 and so on past four). Killing yourself takes a kill away, as in Guerrilla. The first to the kill limit
(you or a bot), or the time limit, ends the match, and the results list everyone the same way. The loading and pregame
screens show Guerrilla's Anarchy lines instead of Infestation's, there's no weapon inventory before the match, the countdown says the match begins instead of naming
a wave, and the lobby and map list don't show waves. **Multiplayer > BUILD RUIN MAPS** has the editor make an Anarchy map of each Ruin map (anarchy_<map>, with respawn points spread over it); restart the game afterwards and they're in Anarchy's map list (Infestation's doesn't show them). The editor also makes each Ruin map's navigation round its buildings. The bots' aim follows BOT DIFFICULTY, they speak as the game has them, bots' names show red in the kill feed and are marked (BOT) in the lobby and on the scoreboard, and a bot's name shows over its head, in red, while it's in your crosshairs (never through walls). The kill feed shows only kills; ammo, weapon pickups and other HUD messages show briefly just under the crosshairs. In Anarchy a player's stats card shows only player kills (yours: every Anarchy match you've finished, kept in rfa_mods.ini [Anarchy]), not Infestation's alien kills; the lobby's slots and the scoreboard get a scrollbar when there are more players than fit, and moving through and selecting players plays the menu sounds. The pregame screen shows for 3 seconds with no announcer, then a 5-second countdown starts the match. MATCH OPTIONS also sets the respawn time (1 to 15 seconds, for players and bots) and whether the HUD's compass shows (on by default). While you wait to respawn, a countdown at the bottom of the screen shows the time left, silently. After a match, the lobby shows each player's and bot's kills and deaths from it right beside their emblem ("Previous Match:" over KILLS, DEATHS and their K/D ratio), and the scoreboard and results show each K/D ratio beside the kills and deaths. Anarchy has its own progression, kept in rfa_mods.ini [Anarchy]: each kill pays 100 salvage (Anarchy's own balance, shown at the top right of the Anarchy lobby; Infestation's is untouched) and 100 XP, finishing a match 500 XP and winning it (no one with more kills) 1,000 more. Levels need 1,000 XP for the first and 500 more for each after (up to 100); your level shows as the number by your emblem in the lobby, on your stats card (with an XP bar to the next level), by your name on the scoreboard and results, and as LEVEL UP! under the crosshairs when you gain one; each kill shows the XP it gave there too (+100 XP). The Anarchy lobby's **CAMOS** sells weapon camos for that salvage, once each (woodland 2,500, desert 2,500, urban 3,000, arctic 3,500, digital 5,000, red tiger 7,500, gold 15,000): selecting one buys it and equips it, an owned one is equipped, NONE takes it off. A camo paints the guns you hold, both as you see them and as others see them, from the next moment in a match (no restart). Only your guns show your camo: each bot gets a random camo, and other players' guns show the camo they equipped (shared through the Steam lobby online, or by broadcast on a LAN). They're cosmetic only. Each camo is a texture pack in camos\ beside rfa_mods.ini (<camo>.cpeg_pc and .gpeg_pc, made by tools\camos\make_camos.py from the game's items.vpp_pc). Bots get a random level each time the game starts (shown by their emblems, on the scoreboard and on their cards with an XP bar). The results first show the match's XP alone, going onto your bar with where it came from (kills, finishing, winning), then the players' rows come in with a 10-second countdown under them, and the game returns to the lobby; there's no HUD lives count or other players' portrait panel in Anarchy. The lobby shows the chosen map's picture. **Multiplayer > ANARCHY (ONLINE)** opens Armageddon's own Steam lobby as Anarchy's: QUICK MATCH finds an open Anarchy lobby (or hosts one if there's none), BROWSE LOBBIES lists the open ones (the host's Steam name and players) to pick from, and you can host a public or private lobby and invite friends through Steam. Anarchy lobbies are tagged, so only RFA-Mod players find them, and vanilla Infestation is untouched; joining an Anarchy lobby (an invite too) turns Anarchy on. In Anarchy everyone respawns once the respawn time is up, every time (no lives, online or on a LAN too), players aren't downed (they die outright), other players show on the compass as enemies like the bots, there's no health regeneration and no Hero System (health comes back only with a respawn). The host's MATCH OPTIONS always reach the other players, in the lobby as well as in the match. Bots are off until BOTS is set, and the lobby's choices are kept when you look at a player's card or go into the options. In an online or LAN match players can hurt each other; the host keeps everyone's kills and deaths (players and its bots), the time left and the limits, and they reach everyone's HUD, scoreboard and results through the lobby; only the host runs bots. **Multiplayer > ANARCHY (LAN)** opens the game's System Link lobby as Anarchy's: one player hosts, the others find the game on the LAN (everyone picks ANARCHY (LAN)); the host's settings and scores reach the others as broadcasts on UDP port 47521, so a firewall must let the game use it. LAN works with Steam closed too: while Steam isn't running, the loader answers the game's calls to Steam with stand-ins that do nothing (the log names each one used), where the game would otherwise crash.

## Uninstall

Delete the files this folder added to the game's folder, and clear the launch options if you set them. Nothing of
the game's own files is changed, and Steam's "Verify integrity of game files" leaves these alone.
