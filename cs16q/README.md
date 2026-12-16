# cs16q

GLQuake (id-Software/Quake, GPL) with an SDL3 platform layer. Base for the CS 1.6 port.

Drop this folder into the root of your fork, next to `WinQuake/`. The engine files in `WinQuake/` are
untouched except for the hooks: `git apply cs16q/patches/0001-studio-hooks.patch` then `0002-hooks.patch`, then `0003-no-quake-data.patch`, then `0004-cs-movement.patch`, then `0005-cs-hulls-speed-jump.patch`, then `0006-cs-weapons.patch` (from the repo root; the weapon view model animation hook, one line in `SV_WriteClientdataToMessage`, is in `0007-cs-weapon-anim.patch`;
adds `mod_studio`, `model_t.studio`, the `IDST` case in `Mod_LoadModel`, and `mod_studio` in `R_StoreEfrags`,
which would otherwise `Sys_Error` on a studio entity).

## What's here
- `platform/sys_sdl.c`   system layer (sys_linux.c, 128 MB heap)
- `platform/gl_vid_sdl.c` SDL3 window + GL context. Android: ES 2.0 context + gl4es
- `platform/in_sdl.c`    keyboard, mouse, touch (move stick, look, FIRE/JUMP/DUCK/WPN) + `IN_DrawTouch` overlay; menus get UP/DOWN/LEFT/RIGHT/OK/BACK buttons
- `platform/snd_sdl.c`   SDL3 audio feeding Quake's DMA mixer
- `platform/cd_null.c`   no CD audio
- `engine/studio.[ch]`   GoldSrc studio ("MDL", IDST v10) format, validator, accessors. No engine dependencies
- `engine/studio_pose.c` `Studio_SetupBones`: sequence + fractional frame + blends + bone controllers -> bone matrices
- `engine/studio_anim.[ch]` animation state machine (draw/idle/fire/reload/holster, crossfades, events). No engine dependencies
- `engine/gl_studio.c`   `Mod_LoadStudioModel`: finds `<name>T.mdl` / `<name>NN.mdl`, uploads textures, `studio_info` command
- `engine/bsp30.[ch]`    GoldSrc BSP30 loader/validator (zero copy, every index range-checked), PVS decode, point-in-leaf, face extents, worldspawn keys. No engine dependencies
- `engine/wad3.[ch]`     WAD3 archive reader + miptex decoder (mips, embedded palette, `{` masked). No engine dependencies
- `engine/kv.[ch]`       Valve KeyValues parser (.res files, language files, UTF-16 -> UTF-8). No engine dependencies
- `engine/gl_resmenu.c`  CS 1.6 main menu from `resource/GameMenu.res` + `cstrike_english.txt` / `gameui_english.txt`
- `engine/pm_cs.[ch]`    CS 1.6 player movement: C port of ReGameDLL_CS `pm_shared` (MIT; originally Valve's HL SDK), stock behaviour. Friction, accelerate / air-accelerate (30 wishspeed cap), walk (step-up, edge friction), water, ladder, noclip, fly clip-planes, gravity, jump (no auto-bunnyhop, 1.2x speed cap), duck / unduck, water jump, stuck recovery, fall detection, toss / bounce. Footstep sounds and spectator movement are not ported. No engine dependencies
- `engine/sv_pm.c`      Quake server glue: fills `playermove_t` from the edict, traces through `SV_Move`, runs `PM_Move`, writes the result back, fires `SV_Impact` for touched entities
- `engine/wpn_cs.[ch]`  CS 1.6 weapon rules: table of all 25 weapons (guns + knife), fire rate, semi/auto, magazine + reserve, reload, draw delay, scope, accuracy + spread per state (air / moving / standing / ducking), view punch, range falloff, hitgroup multipliers, armor absorption, simplified wall penetration, drop / pickup rules (one primary, one pistol). No engine dependencies
- `engine/material_cs.[ch]` surface materials for penetration: `sound/materials.txt` parser (texture name -> material), stock CS 1.6 penetration scale and damage modifier per material, keyword fallback for maps without the file. No engine dependencies
- `engine/sv_wpn.c`     Quake server glue for the above (traces with `SV_Move`, damage through the progs' `T_Damage`, ammo on the HUD, commands, view model precache; dropped weapons as toss entities with walk-over pickup, `cs_drop` / `cs_pickup`)
- `engine/gl_csfx.c`    client effects: sniper scope (zoom FOV + black overlay + sensitivity scale), bullet hole decals, muzzle flash glow; textures are generated, no files needed. Hooks in `gl_screen.c`, `gl_rmain.c`, `gl_rmisc.c`, `gl_model.c`, `cl_tent.c`, `protocol.h` (`TE_CSDECAL`), `glquake.h`, `platform/in_sdl.c`, `gl_studio.c`
- `tests/wpn_test.c`    weapon checks + 300k-step fuzz under ASAN/UBSan (also run by CI)
- `tests/hull_test.c`   real `world.c` against a fake BSP: the 72 unit standing hull (stacked hull-1 slabs), ceilings, walls, startsolid (also run by CI)
- `tests/pm_test.c`     movement checks against a fake floor/wall world (800 gravity, 45 unit jump, 320 max speed, 384 bunnyhop cap, duck hull and view height) + 300k-step fuzz under ASAN/UBSan (also run by CI)
- `tests/studio_test.c`  synthetic models + mutation fuzz under ASAN/UBSan (also run by CI)
- `CMakeLists.txt`       desktop build (source lists live in `sources.cmake`, shared with Android)
- `android/`             Gradle project (SDL3 + gl4es + engine -> APK); `.github/workflows/android.yml` builds it

## Status
- All engine and platform files compile as 64-bit C.
- Linked against empty GL stubs: starts, then stops because there is no game data. Not run with a real GL
  context or real data yet, and the Android build is not written yet.
- Touch overlay is written but not compiled against the real WinQuake headers or seen on a device.

## Build (desktop)
    cmake -S cs16q -B build -DSDL3_DIR=<SDL3>/lib/cmake/SDL3 -DGL4ES_INCLUDE=<gl4es>/include
    cmake --build build
Needs a GL library to link on desktop. Run with `-basedir <folder with id1/pak0.pak>`.

## Android
`android/fetch-deps.sh` clones SDL3 (release-3.4.22) and gl4es (pinned commit) into the project; the workflow runs it,
then `./gradlew assembleDebug`. Output: `app/build/outputs/apk/debug/app-debug.apk` (artifact `cs16q-apk`), arm64 only.
- No Quake data is needed. The engine is started with `-game cstrike`, so game files live in `assets/gamedata/cstrike/`.
  `tools/make_boot_assets.py <that dir>` generates the four files the GLQuake core insists on at startup (`gfx.wad` with a
  stand-in font, `gfx/palette.lmp`, `gfx/colormap.lmp`, `gfx/conback.lmp`); the output is already in the project.
  `0003-no-quake-data.patch` makes missing Quake HUD lumps resolve to a blank pic instead of a fatal error.
  Put your CS files next to them, e.g. `cstrike/resource/GameMenu.res`. Maps (`maps/*.bsp`) need the BSP30 glue (not done).
  On launch the tree is copied to the app's internal storage (again after each reinstall).
- Errors show as a message box and in logcat (tag SDL / cs16q).
- Not run on a device yet: the first CI run is the first time the NDK build and gl4es get compiled.

## Next
1. Hook the overlay (below), run the APK: menu on screen, touch in menus
2. Hook `R_DrawStudioModel` in (see "Drawing hooks" below) and look at a real model on screen
3. Glue BSP30/WAD3 into the engine (`Mod_LoadBrushModel` for version 30, RGB lightmaps, textures from the `wad` key)
3. CS rules in the progs/C game code, then the YaPB shim

## Touch overlay hook (applied by 0002-hooks.patch; manual steps below only if you skip the patch)
Add `void IN_DrawTouch (void);` near the top, and in `SCR_UpdateScreen` call `IN_DrawTouch ();` right after
`M_Draw ();` (after the console and menu, before `V_UpdateBlend ()` / `GL_EndRendering ()`). It draws in the 2D
projection (`vid.width` x `vid.height`) with plain GL quads, and restores texture/blend/alpha-test state.

## CS menu hook (applied by 0002-hooks.patch; manual steps below only if you skip the patch)
Put the game's files at `assets/gamedata/cstrike/resource/GameMenu.res`, `cstrike_english.txt`, `gameui_english.txt`
(the search path must include `cstrike`). `ResMenu_Init` reads them; if `GameMenu.res` is missing Quake's menu stays.
- top of menu.c: `extern qboolean resmenu_active; void ResMenu_Init(void), ResMenu_Open(void), ResMenu_Draw(void), ResMenu_Key(int); qboolean ResMenu_Loaded(void);`
- `M_Init`: call `ResMenu_Init ();` at the end
- `M_Menu_Main_f`: at the end (after it sets `key_dest` / `m_state`) add `if (ResMenu_Loaded ()) ResMenu_Open ();`
- `M_Draw`: before the `switch (m_state)` add `if (resmenu_active) { ResMenu_Draw (); return; }`
- `M_Keydown`: before the `switch (m_state)` add `if (resmenu_active) { ResMenu_Key (key); return; }`
- `M_ToggleMenu_f` (ESC): when `resmenu_active` and the game is running, the Esc key reaches `ResMenu_Key`, which closes it.
Supported in `GameMenu.res`: `label` (with `#GameUI_...` lookup, `&` mnemonics stripped), `command`, `OnlyInGame`,
`OnlyWhenConnected`, `notsingle`, `notmulti`. Commands: `engine <cmd>`, `ResumeGame`, `Quit`/`QuitNoConfirm`, `Disconnect`.
Not done: the `Open...Dialog` commands (they print "not implemented"); those dialogs are the other `.res` files
(controls with `xpos/ypos/wide/tall/labelText/command`), which is the next step, plus background images and a real font.

## Studio models
- Loose files: `assets/gamedata/cstrike/models/v_ak47.mdl`, plus `v_ak47T.mdl` (textures) and `v_ak4701.mdl` (sequence
  group 1) when the model is split. Everything is validated at load; a bad file stops with a message box naming
  the file and the problem.
- Console: `studio_info models/v_ak47.mdl` prints bones, textures, triangles and sequences.
- Textures keep their own palette; index 255 is transparent when the texture has the masked flag.
- Drawing: `R_DrawStudioModel(entity_t *e)` in `gl_studio.c`. The sequence the game wants is `e->frame`, the skin family is
  `e->skinnum`, body 0. Playback goes through the animation state machine (below).
  Light is one brightness from `R_LightPoint` plus a fixed directional term. Bone controllers are neutral (127), blend 0.
- Not done: chrome textures (drawn as plain), flat-shade flag, body groups other than 0.

## Animation state machine (`studio_anim.c`)
One per entity (view model included), created on first draw. It finds the model's sequences by label: `idle1`/`idle`,
`draw`/`deploy`/`pullout`, `shoot*`/`fire*`/`attack*` (dry-fire ones excluded), `reload`, `holster`/`putaway`/`undeploy`.

States: `DRAW -> IDLE`, `IDLE` (loops), `FIRE -> IDLE`, `RELOAD -> IDLE`, `HOLSTER -> HOLSTERED` (nothing drawn),
`CUSTOM` (any other sequence: plays once then returns to idle, or loops if the sequence loops; with no idle it holds the last frame).

Inputs (what may interrupt what):

| in state  | draw | fire | reload | holster |
|-----------|------|------|--------|---------|
| none      | yes  | no   | no     | no      |
| draw      | yes  | wait | wait   | yes     |
| idle      | yes  | yes  | yes    | yes     |
| fire      | yes  | yes  | yes    | yes     |
| reload    | yes  | no   | no     | yes     |
| holster   | yes  | no   | no     | no      |
| holstered | yes  | no   | no     | no      |
| custom    | yes  | yes  | yes    | yes     |

"wait" = too early: it is remembered for 0.25 s and happens when the state ends, if still fresh.
A shot picks one of the shot sequences at random, never the same one twice in a row.

How the game drives it:
- The old way still works: when `e->frame` (QuakeC weaponframe) changes, that sequence plays as the state it belongs to.
  It now returns to idle by itself and crossfades. `R_StudioRestart(e)` replays the current sequence (refire).
- Or directly: `R_StudioTrigger(e, trig)` (0 draw, 1 fire, 2 reload, 3 holster) applies the table above.
- Console: `studio_draw`, `studio_fire`, `studio_reload`, `studio_holster` (print ok / rejected / deferred), `studio_state`
  (state, sequence, frame, which sequences were found), `studio_crossfade <scale>` (default 1, 0 = hard cuts).

Crossfades blend from a snapshot of the pose at the moment of the switch, so interrupting one does not pop (0.03 s into a
shot, 0.10-0.15 s elsewhere, none out of the first sequence or out of a holstered weapon).
Model events are delivered once each, in order: 5004 plays the sound named in the event (`sound/<name>` on the search path),
5001 spawns the muzzle-flash light. Other event numbers are ignored.
The test file builds a six-sequence synthetic model and covers classification, the rules, deferral, events, shot variation,
restart, crossfade, and clock jumps; every fuzzed model also gets a random run through the machine.

## Drawing hooks (applied by 0002-hooks.patch; manual steps below only if you skip the patch)
`R_DrawStudioModel` is declared in `gl_studio.c`; add `void R_DrawStudioModel (entity_t *e);` near the top of `gl_rmain.c`, then:
- `R_DrawEntitiesOnList`: in the loop's `switch (currententity->model->type)` add
  `case mod_studio: R_DrawStudioModel (currententity); break;`
- `R_DrawViewModel`: replace `R_DrawAliasModel (currententity);` (the call between the two `glDepthRange` lines) with
  `if (currententity->model->type == mod_studio) R_DrawStudioModel (currententity); else R_DrawAliasModel (currententity);`
Syntax-checked against id-Software/Quake WinQuake headers + gl4es + SDL3 headers (all engine and platform files, plus the patched gl_screen/gl_rmain/menu/gl_model). Not linked or run yet.

## CS 1.6 movement
`0004-cs-movement.patch` hooks `pm_cs.c` into Quake's server: `SV_ClientThink` runs `SV_CSMove` instead of `SV_AirMove`/`SV_WaterMove`, and
`SV_Physics_Client` skips Quake's own gravity / `SV_WalkMove` for that frame. Dead players, `MOVETYPE_TOSS` and everything else stay on Quake's code.
- Cvars: `cs_move` (1 = CS movement, 0 = stock Quake), `sv_airaccelerate` 10, `sv_wateraccelerate` 10, `sv_waterfriction` 1, `sv_stepsize` 18.
  Defaults changed to CS 1.6 values: `sv_accelerate` 5, `sv_stopspeed` 75, `cl_forwardspeed` / `cl_backspeed` / `cl_sidespeed` 400, `cl_movespeedkey` 0.52 (+speed = walk).
- Duck: new `+duck` / `-duck` command, sent as bit 2 of the move buttons byte and read into `.button1`. The touch DUCK button is bound to it.
- Hulls: stand 32x32x72 (view 17), duck 32x32x36 (view 12), as in CS. A Quake BSP (v29) only has Quake's 32x32x56 hull 1, so
  `SV_ClipMoveToEntity` (`world.c`) traces any box that is at most 32 wide and taller than 64 (stock Quake's tallest is 64) as a stack
  of overlapping 56 unit slabs, each clipped against hull 1. Hull 1 is exact for each slab, so the standing 72 unit player is exact against
  world and brush entities (doors, plats), for `SV_Move`, `SV_TestEntityPosition` and pushers alike. The 36 unit duck box cannot be made
  smaller than hull 1: it keeps the feet in place but its head collides as if 56 tall, so a ceiling lower than 56 above the floor blocks a
  ducked player on a Quake map. Real 36 / 72 unit hulls in the BSP arrive with the BSP30 glue. `tests/hull_test.c` runs the real `world.c`
  against a fake BSP (floor, ceiling, wall) and checks the slab result against two explicit hull-1 traces (CI runs it).
- Max speed per weapon: `pm.maxspeed` is `sv_maxspeed`, `pm.clientmaxspeed` is the weapon limit and `pm_cs.c` takes the smaller (0 = no weapon limit).
  If the loaded `progs.dat` declares a float field `.maxspeed`, the game sets it (CS's `pev->maxspeed`: > 0 limit, 0 none); the engine looks the
  field up by name on every progs load, so no `progdefs.h` / CRC change. Without that field (stock progs) the Quake weapon is mapped to a CS weapon
  of similar weight, a stand-in until the CS game code exists: axe 250 (knife), shotgun 230 (M3), super shotgun 240 (XM1014), nailgun 250 (MP5),
  super nailgun 220 (M249), grenade launcher 240 (Galil), rocket launcher 210 (SG550), lightning 221 (AK-47); `cs_weaponspeed 0` turns that off.
  `PM_CSWeaponMaxSpeed(weapon, zoomed, shielded)` has the real CS 1.6 values (ReGameDLL `*_MAX_SPEED*`: scoped AWP 150, scout 260 / 220, shield knife 180, ...)
  for the game code to use.
- Quake's QuakeC jump: `SV_Physics_Client` hides `.button2` from `PlayerPreThink` on frames where `pm_cs.c` moved the player, then restores it.
  Without that, stock `PlayerJump` jumped a second time (+270 and the jump sound) on landing with jump held, which is auto-bunnyhop. Nothing in `progs.dat` needs to change.
- Flag bits: Quake's `FL_JUMPRELEASED` (4096) is GoldSrc's `FL_FROZEN` (stock `PlayerPreThink` sets it every frame jump is not held, and `pm_cs.c` treats FROZEN as
  "ignore all input"); Quake's 1<<20 is GoldSrc's `FL_ONTRAIN`. `sv_pm.c` keeps both out of `pm.flags` and puts them back after the move. A game that wants to freeze players sets `.maxspeed` to 1 (or `movetype` none).
- Not covered by tests here: the glue (`sv_pm.c`) needs the full engine; it is only syntax-checked against the real WinQuake headers.

## CS 1.6 weapon logic
`0006-cs-weapons.patch` hooks `sv_wpn.c` into the server: `SV_Physics_Client` calls `SV_CSWeaponFrame` first (think, fire, trace, damage) and
hides `.button0` from the progs so QuakeC never fires its own weapons; `SV_ReadClientMove` passes the attack bit; `SV_SpawnServer` calls `SV_CSPrecache`.
- Players spawn with knife + USP. Commands (run on the server for the issuing client; the local console forwards them): `cs_give <name|id>` (not in deathmatch
  unless privileged), `cs_use <name|id>`, `cs_reload`, `cs_scope`, `cs_weapons`. Bind them, e.g. `bind r cs_reload`, `bind mouse2 cs_scope`, `bind 1 "cs_use ak47"`.
  Cvar `cs_wpn 0` gives the weapons back to the progs.
- Fire: `Wpn_PrimaryAttack` returns one aim vector per pellet (spread from air / move / stand / duck + accuracy); each is a `SV_Move` point trace from the eyes.
  Bodies stop the bullet and take `Wpn_RawDamage` (range falloff, hitgroup) then `Wpn_ArmorDamage`. Quake has no hitboxes, so the hitgroup comes from the height of the hit
  on the entity's box: top 15% head (x4), down to 62% chest, 45% stomach (x1.25), below that legs (x0.75). Walls: up to 4 are passed if `Wpn_Penetrate` allows.
- Damage goes through `T_Damage(targ, attacker, attacker, dmg)` from the loaded progs (kills, frags, pain). CS armor is applied by the engine on `.armorvalue`; `.armortype`
  is switched off around the call so Quake armor does not absorb twice. Without `T_Damage` in the progs the health is reduced directly.
- Max speed: `pm.clientmaxspeed` follows `Wpn_MaxSpeed` (scoped values included) unless the progs declare `.maxspeed`, which still wins.
- HUD: `.currentammo` = magazine, `.ammo_shells` = reserve, view punch in `.punchangle`.
- View models: `cstrike/models/v_<weapon>.mdl` (`v_mp5.mdl` for the MP5; `cstrike/models/mdl/v_<weapon>.mdl` is tried too) are precached if the file exists. Run with `-game cstrike`.
- View model animation: `SV_CSClientData` (called at the top of `SV_WriteClientdataToMessage`, after the progs ran, so QuakeC cannot overwrite it) sets `.weaponmodel`,
  `.currentammo`, `.ammo_shells` and `.weaponframe`. For a CS weapon `.weaponframe` is a code: bit 7 silencer on, bits 6..3 event counter, bits 2..0 the event (0 draw, 1 fire, 2 reload, 3 shotgun finish, 4 silencer on, 5 silencer off, 6 shotgun start, 7 shell in); the counter
  moves on every event so a repeated trigger still changes the byte. `gl_studio.c` feeds it to the animation state machine (`R_DrawStudioModel`, cvar `studio_wpnproto 1`;
  0 = `.weaponframe` is a sequence number again). Draw plays when a weapon is taken out (a new model on the view entity), fire on each shot, reload when a reload starts.
  Early or illegal triggers follow the table in "Animation state machine" (no firing mid-reload, a short early shot is remembered). Holster is not sent: the model switches at once.
- Numbers are stock CS 1.6 as best remembered for the first ten weapons; the other 15 (and every spread coefficient) are approximations. Check them against ReGameDLL before trusting them.
- Weapon sounds (`sv_wpn.c`, cvar `cs_wpnsound 1`, 0 = off): `SV_CSPrecache` precaches `sound/weapons/<file>.wav` for each file that exists (`sounds/weapons/` is tried
  too, loose files only, by naming the sound `../sounds/weapons/<file>.wav`). A shot plays the weapon's fire sound (`ak47-1.wav`, `ak47-2.wav` alternate, names in `firesounds[]`,
  from memory) on CHAN_WEAPON. Reload plays `<weapon>_clipout.wav` / `<weapon>_clipin.wav` a third and two thirds into the reload, draw plays `<weapon>_deploy.wav`
  (`knife_deploy1.wav`), both on CHAN_ITEM, and only for a weapon whose view model has no 5004 event in a sequence labelled reload / draw, since `gl_studio.c` plays those
  events itself. Silenced fire sounds (`usp1.wav`, `m4a1-1.wav`) follow the silencer state; shell sounds (`<weapon>_insertshell.wav`, `_pump.wav`) play only where the model has no events of its own. Not run: no sound files were available to test with.
- Footsteps and dry fire (`sv_wpn.c`): running (>= 150 units/s, on the ground, not ducking) plays `player/pl_step1-4.wav` (`pl_dirt1-4.wav` if those are missing) on CHAN_BODY at half
  volume every 0.3-0.4 s (cvar `cs_footsteps`); there is no material lookup, every surface sounds the same, and no landing or ladder sounds. Pulling the trigger on an empty
  magazine with no reserve plays `weapons/dryfire_pistol.wav` / `dryfire_rifle.wav` (cvar `cs_wpnsound`).
- Scope: `Wpn_Scope` (`cs_scope`) changes the zoom; `SV_CSClientData` stuffs `cs_zoomfov <deg>;cs_zoomscope <0|1>` to the client when it changes (AWP 40 / 10, Scout / G3SG1 / SG550 40 / 15,
  SG552 55 without the mask; the AUG has no scope in the weapon table). The client renders with that FOV, hides the view model, draws the black circle mask with a cross instead of the
  crosshair, and scales mouse sensitivity by zoom FOV / `fov`. A new map resets it.
- Bullet holes: a bullet that hits the world sends `TE_CSDECAL` (position + normal); the client keeps the last 256 as flat quads (cvar `cs_decals`). No decals on brush entities, no
  exit holes on penetrated walls, not lit by the map.
- Muzzle flash: the 5001 model event shows an additive glow at the model's attachment 0 for 0.06 s on the view model (cvar `cs_flash`), on top of the existing light. No sprite files,
  no third-person flash. None of the client effects have been seen on a real screen.
- Weapon modes (`cs_scope` is the secondary attack for every weapon): USP and M4A1 toggle the silencer (3.13 s / 2.0 s with no shooting; the M4A1 starts silenced; silenced USP does 30 instead of
  34 damage, nothing else changes), Glock 18 and FAMAS toggle burst (3 shots 0.055 s apart, 0.5 s cooldown, needs a new trigger pull; the toggle prints the CS message). Shotguns (M3, XM1014)
  reload like CS: start (0.55 s), one shell per insert (0.45 s / 0.30 s), then the pump (0.75 s); firing between shells interrupts the reload and keeps the shells loaded. The times and
  damage numbers are from memory. `Wpn_Secondary`, `Wpn_BurstShot`, `Wpn_ShellTimes` in `wpn_cs.c` are covered by `tests/wpn_test.c`.
- Animations for them (`studio_anim.c`): labels containing `unsil` form a second set (`idle_unsil`, `shoot1_unsil`, `draw_unsil`, ...) used while the silencer is off, with anything missing taken
  from the plain set (in the stock USP and M4A1 models the plain sequences are the silenced ones). `add_silencer` / `detach_silencer` and `start_reload` / `insert` / `after_reload` are
  found by label and played as one-shots (`Studio_AnimPlayRole`); a model without the shotgun ones shows its plain `reload`. The silencer body group is not switched (body groups other
  than 0 are still not drawn), so the silencer mesh shows whatever body 0 has.
- Not done: shields,
  grenades, C4, buy system, real material-based
  penetration, drop / pick up of weapons. The glue is syntax-checked against the real WinQuake headers but has not been run with a real `progs.dat`:
  stock QuakeC may overwrite `.currentammo` / `.weaponmodel` after the hook.
