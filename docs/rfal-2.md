# RFAL 2: custom level packfiles

A custom level is one packfile, `<zone>.vpp_pc`, in `user_maps\` (in RFA-Mod's folder, beside `rfa_mods.ini`).
Installing one never edits a game packfile, a shared table or another level. The full spec, with the reasoning, is
the "RFA level package spec (RFAL v2)" document.

## The level packfile

An Armageddon packfile (`.vpp_pc`, version 6) named after the level's zone. It holds the level's own game files
(zone, layers, meshes, textures) and these RFAL files, each starting with the packfile's name:

| File | Role | What |
| --- | --- | --- |
| `<name>_info.json` | | The info file (below). Without one the packfile loads as a plain level |
| `<name>_m_<mission>.json` | `mission` | A mission, as the mission builder keeps it |
| `<name>_h_<hub>.json` | `hub` | A hub |
| `<name>_s_<sector>.json` | `sector` | A sector |
| `<name>_preview.png` | `preview` | The level's picture, 16:9 |
| `<name>_m_<mission>.png` | `thumbnail` | A mission's thumbnail (`of`: the mission) |
| `<name>_rows_<table>.xtbl` | `rows` | Its rows of one of the game's tables (`of`: the table): menu@1, tables@1 |
| `<name>_strings.json` | `strings` | Its menu name in each language: tag → language → text |
| `<name>_image_<image>.str2_pc` | `image` | One of its menu pictures (`of`: the picture) |
| `<name>_text.json` | `text` | Its missions' text by key and language: strings@1 |
| `<name>_settings.json` | `settings` | What it changes while it is loaded: settings@1 |
| `<name>_r_<file>` | `replacement` | Its own copy of a game file (`of`: the file): replacements@1 |

A packfile of missions only, for the game's own levels, has no zone and is named after its id, dots as underscores
(`delgeth_ridge_missions.vpp_pc`). A campaign of several levels is several packfiles sharing a `pack` id.

## The info file

UTF-8 JSON, camelCase keys; [rfal-2.schema.json](rfal-2.schema.json) checks it.

```json
{
  "format": "rfal",
  "formatVersion": "2.0",
  "id": "delgeth.outpost",
  "version": "1.2.0",
  "zone": "dg_outpost",
  "mode": "single",
  "title": { "en": "Mountain Outpost" },
  "authors": [ { "name": "Delgeth" } ],
  "requires": { "features": [ "missions@1" ] },
  "uses": [ "media@1" ],
  "firstMission": "dg_hold_ridge",
  "preview": "dg_outpost_preview.png",
  "files": [
    { "name": "dg_outpost_m_dg_hold_ridge.json", "role": "mission", "size": 4210, "sha256": "51ab..." },
    { "name": "dg_outpost_preview.png", "role": "preview", "size": 220114, "sha256": "c03e..." }
  ]
}
```

- `id`: `author.name`, 3 to 64 of `a-z 0-9 . _ -`; updates keep it. `version`: SemVer.
- `mode`: `single`, `ruin` or `infestation`. A Ruin or Infestation level must carry its map-list row (menu@1).
- `requires.features` the runtime lacks: the level is refused, with why. `uses` it lacks: ignored.
- `requires.levels`: other levels by id and version range (`>=1.0.0`, `^1.2.0`, `1.x`, `*`).
- `files`: the RFAL files only, each checked by size and SHA-256. Unknown keys and roles are ignored.
- Features: `missions@1`, `sectors@1`, `media@1`, `menu@1`, `tables@1`, `replacements@1`, `strings@1`, `settings@1`
  (`RfaLevels.exe features`). Extensions are named `owner.name@major`; `mod.<name>@1` names another mod (not checked).

## Ruin and Infestation maps (menu@1)

The rows that put the level in its mode's map list, as the editor's New level writes them:

| Table | Row | Key |
| --- | --- | --- |
| `wrecking_crew_maps.xtbl` (Ruin) | `wc_map_list` | `file_name` |
| `mp_levels.xtbl` (Infestation) | `mp_level_list` | `Filename` |
| `rf4_mp_pregame.xtbl` (Infestation) | `pregame` | `Name` |
| `spawn_resource.xtbl` | `spawn_resource_entry` | `Name` |

plus the strings its rows name and its pictures. The mount step merges every level's into copies of those files in
`user_maps\.mount\overrides\`, which the loader serves before `overrides\`. A row the table has already is kept as it
is. Restart the game to see a new map.

- **Ruin**: the game's own reader stops at five maps, so the loader reads the list itself (up to 32).
- **Infestation**: the loader makes the map list take every row of `mp_levels.xtbl` (the game checked rows against a
  list of names read too early to include custom ones). Custom maps are never treated as DLC.

## Squads and vehicle groups (tables@1)

Rows of `squads.xtbl` and `spawn_group_vehicle.xtbl` (both by `Name`) that the level's missions need and the game
hasn't, merged like menu@1's and given to the custom missions pack. The export adds the ones your missions use that
are yours (in `overrides\`).

## Text in several languages (strings@1)

`<name>_text.json`: `{"briefing_1": {"us": "Hold the ridge", "de": "..."}}`. Mission text written `@key` is shown in
the player's language: `[Levels] Language` in `rfa_mods.ini` (`us` to start), else English, else the first given.

## Replacements (replacements@1)

A level's own copy of a game file (a mesh, texture, sound or effect), used only while that level is loaded. The
mount step puts them in `user_maps\.mount\replacements\<zone>\`. Tables, scripts, strings and interface documents
can't be replaced, and a level packfile carrying a file named like one of the game's tables or scripts is refused.

## Settings (settings@1)

What a level changes while it is loaded. Data only: a level can set values, never run anything. Listed under `uses`,
so an older RFA-Mod plays the level without them.

```json
{
  "timeOfDay": "18:30",
  "clockStopped": true,
  "music": "trigger_name",
  "commands": ["tod_fog_density 0.02", "TOD_intensity_scale 1.2"]
}
```

| Key | What it does |
|---|---|
| `timeOfDay` | The game clock when the level starts, `HH:MM` |
| `clockStopped` | `true`: the clock stays there; `false`: it runs |
| `music` | A music trigger started with the level |
| `commands` | The game's console commands, numbers only, from this list: lighting and fog (`tod_enabled`, `tod_light_color`, `tod_ambient`, `tod_back_ambient`, `tod_light_angles`, `tod_fog_color`, `tod_fog_ground`, `tod_fog_atmosphere_scale`, `tod_fog_density`, `tod_fog_density_offset`, `tod_cloud_horizon_strenghts`, `tod_cloud_overhead_strenghts`, `TOD_intensity_scale`, `R_fog_density_scale`, `r_fog_atmosphere_scale`), the clock's speed (`game_clock_scale_factor`), destruction (`rfg_object_energy_scale`, `rfg_vehicle_energy_scale`, `rfg_walker_energy_scale`, `rfg_walker_attack_energy_scale`, `salvage_explosion_impulse_multiplier`) |

The mount step checks them and writes `user_maps\.mount\settings\<zone>.txt`; the loader applies it once the level
has loaded, checking every command again. In the editor: Export level, More options, **Add settings...**.

## Loading

```
<RFA-Mod>\user_maps\
  ruin\         Ruin maps
  infestation\  Infestation maps
  single\       single-player levels and their missions
  projects\     levels in progress: packfiles, or folders of loose files
  off.txt       packfiles switched off, one a line
  first.txt     the level whose missions go first
  .mount\       made by the mount step; safe to delete
