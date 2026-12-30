# Fusion Map

![Fusion Map logo](logo.png)

Fusion Map, a native map for Fallout 4, shipped as one F4SE plugin (`FusionMap.dll`) and drawn with
the Fusion UI host in Fusion Framework. It has no hard-coded worldspaces: every worldspace whose WRLD
record has a map texture and map bounds gets a map, whichever plugin adds it.

| View | What |
|---|---|
| Full-screen map | **M** (hold Menu/Start on a controller): pan, zoom, markers, quests, search, pins, fast travel, map styles |
| Live map | Skyrim-style: the world itself seen from the sky, drawn by the game from its terrain and LOD under the current weather |
| Realtime | the full-screen map with the game left running, or a live map on the raised Pip-Boy arm while you walk |
| Minimap | HUD overlay: circle, square or rounded square, rotating with the player |
| Interior map | top-down render of the whole cell, opened automatically indoors; **World Map** / **Interior Map** switch |
| Pip-Boy map | the same map inside the Pip-Boy's world-map tab, with the Pip-Boy's cursor |

## Full-screen map

Markers come from the game: locations with their discovery state, quest targets with their objective
text, the custom waypoint, workshops and settlements (ratings, attacks and supply lines) and nearby NPCs:
friendly and neutral ones, companions and unlooted corpses around you, enemies from the compass list (with filters). Fast travel runs the game's
own checks. Search covers locations, quests, workshops, pins and nearby NPCs. Pins, favorites, the
exploration trail and fog of war are saved with the character in the F4SE co-save.

On an ultrawide screen the map shows the 16:9 view with the extra width at the sides, and the flat map zooms out until it fits. Panels, popups and the gallery take the selected style and HUD colour.

Styles: Live, Realistic, Standard, Color, Dynamic Color, Pip-Boy, Custom and six topographic styles
(Relief Atlas, Paper Contours, Night Survey, Slope Study, Ocean Chart, Ink Map).

- **Live** is the live map (below).
- **Realistic** renders the whole worldspace top-down from the load order in the background (8K, about
  256 MiB of disk cache per world), mods included, and reuses it on later launches. **Map Options →
  Appearance → Rebuild Realistic render** deletes the current world's cache and renders it again.
- **Topographic** styles render from one compact terrain cache per worldspace; no files or save data.

## Live map

The live map works the way Skyrim's map does. Fallout 4 still has the world-map camera mode the
Creation Engine uses for Skyrim's map, unused by the game; Fusion Map turns it on. The camera flies up
over the world on a tilted view (50° below the horizon by default) and the game draws the worldspace
itself from its terrain and object LOD, under the current weather: mountains, coasts,
cities and roads as they look in the game, not a painted image. Map pan and zoom move the camera; LOD
streams in around the point you look at, finest there and coarser towards the edges, and every marker,
panel and search sits on top as usual.

It is the default for worlds without a map image (converted Skyrim and Starfield worldspaces) and,
with the **Live** style chosen, for every world, the Commonwealth included. It needs the map to pause
the game and you to be outdoors in that world. Interiors, other worlds browsed from the world list,
and worlds without LOD fall back to the world's Relief Atlas topography. The weather's fog is switched off while the
live map shows. `[LiveMap]` in `FusionMap.toml` sets the tilt and the closest camera height, or turns it
off.

## With Fusion Shaders

Fusion Shaders (F4FS) knows when the live map is open and gives it the sun's shadows. The camera sits
20,000 units and more above the world, where the game's own sun shadows reach nothing, so F4FS uses its
Distant Terrain Shadows instead: ridges, valleys and coasts are shaded by the real sun at its current
angle. With Distant Terrain Shadows on, distant buildings cast shadows on the map too. With them off,
F4FS turns on their terrain half for as long as the map is open and switches it back off when the map
closes.

