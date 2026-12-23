# Hollow Crown DX

The desktop edition of [Hollow Crown](../hollow-crown), a Zelda-inspired action RPG, rewritten in C++17 with [raylib](https://www.raylib.com/). It is a native port of the web game (Phaser + React + socket.io): same world, same heroes, same numbers, same art.

- **Same world.** The overworld generator is a line-by-line port of the web version's (seed 1337). The only change is the DX-only Proving Grounds arena in the Eastern Wilds.
- **Same rules.** Stats, levelling, passives and rarity odds, loot, gear, the shrine shop, boss tiers and rematches, and achievements all match the web version's data files.
- **Co-op.** Includes a C++ server for the hidden co-op world bosses (Eclipse Titan, Bound Colossus) and other players' heroes. You can also host straight from the title screen.
- **DX additions.** Stamina Draughts, a minimap and world map, Recall, charged attacks, ultimates, and the EXP Rush arena (see below).

## Build

Requirements: a C++17 compiler, CMake 3.16+, and git. CMake downloads raylib 5.5 and nlohmann/json automatically.

**Linux** (Debian/Ubuntu packages for raylib's window and audio backends):

```sh
sudo apt install build-essential cmake git libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev libasound2-dev
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/hollow-crown
```

**Windows** (Visual Studio 2019+ with the C++ workload):

```bat
cmake -B build
cmake --build build --config Release
build\Release\hollow-crown.exe
```

**macOS** (Xcode command line tools):

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j && ./build/hollow-crown
```

The build copies `assets/` next to the executable. To use an installed raylib instead of downloading it, add `-DHC_SYSTEM_RAYLIB=ON`. To build only the server (no graphics libraries needed), add `-DHC_BUILD_GAME=OFF`.

## Play

| Key | Action |
| --- | --- |
| WASD / arrows | Move |
| Shift (hold) | Sprint (uses stamina) |
| J / Space | Sword slash (cuts grass and bushes) |
| Hold J, release | Charged strike: Rending Arc (Shadowblade) or Earthsplitter (Berserker) |
| K | Special: Shadow Bolt (Shadowblade) or Whirlwind (Berserker) |
| U | Ultimate (needs a full gauge): Umbral Storm or Blood Frenzy |
| L | Dash (brief invulnerability) |
| H | Recall: channel 1.2 s, then return to the shrine (45 s cooldown) |
| E | Open chests, pray at the shrine, start the EXP Rush at its totem |
| 1 / 2 / 3 | Red Tonic / Blue Ether / Stamina Draught |
| N | World map (the minimap sits bottom-right) |
| Tab / I / Esc | Menu (hero, passives, inventory, achievements) |
| 1–3, R | Pick a passive on level up, reroll |
| M | Toggle sound |
| F11 / Alt+Enter | Fullscreen |

**Gamepad** (any SDL-recognised controller; Xbox names shown): left stick moves, A slashes (hold to charge), X special, B dash, Y interact, RB ultimate, LB recall, LT / RT / L3 sprint, D-pad left / up / right drink the Tonic / Ether / Draught (or pick passive 1–3), D-pad down rerolls, Back opens the world map and Start the menu. Menus themselves use the mouse.

**Options** (Menu → Options): sound and master volume, screen-shake strength (off to 100%), reduce flashing, and the hit pause. All are saved with your hero.

Saves are written automatically:

| OS | Save file |
| --- | --- |
| Linux | `~/.local/share/hollow-crown-dx/save.json` |
| Windows | `%APPDATA%\HollowCrownDX\save.json` |
| macOS | `~/Library/Application Support/HollowCrownDX/save.json` |

Each save is written to a temporary file first and the previous good save is kept as `save.json.bak`. If `save.json` is ever damaged (a crash or a full disk), the game loads the backup. A save from a newer build is not loaded; it is copied to `save.json.newer` so a new game can't overwrite it. Set `HC_SAVE_DIR` to keep saves in another folder (portable installs, tests). `HC_SAVE_DIR=<empty scratch folder> ./hollow-crown --save-test` checks all of this.

The save uses the same JSON layout as the web version's `localStorage` entry (`hollow-crown.save.v1`). To move a web hero over, paste that value into `save.json`.

## DX additions

**Characters and looks.** Pick one of four helmeted bodies on the title screen: Tank, Fighter, Caster or Support; your Archetype and Job come under it. Six more looks (Dreadnought, Lancer, Spellblade, Bonecaller, Diviner, Apothecary) unlock with the hidden jobs. A hidden job brings its own look, and once found you can wear it with any job from Menu → Hero. Undiscovered ones show as silhouettes with a hint. Looks don't change stats, and co-op partners see yours.

**Gear of the discovered jobs.** Each hidden job has a weapon only it can use, and two Relics. A Rare copy of the weapon goes in your bag when you discover the job; after that it can also drop, be crafted at the Forge or come from a transmute. The Relics drop like any other. None of it shows up before the job is found.

| Job | Weapon | Relics |
| --- | --- | --- |
| Dreadnought | Dread Flail | Dread Core: Cursed Bulwark burns away your debuffs and heals 8% Max HP for each · Abyss Core: +8% damage for each debuff on you |
| Lancer | Lance | Wyvern Core: nothing can hit you during Dragon Dive · Updraft Core: dashing through an attack readies Dragon Dive |
| Spellblade | Runeblade | Spellforge Core: Spell Edge charges your next melee hit (+50%) · Tempest Core: Imbued Storm looses a third ring |
| Bonecaller | Scythe | Ossuary Core: Grave Fan throws 2 more bones · Marrow Core: Bone Spirit heals 3% Max HP when it hits |
| Diviner | Talisman | Ofuda Core: Talisman raises a 1.5 s ward · Eclipse Core: Yin-Yang Circle strikes twice |
| Apothecary | Alembic | Volatile Core: Tonic Flask splashes 50% wider · Panacea Core: Grand Elixir refills your MP |

**Portrait.** Hair style, hair dye and skin tone shape the face under the helmet, shown on the HUD and in Menu → Hero (where you can change it any time). It wears your current armour and reacts when you fight a boss or run low on HP.

**Stamina Draught** (hotkey 3). Refills stamina, and sprinting costs nothing for 10 s. Sold at the shrine for 15 gems, dropped now and then by slimes, scorpions and wolves. New heroes start with one.

**Minimap and world map.** The minimap in the bottom-right corner shows the whole land: you (an arrow), the shrine, unopened chests, bosses, the EXP Rush totem, allies and hidden bosses. N opens a full-size map with region names.

**Recall** (H). Stand still for 1.2 s to return to the shrine. Moving or taking a hit interrupts it (3 s cooldown). It has a 45 s cooldown after a successful recall, and can't be used during a boss fight or the EXP Rush.

**Charged strike** (hold J). Holding J charges (a ring fills under the hero, and you move at 45% speed). Releasing at full charge strikes. Taps still slash as before.

| Hero | Charged strike | Ultimate (U) |
| --- | --- | --- |
| Shadowblade | Rending Arc: 0.7 s charge, 2.4× Attack, 1.9× reach | Umbral Storm: two rings of 12 shadow bolts (1.6× each), untouchable for 1.2 s |
| Berserker | Earthsplitter: 0.85 s charge, 2.8× Attack slam, 150 px radius | Blood Frenzy: three spins (1.6× each, 1.3× Whirlwind radius), heals 20% Max HP |

The ultimate gauge fills by 2.5% per hit you land, 6% per kill, 25% per boss and 1% when you're hurt. Its own hits don't refill it. There is a 20 s cooldown after use.

### EXP Rush

The **Proving Grounds** is a fenced arena in the Eastern Wilds, south-east of the shrine. Press E at its totem and pick a difficulty. The gate seals and **Shadows**, dark copies of your hero, come at you for **2 minutes**. Shadows chase and lunge (they glow red while winding up). On Hard they also throw shadow orbs.

| | Easy | Normal | Hard |
| --- | --- | --- | --- |
| Shadow stats (× your Max HP, Attack, Defense, Speed) | 0.5 | 0.75 | 1.25 |
| Shadows at once | 4 | 5 | 6 (+ orbs) |
| EXP per slay (× base) | 0.3 | 1.0 | 2.0 |
| Payout if you last 2:00 | × 1.5 | × 2.0 | × 2.5 |
| Payout if you fall | × 0.25 | × 0.25 | × 0.25 |

Shadows drop nothing. Their EXP goes into the rush meter, and is paid out when the rush ends:

```
base       = 1 + 0.6% of the EXP your level needs   (EXP for one slay, before the tier multiplier)
per slay   = base × tier EXP multiplier
slay EXP   = slays × per slay
damage EXP = (total damage dealt ÷ one shadow's Max HP) × per slay × 25%
slay bonus = 1 + 1% per slay (max +50%)
meter      = (slay EXP + damage EXP) × slay bonus
payout     = meter × (clear or fall multiplier)        → then your EXP boost applies
```

Base EXP follows your level, so the rush stays worth doing as you grow. Damage only counts up to a shadow's remaining HP, so overkill doesn't inflate it. Shadow contact damage is 40% of the shadow's Attack.

**Falling has no death penalty.** The totem carries you out, fully healed, and pays out the meter at × 0.25. No gems are lost and it doesn't count as a death. Two new achievements reward lasting a rush (any tier, and Hard).

### Art tools

- `tools/gen_class_bodies.py` builds the ten helmeted bodies (`assets/characters/bodies/<id>/`) from the shared animation frames: it repaints the body as armour and adds cloth, pauldrons and helmets rendered at each frame's facing. Name bodies to rebuild only those (`gen_class_bodies.py tank onmyoji`); palettes, parts and helmets are plain data and small shapes at the top. Run it after changing the hero sheets or the hand anchors. `assets/characters/bodies/manifest.json` records where the art comes from.
- `tools/align_hero_sheets.py` seats each hair style at the same spot on the head in every clip and stops walk, run and idle frames sliding sideways. Run it after re-exporting the hero sheets, before `gen_hand_anchors.py`; running it twice changes nothing.
- `tools/gen_hand_anchors.py` finds the hero's hands in every frame of the hero sheets and writes them to `assets/characters/hero/cosmetics.json` (`"hands"`), so weapons and shields are held in the hand as it swings. Run it again after changing the sheets.
- `tools/gen_job_weapons.py` draws the Dread Flail, Runeblade and Alembic (`assets/items/icons/` and `held/`).
- `tools/gen_job_icons.py` draws the Aegis of Dawn, Meteor and Sanctuary ultimate icons (`assets/generated/ult_paladin|pyromancer|priest.png`).
- A texture the game can't find is drawn as a placeholder and logged once as `ASSET missing: <path>`.

## Multiplayer

On the title screen, under **Play**:

- **Solo**: offline.
- **Host**: runs a server inside the game on port 3000. Friends on your network choose **Join** and enter your computer's IP.
- **Join**: enter `host:port` (port defaults to 3000).

Or run the dedicated server:

```sh
./build/hollow-crown-server              # port 3000, or set PORT=...
./build/hollow-crown-server --port 4000
```

`hollow-crown --connect host:port` prefills Join. The server keeps only presence and world-boss state in memory. Monsters, loot and saves stay on each player's machine, as in the web version.

**Hidden co-op bosses.** Both have a **Bond Shield** that blocks damage until two different heroes land hits within 2.5 s.

- **Eclipse Titan**: rises in the Ashen Wastes during a Blood Moon (every 20 min, while 2+ heroes are online).
- **The Bound Colossus**: wakes when two heroes stand together on the Altar of Binding in Starfall Crater.

For testing, start the server with `--dev` (or Host while the game runs with `--dev`), then run `hollow-crown --dev`. F9 summons the Titan and F10 summons the Colossus. With `--dev`, F8 also warps you to the Proving Grounds gate.

> The desktop server speaks its own protocol (newline-delimited JSON over TCP), so desktop and browser players can't share a world.

## Project layout

```
src/common/     shared by the game and the server
  rules.hpp       tile size, map size, world-boss data and rules
  net.*           portable non-blocking TCP + JSON lines (replaces socket.io)
  server_core.*   presence + world bosses        <- server.js, server/world-bosses.js
src/server/     dedicated server entry point
src/game/
  map.*           seeded overworld generator     <- world/map.js
  tiles.hpp       tile ids                       <- world/tiles.js
  data.*          heroes, gear, monsters, passives, achievements, shop <- data/*.js
  state.*         game state, rules, save/load   <- state/store.js, state/actions.js
  world.*         the world scene                <- scenes/world-scene.js
  entities.*      hero, monsters, bosses, props  <- entities/*.js
  net_client.*    other heroes + world-boss relay <- net.js
  fx.*            tweens, timers, particles      (Phaser tweens / emitters)
  sfx.*           synthesised retro sounds       <- sfx.js (WebAudio)
  ui*.cpp         HUD, menus, shop, title        <- ui/*.jsx + styles.css
  assets.*        textures, fonts, text drawing
assets/         the web game's art (public/assets), plus fonts
tools/gen_dx_assets.py  draws the DX-only art (stamina potion, fence tiles, totem, skill icons)
tools/build_shadowblade.py  rebuilds Shadowblade's walk/run/idle/attack/die sheets from the source art
```

The art is unchanged from the web version, plus a few pieces drawn by `tools/gen_dx_assets.py` (needs Pillow). Shadowblade's in-game sprites (`assets/characters/shadowblade/`) are built by `tools/build_shadowblade.py` from `assets/sprites/character.png` and `assets/anims/`: it resamples them to their on-screen size, outlines them and adds the run and idle clips. Edit the sources, then rerun it. To regenerate tiles or sprites, or slice a new character sheet, use the Node tools in the original `hollow-crown` repo (`bun run assets`, `tools/slice-character.js`) and copy the results into `assets/`.

### Differences from the web version

- Rendering, physics (arcade-style AABB vs. tiles), tweens and particles are re-implemented on raylib instead of Phaser, so feel is close but not frame-identical.
- The world pauses while a menu, the shop or a level-up pick is open, the same as the web version. Camera fades run on real time, so a paused screen never stays dark.
- Fonts are bundled: VT323 and Silkscreen (SIL Open Font License), plus GNU FreeSerif for symbols such as ★ ☠ ♥. Licenses are in `assets/fonts/`.