```

The loader serves every packfile there as `build\pc\cache\<name>.vpp_pc`, in the order ruin, infestation, single,
projects, each alphabetically; a later one of the same name wins (also over `overrides\`). It leaves out those
switched off, those the mount step refused and those named like one of the game's archives.

`RfaLevels.exe mount` (the launcher runs it before the game starts) checks every level, refuses those it can't use
(with why), and rebuilds the custom missions pack (`build\dlc07`) from your missions plus every level's when they
changed. The loader gives the game room for 256 missions, so 228 custom missions and hubs at once; past that,
`first.txt` (`RfaLevels.exe first-level <level>`) says whose go first.

## Testing

Export level's "Test in the game instead of saving a file" puts the packfile in `user_maps\projects\` (loaded last,
so it is played in place of your copy in `overrides\`) and runs the mount step. Delete it from there when done. The
mission builder's Build pack also runs the mount step when levels in `user_maps` have missions.

## Tools

- **Launcher**, CUSTOM LEVELS: ADD, SWITCH ON/OFF, REMOVE, FOLDER, and EXPORT for your own; the picked level's
  picture beside the list.
- **Editor**: Export level (or `RfaEditor.exe --export-level <level>`). The explorer's **Custom levels** lists
  `user_maps` with each level's state and files; picking one shows its details, missions, settings and picture.
  Right-click to export, test, edit settings, switch, remove or install (or drop a `.vpp_pc` on the explorer).
- **RfaLevels.exe**: `add`, `remove`, `on`/`off`, `first-level`, `list`, `mount`, `check`, `features`.
- **Console**: `rfa_levels` looks through `user_maps` again without a restart; `rfa_where <file>` says which copy of
  a file the game gets.