While the live map shows, F4FS also stops the work that would fight it: its occlusion culling, distant
stand-ins and cloud shadows pause (they judge visibility from the player's view, which would hide the
map's LOD). Everything resumes when the map closes.

## Realtime

**Map Options → Gameplay → Pause game while map is open** is on by default. Turned off, the world keeps
running behind the map: NPC markers move and timers keep counting.

**Map Options → Gameplay → M opens → Pip-Boy (realtime)** raises the left arm instead and shows a live
map on the Pip-Boy, centred on the player, while the game runs and the player keeps walking and looking
around. In power armor the gauntlet opens with the map floating above it as a hologram. M lowers it;
with **Hold to show** on, it stays up only while M is held. M is **Open map** in Fusion Settings → Keybindings.

To have both maps, keep M on **Full screen** and give the Pip-Boy map a key or a controller button of its own in
**Map Options → Realtime Pip-Boy map**, with the rest of its options (also in Fusion Settings → Fusion Map). It is unbound by default and raises and lowers the Pip-Boy map whatever
M opens is set to. M while the arm is up puts it away and opens the full-screen map. If **Open map** and
**Realtime Pip-Boy map** have the same key, it opens the realtime map.

The Pip-Boy map takes no input. **Pip-Boy map style** picks what it draws outdoors (Automatic follows the full-screen
Map Style); **Realistic interiors** shows interiors on it as the colour render, like the full-screen map's
Realistic style.

**M opens → Pip-Boy (standard)** leaves M to the game, which opens the Pip-Boy on its MAP page.

## Minimap

Off by default (**Map Options → Minimap**). Saved shape, position, size, range and border (HUD color,
black, off); **Move minimap** places it by dragging a preview. The player stays centred and faces up;
positions update at up to 30 Hz, nearby actors at 10 Hz, quests and waypoints at 1 Hz. **Minimap style**
picks what it draws outdoors: the map image (default), Automatic (follows the full-screen Map Style), the Realistic
render, Live (the game's top-down local map) or one of the six topographic styles. Every layer, filter and
colorblind palette applies. It takes no input and never pauses the game.

## Interior maps

Opening the map indoors starts in the interior view: the cell's own geometry rendered top-down on the
GPU, framed to the whole interior, with the normal header, panels, search, pins and options. **World
Map** opens the exterior map at the interior's entrance. Ordinary door markers are optional (**Map
layers → Interior door markers**); quest doors follow the quest layer. The minimap shows interiors the
same way.

## Custom maps

Worlds without a map image of their own (converted Skyrim and Starfield worlds, many modded worlds) show
their Relief Atlas topography, or the live world with the Live style. There are two ways to give a world
your own map.

### Swap the picture (Custom style)

1. Find the world's `<MapId>`: `commonwealth`, `farharbor`, `nukaworld` or `appalachia` for the shipped
   packs, otherwise `wrld-` plus the worldspace EditorID in lower case with other characters turned
   into `-` (`Tamriel` → `wrld-tamriel`).
2. Save your image as `Data/F4SE/Plugins/FusionMap/maps/custom/<MapId>/map.png` (`map.jpg` also works;
   a `map.dds` beside it is used instead). With a mod manager, put it in a mod of its own.
3. Restart the game and pick **Map Options → Appearance → Map Style → Custom**.

The image is stretched over the same rectangle as the world's normal map, so paint or trace it over a
screenshot of that map, north up with the same edges, and markers land where they should. For a world
with no map image use a map pack instead: its frame comes from the world's bounds and is hard to match.

### Make a map pack

A pack gives one worldspace its image, title, calibration and optionally its own markers. Make a folder
`Data/F4SE/Plugins/FusionMap/maps/<AnyName>/` with your image (`map.png`, `map.jpg` or `map.dds`) and a
`map.json`, then restart the game. The smallest pack is one line:

```json
{ "worldspace": "MyWorldEditorID" }
```

With no `calibration` the image must be a north-up top-down picture that spans exactly the worldspace's
map cell box (the NW and SE cells of its world map data). For an image with margins, measure where that
cell box sits in it and use `frame`. For example, this places the game's own Commonwealth texture where the
Pip-Boy draws it, which is what FusionMap does by itself for every Fallout 4 world without a pack:

```json
{
  "worldspace": "Commonwealth",
  "title": "COMMONWEALTH",
  "discovery": "native",
  "calibration": {
    "mode": "frame",
    "nwCellX": -33, "nwCellY": 24, "seCellX": 27, "seCellY": -36,
    "x0": 55.0, "y0": 55.0, "x1": 1990.0, "y1": 1990.0
  }
}
```

- `worldspace` is the WRLD EditorID (case-insensitive); `title` is shown in the header.
- `image` names a `map.dds`, `map.png` or `map.jpg` beside it; without one the worldspace's own map
  texture is used.
- `discovery` is `native` (the game's map markers, discovery and fast travel) or `proximity` (baked
  `markers.json` discovered by walking up to them).
- `calibration.mode` is `mnam` (the default: the worldspace's map cell bounds over the whole image),
  `frame` (the cell bounds inside a pixel rectangle) or `survey` (`centerX`, `centerY`, `maxRange`,
  `mapPx`) for hand-drawn maps.
- `markerStyle` sets the worldspace's icon `scale` (0.25 to 4) and `color`.

Fallout 4, Far Harbor and Nuka-World need no pack: their map textures are placed where the Pip-Boy
draws them. To check a pack, walk to a
landmark and open the map: the player arrow must sit on it. `Documents\My Games\Fallout4\F4SE\FusionMap.log`
lists the packs found and why any was skipped.

## Markers from other plugins

Any F4SE plugin can put a live marker on the map without linking against it: send a 256-byte
`RegisterMessage` (message type `0x42324D4B`) to the `FusionMap` receiver with a worldspace, world
coordinates, an id, a label and an icon name. Sending the same id again moves the marker; op 1 clears it.
Markers are saved in the map's co-save and capped at 256. The wire layout is in
[src/map/DynamicMarkers.h](src/map/DynamicMarkers.h); copy its declaration block (it needs only
`<cstdint>`).

## FusionMap.toml

`Data/F4SE/Plugins/FusionMap.toml` is read at game start; every change needs a restart. Your changes survive an update of the mod. Where Map Options has
the same choice, the in-game choice overrides the key.

* PipboyMap (`[Pipboy] Enabled = true`) - Replaces the Pip-Boy's world map with Fusion Map: same map, layers, search, pins and fast travel, with the Pip-Boy's own cursor and fast-travel checks. The local map tab is left as it is.
* MOpens (`[Pipboy] MOpens = "fullscreen"`) - What M opens: `"fullscreen"` for the full-screen map, `"pipboy"` for the realtime Pip-Boy, `"standard"` for the game's own Pip-Boy. Overridden by Map Options → M opens.
* LiveMap (`[LiveMap] Enabled = true`, `Pitch = 50`, `MinHeight = 20000`) - Worlds without a map image show the live world from above, and the Live style shows every world this way; `Pitch` is the camera tilt below the horizon (15 to 89) and `MinHeight` the closest the camera comes at full zoom, in game units (1000 or more). `false` keeps the offline terrain render.
* Discovery (`[Discovery] SightRadius = 10000`, `DiscoverRadius = 2000`) - For proximity packs: markers within `SightRadius` show as sighted, within `DiscoverRadius` they are discovered, like Fallout 76. Game units.
* DebugToggles (`[Debug] ShowDebugToggles = false`) - Shows the Show All and Fast Travel All overrides in Map Options and logs marker detail. Overridden by Map Options → Advanced → Show debug toggles.

## Map Options

Every in-game choice, in **Map Options** on the full-screen map or the Fusion Map page of Fusion settings.
Choices apply at once and are saved per user in `Documents\My Games\Fallout4\F4SE\B21_FullScreenMap\ui_settings.toml`,
not with the character. **Reset all** puts them back to their defaults. Each entry gives its key: `[Map]` and
`[Map.Layers]` are TOML keys; `Preferences.x` is a field of the JSON string `[Map] Preferences`. A missing or
invalid value reads as the default. Edit the file only with the game closed.

**Appearance**

* Map Style (`[Map] MapMode = "live"`) - `live`, `realistic`, `vanilla` (Standard), `color`, `dynamic` (Dynamic Color), `pip` (Pip-Boy), `custom`, or a topographic style: `topo_atlas` (Relief Atlas), `topo_contours` (Paper Contours), `topo_survey` (Night Survey), `topo_slope` (Slope Study), `topo_ocean` (Ocean Chart), `topo_ink` (Ink Map). Realistic adds **Rebuild Realistic render**.
* Topographic controls (`[Map] TopoInterval = 0`, `TopoRelief = 200`, `TopoLight = 315`, `TopoContours = true`, `TopoCoast = true`, `TopoUnderwater = false`) - Contour spacing in game units (0 = automatic, up to 4096), relief strength times 100 (0 to 600; the slider shows 0 to 6), light direction in degrees (0 to 360), contour lines, coastline and underwater relief. Topographic styles only.
* Interface style (`FusionUI.toml` `[Style]`, `Automatic`) - The look of panels and buttons, shared with Fusion HUD and Fusion settings. Automatic follows the Pip-Boy you wear, else Fallout 76.
* M opens (`Preferences.mOpens = "fullscreen"`) - `fullscreen`, `pipboy` (realtime) or `standard` (the game's Pip-Boy). Also on the Gameplay page. The realtime map's own key and options are on the **Realtime Pip-Boy map** page.
* UI color (`Preferences.uiColor = "hud"`) - Text, borders and highlights: `hud`, `pipboy` or a `#RRGGBB` color. With Fusion's Custom color scheme, `hud` uses your Main color, and panels, highlights, enemies, friends and warnings use your colors too.
* Location icons (`[MapIcons.<map id>] Scale = 1.0`, `Color`, `Colorize = false`) - Per-world icon size (0.25 to 4), color (`hud`, `pipboy` or `#RRGGBB`; none = game color) and colorize mode, with its own Default button.
* Screen effects (`[Map] CRT = false`, `Scanlines = false`, `CRTCurve = false`, `CRTFlicker = false`) - CRT, Scanlines, Curve and Flicker.
* Readability (`Preferences.questMarkerPreview = true`, `textSize = 1.0`, `colorblindPalette = "off"`, `alternateColors = false`) - Quest details on marker hover, text size (1.0 to 1.4), colorblind palette and blue / orange NPC colors.

**Map layers**

* Fog of war (`Preferences.fogOfWar = false`) - Covers unexplored terrain; known locations and quest markers stay visible. Exploration is saved with the character.
* Interior door markers (`Preferences.interiorDoors = false`) - Ordinary doors on interior maps and the minimap.
* Outdoor door markers (`Preferences.outdoorDoors = false`, `outdoorDoorRange = 4096`) - Nearby doors that lead inside, on the minimap and the realtime Pip-Boy map outdoors, within 1024 to 8192 game units. A quest door replaces the ordinary marker.
* Map switcher (`Preferences.worldSwitcher = true`) - The arrows and the counter beside the map's name. Off, only the name is left and LT / RT, the arrow keys and , . no longer change maps; picking a nuke target or a destination still offers them.
* Show reputation (`[Map] ShowReputation = true`) - Faction reputation on the converted Appalachia map.
* Marker layers (`[Map.Layers] locations = true`, `quests = true`, `actors = true`, `events = true`, `zones = true`) - Locations, Quest objectives, Nearby NPCs, Public events and Blast zones.
* Supply Lines, grouping, legend (`Preferences.showSupplyLines = true`, `clusters = true`, `legend = false`) - Supply Lines, Group locations when zoomed out, Icon legend.
* Location categories (`Preferences.locationCategories`, `savedLocationCategories`; all on) - Bit mask of the location types that show and are searched, and the saved preset.

**Nearby NPCs**

* Actor filters (`Preferences.friendly = true`, `neutral = true`, `enemies = true`, `companions = true`, `corpses = true`, `vendors = true`, `legendaryOnly = false`) - Which NPCs show. `vendors` draws friendly vendors with a store icon, even with `friendly` and `neutral` off.
* Not in the menu (`Preferences.actorRadius = 8192`, `detectedOnly = false`) - How far away friendly and neutral NPCs show, in game units (4096 to 16384; a minimap zoomed out further widens it), and whether only actors that detected you show.

**Gameplay**

* Pause game while map is open (`Preferences.pauseGame = true`) - `false` keeps the world running behind the map.
* Spend caps to fast travel (`Preferences.paidTravel = false`, `travelCostMultiplier = 1.0`) - Up to 60 caps within a region, 150 to change regions; Travel Agent gives 30% off; free in a vertibird. The multiplier (1 to 10, in steps of 0.25) scales every fare, rounded up to whole caps, before Travel Agent's 30% comes off.
* Fast travel from all interiors (`Preferences.travelFromAllInteriors = false`) - Fast travel from any interior, not only those marked for it; combat and the game's other limits still apply.
* Fast travel in Survival (`Preferences.survivalFastTravel = false`) - Fast travel in Survival as on other difficulties, to any discovered location rather than only those Survival lists (Safe Travels and similar mods fill that list); combat, weight and the game's other limits still apply.
* Instant fast travel (`Preferences.instantFastTravel = false`) - Fast travel takes no game time, from this map or the Pip-Boy's: the clock, Survival needs and timed effects stay as they were when you left, and the map shows no travel time.
* Quest Vault Boys (`Preferences.questArt = true`) - Plays the quest's own Vault Boy animation, from your installed files, on its expanded card.
* Quest list (`Preferences.questTab = "all"`, `questSort = "tracked"`) - The quest panel's tab (`all`, `main`, `side`, `misc`) and sort (`tracked`, `nearest`, `name`, `recent`), kept as you left them.
* Workshops (`Preferences.workshopMode = "standard"`) - `expanded` adds supply balances, shortages and connections.
* Exploration trail (`Preferences.recordTrail = true`, `showTrail = true`, `trailInterval = 5`, `trailAllSessions = false`) - Record the trail, show it (a faint smooth line on every map), seconds between points (1 to 60), and whether playback covers every session. The first two are also on Fusion Settings > Fusion Map > Full-Screen Map.
* Cursor speed (`[Map] CursorSpeed = 150`) - Controller cursor speed in percent: 100 Slow, 150 Normal, 225 Fast, 300 Very fast (50 to 400).
* Advanced (`[Map] ShowDebugToggles`, `ShowAll = false`, `FastTravelAll = false`) - Show debug toggles (default from `FusionMap.toml`), then Show All and Fast Travel All.

**Minimap**

* Show minimap on HUD (`Preferences.minimap = false`) - **Move minimap** drags it into place.
* Minimap style (`Preferences.minimapStyle = "standard"`) - What it draws outdoors: `standard` (map image), `auto` (follows Map Style; Live follows as `realistic`), `realistic`, `live` or a `topo_*` style.
* Rendered map style (`Preferences.minimapRealistic = false`) - Local map, or Realistic (color scenery) when `true`; indoors and for the Live style.
* Shape (`Preferences.minimapShape = "circle"`) - `circle`, `square` or `rounded`.
* Border (`Preferences.minimapBorder = "hud"`) - `hud`, `black` or `off`.
* Zoom, position, size (`Preferences.minimapRange = 8192`, `minimapX = 1.0`, `minimapY = 0.0`, `minimapSize = 260`) - Game units from centre to edge (1024 to 16384), position from 0 (left / top) to 1 (right / bottom), and size in pixels at 1080p (160 to 480).

**Realtime Pip-Boy map**

* Keyboard key, Controller button (`FusionUI.toml` `[Hotkeys]`, unbound) - Its own key and button, the same setting as **Realtime Pip-Boy map** in Fusion Settings → Keybindings. Without one, it opens with M when M opens is `pipboy`.
* Hold to show (`Preferences.glanceHold = false`) - The realtime Pip-Boy is up only while its key is held; off, one press raises it and the next lowers it.
* Pip-Boy map zoom (`Preferences.glanceRange = 12288`) - Game units from centre to edge on the realtime Pip-Boy (2048 to 16384; the slider shows 6144 / range as a zoom factor).
* Pip-Boy map style (`Preferences.glanceStyle = "auto"`) - What the realtime Pip-Boy draws outdoors: `auto` (follows Map Style; Live follows as `realistic`), `standard` (map image), `realistic`, `live` or a `topo_*` style.
* Realistic interiors (`Preferences.glanceRealistic = false`) - The realtime Pip-Boy shows interiors as the colour render.

**Not in Map Options:** `[Map] ActivityOpen = true` and `ActivityTab` (the activity panel's state), `[MapView.<map id>]` (the last view of each map) and `[Favorites.<map id>]` (favorites) are kept for you.

## Building

Needs MSVC with C++23, xmake, Rust (the Realistic style's renderer, `fsm_world_render.dll`) and a
`fusion-framework-fo4` checkout.

```
xmake f -p windows -a x64 -m releasedbg -y
xmake build FusionMap
```

## License

Copyright (C) 2026 Bryant21

Fusion Map is free software: you can redistribute it and/or modify it under the terms of the
GNU General Public License as published by the Free Software Foundation, either version 3 of the
License, or (at your option) any later version (`GPL-3.0-or-later`). See [LICENSE](LICENSE).

How AI tools were used: [AI_CONTRIBUTIONS.md](AI_CONTRIBUTIONS.md).
