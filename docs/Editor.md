# Swim Editor

The editor opens a game project, edits its scenes and plays them in its own window. It is all our
own C++ on the engine: the same renderer (Vulkan and D3D12), the same scenes, the same physics.

It is the engine's program: it starts with the launcher, where a project is chosen or made. Every game
and demo of this repository is such a project, in `Projects/`; the engine's own build has none in it.

## Build and open

    cmake --preset windows-release
    cmake --build build/windows-release --target SwimEditor
    "build/windows-release/Swim Editor.exe"                       the launcher
    "build/windows-release/Swim Editor.exe" Projects/MarbleRun    a project straight away

`--rhi=d3d12` and every other engine option work as well. `SWIM_BUILD_EDITOR=OFF` leaves the editor
out of a build, as it is where the engine is part of another program. The target
also builds `Swim Player.exe` (what an exported game runs) and the `Sdk` folder that game code is
compiled against. A project's own code is built by the editor when the project is opened.

## Layers

| Where | What | Knows of the editor |
|---|---|---|
| `Source/Engine/Systems/Reflection` | `Value`, `TypeRegistry` | no |
| `Source/Engine/Systems/SceneFile` | documents, files, spawner, streamer, content, the engine's types | no |
| `Source/Engine/Systems/Project` | project file, `SWIM_GAME` | no |
| `Source/Host` | loading game DLLs; compiled into the editor and the player | no |
| `Source/Sdk` | the entry file compiled into every game DLL | no |
| `Source/Player` | the exported game: a pack, a DLL, the start scene, the streamer | no |
| `Source/Editor/Core` | transactions, prefabs, references, building, exporting, recovery, dock layout, handles. No window; compiled into `SwimTests` | yes |
| `Source/Editor/Ui` | the interface library (`Gui`), icons, colours | yes |
| `Source/Editor/App` | the panels, the scene view, play, scripts, the tools for agents | yes |

What the engine got for it, all additive: `SwimEngine::SetBeforeGameplay`, `SetCloseRequest`,
`SetWindowTitle`, `SetCameraComponentsEnabled`, `SetConsoleOverlayEnabled`, `UiRuntime::SetPaintLayer`
and `SetSceneArea`, and the console commands `input.mouse` and `input.text`. For games with scenes in C++
(M4): `SceneSystem::RemoveSceneType`, `LoadingScreen::Cancel` and `RemoveCoveredScene`,
`UiRuntime::HasSceneArea`, `BackgroundTask::Cancel`, `SceneInsert`, `ProjectFiles`, `GameCode` and the `Spline` component.

## Reflection

Types are registered by hand in ordinary C++ (`TypeRegistry.h`): a name, a version, fields with
stable names, range, step, tooltip, conditions, flags. The inspector, files, undo and tools
work from that alone. No parser and no build step: one line for a field is cheap, and the line holds
what a parser could not know. Defaults come from a freshly made instance, so there is one place for
them. Files store only what was set; what is missing follows the default of the code.

Names are what files hold. A field that got another name lists the old ones in `FormerNames`; for other changes
raise the type's `Version` and change the fields in `Upgrade`.
Types and fields that a build does not know stay in the document and are written back unchanged.

## Scene files (`.swimscene`)

Little endian. Header, table, chunks:

    header  32 bytes  "SWIMSCN\0", u32 version, u32 chunk count, u64 file size, u64 table checksum
    table   32 bytes  per chunk: id[4], u32 version, u64 offset, u64 size, u64 checksum
    chunks  INFO  name, cell size, next id
            SETS  scene settings (sky, look): components of an entity with id 0
            CELS  the grid: which ENTS chunk is where, with bounds
            ENTS  entities of one cell: id, parent, name, enabled, tags, components

Values describe themselves (kind and size), so unknown kinds are skipped and kept. Reading trusts
nothing: sizes, counts, nesting and checksums are checked, and a damaged file is refused with a
reason, never loaded in part. Writing goes to a temporary file that then takes the old one's place.

Entity ids are 64 bit, never used twice in a scene, and below 2^48; what a running game makes gets
ids above. `Streaming Cell` in the scene's settings splits the file into square cells. Subtrees stay
whole, and the tag `Always Loaded` keeps one in the cell that is always there. `SceneStreamer`
unpacks cells on helper threads and makes entities in slices. The editor always loads the whole
scene; the exported game streams.

As text and back, without a loss, for comparing and merging:

    "Swim Editor.exe" --scene-dump=Main.swimscene --out=Main.json
    "Swim Editor.exe" --scene-build=Main.json --out=Main.swimscene

Materials (`.swimmat`) are small JSON files with the same fields, image textures (base colour, normal,
surface, emissive) among them.

`SceneContent` gives a scene its materials, textures and models. Files are read and cooked by helper
threads; an entity appears when what it needs is there. Cooked files lie in `<project>/.swim/Cooked`
and are made again when their source changes. The player's come out of its pack instead.

## Projects

    MarbleRun/
      MarbleRun.swimproject   JSON: name, company, start scene, module, always export
      Assets/                 materials, models (asset paths are relative to it)
      Scenes/
      Source/                 the game's C++
      Shaders/                its own .slang files (swim_add_game_shader)
      Tests/  Tools/  Docs/   as it needs them (swim_add_game_tests, swim_add_game_tool)
      Plugins/                editor plugins that belong to it
      CMakeLists.txt          swim_add_game(MarbleRun SOURCES ...)
      .swim/                  the editor's own: view, recovery copy, picture for the launcher, cooked
                              assets, build tree, DLL, trash; ignores itself for git

A game registers its types in one function, `SWIM_GAME(MarbleRun) { types.Behavior<...>... }`. The
project file's `Module` names the DLL. A project whose code cannot be loaded still opens: its
behaviours are kept, not run. `SwimTests` checks that the sample's scenes fit its code
(`Projects.ScenesMatchTheirCode`). A project may lie anywhere, and *New Project* makes one that builds.

*Project Settings* also has *Engine files*: folders of the engine's own `Assets` that the game's code reads
(none of the games here needs any). In the editor they are read where they are; an export copies them.

*Start scene*: right click a scene in the Assets panel, *Set as Default Scene*, or the project's settings. The project
opens with it in the editor, and a finished game starts with it.

*Startup film* (`StartupFilm` in the project file) plays over the window before a game loads anything, and before the editor does: a file under the
project's `Assets`, or the engine's, `Intro/SwimEngine.mp4` (31 MB). A key or a click skips it once the game has loaded.
Runs with `--frames` or without a window go without it unless `--intro=on` is given; the editor's Play has none.

*Older settings* (`OlderSettings` in the project file) names the user folder of the program a game was part of
before, as `Company/Program`, and how the names of the variables to take from its `config.cfg` begin. They are copied
once, when the game starts and has no config yet. Nothing else is taken, the old file is only read, and the editor's
Play never looks at it (`Engine/Commands/OlderSettings.h`).

`ProjectFiles` is how C++ reads a project's scenes and small files, from a folder or from the pack of an
exported game with the same paths. `Preview.ppm` beside the project file (at most 320 wide) is the picture the launcher
shows. Without one it shows the last view of the project in the editor.

A project folder is complete: nothing in it points out of it, except to the SDK package of the engine
(`<build>/Sdk`). Copied elsewhere it configures, builds, tests, opens and exports, and
`cmake -S <project> -B <somewhere> -G "Visual Studio 17 2022"` makes a solution of it alone. The engine's own CMake
builds no project. `cmake --build --preset windows-release --target SwimProjects` builds and tests all of
`Projects/` (`cmake/BuildProjects.cmake`; `-DPROJECT=<name>` for one).

### Trust

A project's code and plugins run with your rights. So the first time a project from another folder is
opened, the editor asks: *Trust* builds and runs its code, now and later (kept in the editor's
settings), otherwise it opens without any of it. The projects of this repository and the ones made with *New
Project* are trusted.

## Game code

**The border.** The engine stays one static library. The editor and the player export it, and a game
DLL imports it from whichever program loaded it, so there is one engine, one heap and one set of
singletons in the process.

- `SwimModuleSdk exports` reads the symbol tables of the static libraries and writes `SwimHost.def`:
  about 9,150 functions, where a program can export 65,535. The two programs link with that file,
  modules with the import library `SwimHost.lib` made from it.
- A module does not know its program's name. It imports from `SwimHost.exe` by delay loading, and
  `Source/Sdk/ModuleEntry.cpp` answers that with the program itself.
- `operator new` and `delete` of a module go to the program; so do `cout` and `cerr`.
- `inline static` data in engine headers exists once per module. What must be one is reached through
  exported functions. `AssetSystem::TypeToken` was such a case and is now a hash of the type's name.
  EnTT type ids are name hashes; `dynamic_cast` and exceptions cross the border.
- The test game `Source/Tests/Projects/Border` proves these one by one from inside a module and
  writes the result to the console.

Not taken: a shared engine for editor builds. It would mean every library a second time, with another
C runtime, and two engines to keep alike. It stays the way out if the export limit ever comes near.

**The check.** Before anything else a module answers through a C function with the hash of all
engine headers, the compiler, the configuration and the definitions. Another number is refused with
a sentence that says to build again. So after changing an engine header, build `SwimEditor` first, and
then the game.

**Building.** Ctrl+B, the hammer in the toolbar, or an agent. CMake and Ninja run in the background
(`Core/GameBuild`); their output goes to the console, and a click on an error opens the file at its
line (the program for that is in the settings). A build with nothing to do takes
0.3 s, the first one of a project 7 to 15. A source that was replaced by an older file is noticed. A failed build changes nothing. After a good one the
DLL and its PDB are copied to `.swim/Loaded/<time>` and loaded from there, so that the next build can
write the original and a debugger finds the symbols.

**Reloading** keeps what is reflected: the document in the editor, and in a running game the values of
all fields, which are read before and written after. What is lost while playing: private state that
no field shows, velocities, entities the game made itself; `Init` runs again. Old modules stay in
memory until the editor quits, because a forgotten pointer into them would otherwise crash it.

**A game that throws** while it plays stops Play; what it threw is an error in the console, and the editor
goes on (`SceneSystem::SetFailureHandler`). An access violation still ends the editor: the next start
offers the recovery copy.

**From any folder.** `<build>/Sdk` is a CMake package (`find_package(SwimEngine)`). The editor passes
its place; for a build by hand give `-DSwimEngine_DIR=<build>/Sdk`. It points into this source tree and
build, so it is for this computer. Setting `SWIM_BUILD_LOCK=<folder path>` makes the editor wait for its
turn: whoever could make that folder builds, and removes it afterwards. Without it nothing waits. The
editor writes its process id and start time into the folder (`Core/BuildLock`). A lock whose process
is gone is taken over; one without that information never is, and the console says so.

**One program for the player.** `swim_add_game` makes two things of the same sources: the DLL for the
editor and a program with the game and the engine in it, without the editor. The export takes the program. Before one is
exported, it runs from the project folder, which is good for tests:

    set SWIM_SHADER_DIR=<build>/Shaders/Runtime
    <project>/.swim/Binaries/MarbleRun.exe --project <project> --assets <engine>/Assets

## Plugins

`Editor/Plugin/EditorPlugin.h` is all of the interface, with a short example. A plugin is a folder with
`<Name>.swimplugin`, a `CMakeLists.txt` (`swim_add_plugin`) and C++, in `Plugins/` of the project it belongs to, or of
the engine for all projects. It can add panels, menu entries with shortcuts, tools for the scene view, parts of
the inspector, kinds of assets, importers, export steps, console commands and agent tools.

- *Window > Plugins* lists them, switches them on and off, and makes a new one that builds.
- They are built like the game and taken over while the editor runs. All a plugin added goes when it
  is switched off, built again, or its project closes. One that throws is switched off with an error.
- One that says `"NeedsGame": "<Module>"` is linked with that game's code. It has a copy of that code of its own: it does
  not see the variables of the running game.
- What takes long belongs in a `BackgroundTask`; an agent tool may answer later (`AsyncHandler`).
- Agents that connected before a plugin was loaded reach its tools through `plugin_call`.
- Exports have no plugins in them.

`Plugins/Measure` is the sample. `Projects/TakedownRush/Plugins/RacingTools` is a large one: a panel with the map, the rules,
the land, cars, meshes and palettes of the racer, and the same as eight agent tools.

## Games with scenes and generators in C++

A game may be more than behaviours on entities. `SWIM_GAME` can also register:

| Call | For |
|---|---|
| `types.Data<T>(name, { .Category = "Race" })` | A type of data asset: files of numbers, texts and references that people make in the editor and code reads as a `T` ([DataAssets.md](DataAssets.md)). |
| `types.Asset<T>(name, { .File = ".swimrow" })` | A kind of small text file with an ending of its own. Prefer `Data`. |
| `types.Builder(...)` | A `SceneBuilder` (`SceneFile/SceneBuilder.h`): code that turns the document into something, such as a course from its points. It is told of each change, works on helper threads, and gives the editor its status, its problems, the ground under a point and a spline's width. One is made for the scene that is edited, another for the one that is played. |
| `types.SceneClass<T>(name, cover)` | A scene written in C++, with the game's own loading screen if it has one. |
| `types.Commands(...)` | Console commands and variables. |
| `types.AtEnd(...)` | What has to stop when Play stops (music) or before the code goes (threads). |

`GameCode` puts these to use in the editor and the player and takes them out before the code is
replaced; what the player set in saved variables goes over to the new code. The scene setting
*Game Scene* starts a C++ scene, so a game's start scene can be a scene file that names its menu.
`quit` ends the run when the game is played in the editor.

While a C++ scene runs, the entity list shows the edited document. Code built meanwhile is used once
Play stops, for the running objects belong to the old code. `SceneInsert` puts entities of a scene file
into a C++ scene: models, lights and particles that somebody placed in the editor appear in it.

For code that works from a scene as data there are `ReadComponent` (a component as the game's own type) and
`GetWorldMatrix` (both `SceneFile/EngineTypes.h`), and a scene written in C++ reaches its project's files through
`Scene::GetProjectFiles()`. `FindProjectProblems` (`Project/ProjectCheck.h`) holds every scene and material of a
project against its code; each project has it as a test. What a game's scene sets on the renderer is put back when the
next scene file is opened, and in the editor when Play stops.

Beside `Rotator` and `Oscillator` the engine has the behaviours *Fly Camera*, *Pause Menu* and *Label*
(`Runtime/SceneBehaviors.h`), and components for a *Sea*, a *Sun Disc*, a *Reflection Probe* and a *Planar Reflector*.

## One way to edit

`EditSession` holds the document and is the only thing that changes it. A transaction records whole
entity records before and after; that is small, cannot get out of step with the fields, and undo is
exact by construction. Steps with the same key merge until `Seal` (one drag is one step). The live
scene is only a picture of the document: the session reports which ids changed and `SceneSpawner::Sync`
makes those match. Agents take the same way.

**Play** makes the scene anew from the document with behaviours and physics on. Nothing ever writes
the live scene back, so Stop is exact. The inspector shows and changes live values meanwhile. Game
code goes to another scene by its path (`scene Scenes/Two.swimscene` in the console); the entity list
stays with the scene being edited, and the live values rest until the game is back.

**Recovery**: unsaved work is copied to `.swim/` on a helper thread every 60 seconds (settable). When
the editor did not close properly, the project offers the copy on opening.

**Prefabs** (`.swimprefab`) are scene files with one root. An instance is made of ordinary entities, so
everything works on it; a hidden component on them says which file and which entity in it they come
from, and which fields are the instance's own. That list is made when the scene is saved. When it is
opened, everything not on the list follows the file. *Apply* writes the file at once and changes the
other instances in the open scene; undo takes the instances back, not the file. A prefab in a prefab
works; one that contains itself is left as it is.

**Renaming** an asset (F2, or dragging it to a folder) rewrites the scenes, prefabs, materials and the
undo history that name it. C++ that names it is not touched, and undo does not take it back.

## Splines

A `Spline` is points with a shape (straight corners with a radius each, smooth, or with handles), open or closed,
and may have a width and a banking for each point. Courses, rivers, side roads and paths of moving
things all are one. Select one entity with a spline and its points can be worked on in the scene view:

- Click a point, Shift or Ctrl for more, drag a frame over several. Drag a point, or use the gizmo; its
  rotation is the banking and its scale the width. Click the line twice to add a point, Del removes.
- With snapping to the ground, dragged points stay on what is under them, or on what the scene's
  builder says is the ground. End puts the chosen ones there.
- The inspector has the numbers of the chosen points (place, radius, width, bank) and buttons to add,
  delete, reverse and smooth.
- A field with `FieldFlags::Place` (where along the line a jump stands) is a mark that is dragged along.

Agents have `spline_get` and `spline_edit`. All of it is in `Core/SplineEdit`, one transaction a drag.

## Interface

The panels are drawn by `Gui`, an immediate mode library: a panel's function runs every frame, draws
and reacts. The document is the only state, so undo, tools and play need no notification to keep
panels right. The engine's retained UI is unchanged and stays the choice for games.

Drawing: `Gui` hands finished quads to the renderer's UI pass (`UiRuntime::SetPaintLayer`), which
draws rounded boxes, borders and distance field text in instanced draws, with shapes evaluated in the
shader. That is already the useful half of the UIPainter idea (draw commands as data, shapes on the
GPU). The other half, binning into tiles in compute, saves overdraw; it was not built, because nothing
measured asks for it yet. It would go behind `SetPaintLayer` without touching a panel.

Rules in `Gui`: of overlapping widgets the first one drawn takes the pointer, so draw a button in a
row before the row. Changes to the document or the selection go through `Defer` and happen after the
frame's drawing. Panels are named by themselves (`Inspector/...`), wherever they are docked.

## Editing, watching, playing

**The strip over the picture** holds what belongs to it, so nothing lies over the game: *Animate*, *Free
Camera* and *Full Screen*, and who has the keyboard and mouse. F1 lists all keys.

- *How large the picture is.* Two buttons on the strip, the *View* menu, or keys, while editing or playing:
  - *Maximized* (Shift+F11, or a double click on the picture's tab): the whole window under the menu and the
    toolbar. Tabs, bars and buttons stay.
  - *Full Screen* (F11): the picture alone, without a border, over the whole screen. Other windows can still come
    in front.
- *Leaving full screen*: F11 or Shift+Esc, also while the game has the keyboard. A notice at the top names the
  keys for three seconds; the mouse at the top edge brings it back, and a click on it leaves too. It is never in the
  game's own pictures. *Stop* always leaves full screen. Esc alone belongs to the game while it plays.
- *Start as It Is*, *Start Maximized* and *Start in Full Screen* in the *Play* menu are remembered. Stop puts back what was there.
- *Another window in front* (Alt+Tab) takes the input from the game; coming back gives it again.
- *Flying*: hold the right mouse button, then WASD, Q and E. Shift is faster, Ctrl fastest, the wheel sets the
  speed. While you fly, or while the game has the keyboard and mouse, no panel gets a key.
- *Scenes hold still while they are edited.* Behaviours that move things say so where they are registered, and do
  not run. *Animate* lets them, for a look; it changes nothing that is saved, and switched off all is back in
  place. Surfaces that move in their shader always do.
- *Pause* stops the scene, its physics, its sound and time for the game's code. *Free Camera* looks around in
  the running or paused game.
- *The mouse* is locked in the picture while a game that asks for it has the input. Shift+Esc gives it back
  (in full screen it leaves that first).
  Gamepads reach the game while it has the input.

**Making things.** A right click in the Assets panel, on a file, a folder or the empty part, opens its menu:

- *Create*: a folder, a scene, a prefab, an interface, a material, an animation, and under *Data* every type of data
  asset the game has. What is made lies in the folder that was clicked and waits for its name.
- *Rename* (F2) on the tile itself, *Duplicate* (Ctrl+D), *Delete* (asks), *Show in Explorer*, *Copy Path*, *Find Uses*: the
  scenes, prefabs, materials, data assets and lines of C++ that name it, as they are saved.
- A right click in the entity list makes entities: shapes, lights, interface, a camera, or one *From Prefab*. On an entity the
  same menu makes them under it.

Dragging: an entity onto the Assets panel makes a prefab of it and turns it into the first copy. A prefab or model goes into
the picture, where the pointer meets something, or onto the entity list: on an entity it lies under that one. An asset
goes onto a field that takes it, and files go into folders, where what refers to them follows.

**One thing by itself.** A double click on a prefab, material, model, picture or sound in the Assets panel opens it
alone, over the scene, which waits with its unsaved changes. The path above the picture leads back. A
prefab is edited there as a scene is; an interface shows on a canvas whose size can be chosen, with its
movements in a menu. How interfaces are made of prefabs: [UiPrefabs.md](UiPrefabs.md).
A sound has the same player there as in the Inspector.

**Thumbnails** (`App/Thumbnails.cpp`; what needs no window is in `Core/AssetPreview.cpp`).

| File | Its tile | Selected, in the Inspector |
|---|---|---|
| Picture | The picture, in its shape, over a checkerboard where it is clear | Larger, with its size |
| Sound (`.wav`, `.mp3`, `.flac`, `.ogg`) | Its wave, in the colour of the format, with format and length | A player: play, pause, stop, loop, volume; click or drag in the wave to go there, the wheel zooms |
| Material | Drawn by the renderer on a ball; cut-out pictures on an upright plane | Ball, box or flat. Drag to turn, wheel to zoom, double click to go back. Shows each edit at once |
| Model | Drawn by the renderer with its own materials, framed on its points | The same, to turn and zoom, with its size in metres |
| Prefab | Its models; an interface: the last view it was edited in | The same |
| Scene | The last view it was edited in | The same |
| Folder | The first four things in it that have a picture | |

- Files are read by helper threads, at most four at a time, and only for tiles that are seen. At most four are drawn
  at once, one while a game plays. What the scene needs goes first.
- They are kept in `.swim/Thumbnails`, by path, size and time of the file and of every file it refers to. A changed
  file that is on screen is noticed within four seconds. The folder can be deleted at any time.
- 400 are held in memory; the ones not seen for longest go first.
- A file that cannot be read has a red tile. Its reason is in the Inspector.
- The studio is `SceneViewports::DrawStudio` (see [EngineRuntime.md](EngineRuntime.md)): it has its own light and uses nothing of the open scene.
- Animations, fonts, and the picture formats the engine does not load (`.tga`, `.bmp`, `.hdr`) keep their icon.

**Questions first.** Closing the project, quitting, changing a prefab from one of its copies, building everything
anew, resetting the layout and deleting files ask. With unsaved changes the question is whether to save.

## Driving the editor

`--script=<file>` uses the editor with real pointer and key events, one step a frame, and quits.
With `--headless` it needs no window. Widgets are named by where they are; the end of a name is
enough when only one has it, and an entity's name finds its row.

    wait 20                                  frames
    click Marble                             click | doubleclick | rightclick | move <where> [Ctrl|Shift|Alt]
    drag gizmo:x +120,0 [hold]               drag | rightdrag | middledrag <from> <to>; hold, then: release
    key Ctrl+Z                               type "text"    wheel 2    hold W ... letgo W
    shot out.ppm                             exec <engine command>    list <part of a name>
    focus lost                               focus lost | gained: as if another window came in front
    expect field Marble Transform Position 0,0.8,6
    print selected

    waitfor building false                   copy <from> <to>        throw (as a bug would)

Places: a widget (`Dock/Scene/View@0.5,0.9` for a point in it), `world:x,y,z`, `gizmo:x|y|z|center`
(`gizmo:x@1` its end), `spline:point:<n>`, `ui:<Entity>@x,y` (an element of an interface that is edited),
`=x,y`, `+dx,dy`. Values: `project scene entities dirty playing state undo steps selected`,
`mode` (Normal, Maximized, Full Screen), `notice` (the full screen's, true or false),
`building built exporting exported reading`, `thumbnails` (being made: `waitfor thumbnails 0`), `type <Name>`, `panel <name>`, `parent <entity>`, `field|live <entity> <Type> <Field>`. A failed step prints
`[Script] FAILED`, and the last line counts them.

## Animations

A `.swimanim` file is movement as channels of keys (`Systems/Animation/ChannelClip.h`): text, one line a channel, read by the
game at run time and cooked by the export. A double click opens it: the character stands in the scene view, the **Animation**
panel has its keys. *New asset > Animation* makes one.

- **Time:** drag in the ruler, or type it. Space plays, Up and Down go to the keys before and after, Home to the start. A
  loop runs from 0 to 1, whatever its length in seconds.
- **Values:** a slider and a number for every channel, by group. A change is written as a key at the time shown; the square
  beside it adds or deletes that key. The filter finds channels.
- **Keys:** click (Shift or Ctrl for more), drag a box, or Ctrl+A; drag them to another time, Ctrl+C, Ctrl+X, Ctrl+V,
  Delete. A double click on a line adds one. The right mouse button has *Smooth*, *Linear* and *Hold*. The dots of a
  folded group stand for all its keys. Ctrl+V pastes at the time shown, in this or another clip; copied keys of one channel
  go to the channel whose line the pointer is on. A click with the right button on a line has *Paste Here*. Ctrl and the wheel zoom, Shift and the wheel go along; Alt drags without snapping.
- **Poses:** *Key Pose* writes all values here, *Copy Pose* and *Paste Pose* take them to another time or clip, *Paste
  Mirrored* and *Mirror Clip* swap left and right.
- **Joints:** click a dot on the figure. With the Move tool the joint and the two above it go where it is dragged; with any
  other it is turned (E). Both end up as ordinary keys, within the ranges of the channels.
- **Clip:** its length, how long it is blended in, the settings the game has for it, and events: *Add Event Here*, then
  its name, time and value; its mark can be dragged.

Undo, redo and save are the editor's. A file that a baker or somebody else writes is taken over while nothing here is unsaved.

The editor knows no characters. A project's plugin says who stands there: `editor.AddAnimationStage` with the channels
(`ChannelRig`: groups, ranges, what mirrors what), the characters, and functions that show one and give its joints
(`PluginAnimationStage` in `EditorPlugin.h`; `Editor/Plugin/AnimationFigure.h` has the skinned figure).
`Projects/SuperStrikers/Plugins/CastAnimation` and `Projects/ManCat/Plugins/CatAnimation` are two. Without one there are
the numbers and keys only, and a new channel is named under *Clip*.

A running game that reads its clips with `Engine::ClipFolder` takes over a saved one within a second or so. In one editor,
opening a clip stops the game that plays there: run it beside the editor, or in a second one, to see changes in it.

Agents have `animation_list`, `animation_read`, `animation_edit` and `animation_show`; then `screenshot` is the picture at
that time, `scene_save` writes the file, `history` undoes.

## Agents (MCP)

*Settings > Agent Access (MCP)...* switches it on; it is off by default. The server speaks MCP over
HTTP on 127.0.0.1 only (port 47310, or a free one), refuses other hosts and web pages, and wants a
token that is made anew at each start. The editor writes no agent's settings. The dialog has a button that
copies the command; for Claude Code it is

    claude mcp add --transport http swim-editor http://127.0.0.1:47310/mcp --header "Authorization: Bearer <token>"

As the token changes, it has to be given again after a restart. `--agent-connection=<file>` switches
access on for one run and writes address and token to that file, for scripts.

The tools (`App/AgentTools.cpp`) reach what the menus reach: projects, scenes, entities, components and
their schemas (`types_list`), materials, assets, prefabs, selection, history, the view, play and live
values, console, pictures (`screenshot` of the view or the window), build, export. Every change goes
through `EditSession` as one step labelled "Agent: ...", all of it or nothing, so a person sees and
undoes it. The status bar shows what an agent last did. Files that are written, renamed or deleted at once
say in their description that undo does not bring them back; deleted ones go to `.swim/Trash`.
`console_run` can do whatever the engine's console can. `asset_open` shows one asset by itself, as a double click
does, and `asset_close` goes back. `asset_preview` returns the picture of a texture, sound, material, model, prefab
or scene, up to the size asked for; models and materials from any side (`yaw`, `pitch`, `zoom`). `asset_duplicate` copies a file, and `asset_uses` says what names one.

Agents can also make assets, without another program:

| Tool | What it does |
|---|---|
| `model_make` | A `.glb` from a recipe: materials, and pieces (nodes) with bevelled boxes, cylinders, lathes, extrusions, tubes, tori, loose meshes, mirrored or repeated |
| `texture_make` | A `.png` from layers: gradients, noise, bricks, stripes, spots, shapes; as colour, normal or surface map. The answer shows it |
| `material_set` | A `.swimmat` that uses them |
| `data_types`, `data_create`, `data_set` | Data assets of the types the game's code has; `data_set` also while it plays |
| `assets_bake` | Runs the project's own makers of assets ([Baking](Baking.md)), for what a recipe cannot say |

The recipe stays in `Tools/Recipes/<path>.json`, so that whoever goes on from there changes a number and makes the file
anew. A file that is there already is replaced only with `replace`, and the old one goes to `.swim/Trash`. The format is
in the tools' descriptions and in `Source/Tools/AssetBaker/AssetRecipe.cpp`; a word it does not know is an error that
lists the known ones.

A person has *Build > Make Assets* for the project's makers, and can put any other `.glb` or `.png` in a file's place.

## Export

*File > Export Game...* or the tool `export`. It builds the code, reads every scene of the project,
collects what they use, cooks it, and writes a folder that runs on its own:

    My Game.exe  Game.swpk  Engine.swpk  Assets/Fonts/  Exported.json

- Only used assets are taken along, with what they refer to themselves; all interfaces and data assets are. A file that code opens by name goes into *Always export* in the
  project settings; the dialog says which files stayed behind.
- `Exported.json` lists each written file with its hash. An export replaces only files that are on
  that list and unchanged; if anything else is in its way it stops before it touches one, and names
  it. Nothing is ever deleted that no export wrote.
- Everything is written to a folder beside it first and moved at the end.
- Scenes with a streaming cell size are cut into cells again. Roots with cameras, behaviours or moving
  bodies are put into the cell that is always there, because code may look for them.
- The player has no editor code. Its settings and logs go to the user's data folder, under the
  company and name of the project. The build cuts this computer's folders out of the texts in the
  program (`SwimModuleSdk cut-paths`; the libraries' checks hold whole paths).
- DLSS and frame generation are taken along when the project says so (*Export DLSS* in the project's
  settings): their files are 116 MB. Without them the player draws without and says nothing.

## Large scenes

10,000 entities, 1600x900, Release, RTX 4070 Laptop, the same within noise on both renderers. A
frame of the whole editor takes 1.8 ms, 2.5 to 4 with all of them selected. The longest single
frame, in ms: opening 54, selecting one 12, selecting all 87, moving all 12, duplicating all 77, deleting all
38, undo of that 51, playing 47, stopping 51, saving 32. Outlines are drawn for the first 500 selected.

In a crowded scene the icons of far entities are left out, and those of bare collision boxes sooner than
others; what is selected always has its icon.

## Limits today

- Windows only: loading game DLLs and the SDK are written for MSVC.
- An SDK that works without this source tree does not exist.
- One scene at a time, one scene view, panels float inside the main window only.
- Models are picked by their box.
- While the game is in another scene than the edited one, its entities are not listed.
- An exported game has no icon of its own, no installer and is not signed.

## What was looked at

- Undo: Unreal's transaction buffer snapshots objects through reflection and groups nested scopes; its
  weak spot is state outside of it. Mozilla's editor notes say the same from the other side: a change
  that goes round the transactions breaks the whole history. Hence one session and whole records.
- Saved data across class changes: named or numbered fields with versions (the Banshee and O3DE
  serialization notes); Unity prefabs store a source and a list of changed fields. Our files store set
  fields by name, which is the form overrides need.
- Streaming: Unreal's World Partition (grid cells, sources, things that refer to each other in one
  cell) and its predecessor's rule of a time limit per frame; hence cells, whole subtrees, slices.
- Code reload: load a copy so that the linker can write the original, keep state out of the module,
  and expect vtables, statics and threads in it to be the trouble (Our Machinery, Exile, handmade.network).

Sources: [Unreal transactions](https://forums.unrealengine.com/t/deep-dive-on-unreal-undo-redo-transaction-system/2688186.md),
[Mozilla undo](https://www.mozilla.org/editor/undo),
[Banshee serialization](https://gamedev.net/tutorials/programming/engines-and-middleware/banshee-engine-architecture-rtti-serialization-r3910),
[O3DE versioning](https://docs.o3de.org/docs/user-guide/programming/components/reflection/serialization-context/versioning/),
[World Partition](https://dev.epicgames.com/documentation/en-us/unreal-engine/world-partition-in-unreal-engine),
[UE3 streaming](https://docs.unrealengine.com/udk/Three/ContentStreaming.html),
[DLL reloading](https://ruby0x1.github.io/machinery_blog_archive/post/dll-hot-reloading-in-theory-and-practice),
[Exile](https://thenumbat.github.io/Hot-Reloading-in-Exile). Most were read as search summaries only,
so read the pages themselves before leaning on a detail.

## M4: Takedown Rush

`Projects/TakedownRush`: ten courses as scenes, a scene that starts the menu, cars, paints and handling as
files. What is in them: `Projects/TakedownRush/Docs/TakedownRushTracks.md`. How it fits together:

- `Source/Racing/CourseScene` has the components and settings, and turns a document into the `CourseDesign`
  that the generators always worked from (`ReadCourse`), and back (`WriteCourse`). The generators did not change.
- `Source/Racing/RaceFiles` is where the game reads its files from: the project, given by the editor, the
  player or a tool.
- `Source/TakedownRush.cpp` says what is registered; `Source/CourseBuilder` has two builders, one that shows the course
  while it is edited and one that starts the race when it is played. `Source/Racing` is the race and
  all that is generated for it, `Source/Scenes` its screens.
- `Tools/RacingTools` (`TakedownRushTools`) is its command line and an MCP server; `Plugins/RacingTools` the same in the editor.
  `TakedownRushTools convert <folder with the old text files> <project folder>` made the scenes from
  `Tools/RacingTools/Tracks`. It leaves scenes alone that are there, unless `again` is given.

What a person changes without a compiler: roads, routes, jumps, tunnels, water, hills, landmarks,
billboards, takedown spots, what stands beside the road, own models, lights and particles, sky and light, race rules,
cars, paints, handling. What still needs C++, because it is a new thing to do and not another number:
a new kind of jump show, landmark, scenery or car body (each is a generator), more than ten courses, ten cars or 22 paints (they are the sizes of
arrays), how rivals drive, scoring and the rules of the modes, the screens of the game and the cameras.

A scene setting can say with which component it is of use (`TypeOptions::OnlyWith`), and a component which
settings it replaces (`Replaces`): a course does not show the engine's *Sky*, for it has its own.

Not done: the generated scenery is made as a whole after each change, not only near it. The material a person
edits but has not saved is not in the race yet. What is picked on the game's menu goes before *Race
Rules*. The game's swipe between two screens is a plain cut inside the editor.

Comparing two builds of the race: a race run with `--fixed-delta` repeats to the last digit, but only from the
same start. The screen it is started from and the time it is started at can change the first wreck, and with it the rest, so start both builds
the same way and try more than one start before calling a difference a change. The pictures of `racing_tour` behave
the same (rain, leaves and clouds are at another moment).

A project keeps settings and progress in a user folder of its own name. What was found and set in the old
`Swim Engine.exe` comes along once (*Older settings*, see Projects).

## M5: every demo a project

Done: all of them. The engine's CMake builds none, and no file of the engine, the editor or the player names one.

| Project | What is in files, and what is C++ |
|---|---|
| `MarbleRun` | The sample. All in the scene, with small behaviours |
| `TakedownRush` | Above, and `Docs/` |
| `SuperStrikers` | `Docs/SuperStrikers.md` |
| `PathTracingLab` | The room is the scene; one behaviour has the keys |
| `WaterPlayground` | The sea and what floats is the scene; one behaviour for the explosions and what F drops |
| `Sandbox` | The halls are scenes and materials; the panel, its commands and the GPU features (boxes, water, culling) are C++. The flight over the terrain for profiling is a C++ scene. `Docs/Sandbox.md` |
| `Portals` | The menu and the lab are scenes; the endless chambers are designed by C++ from a scene with their seed. `Docs/Portals.md` |
| `ManCat` | The city is generated, with its fights, chairs, start, weather, moves and rules in the scene. `Docs/ManCat.md` |

The old demo program, `Swim Engine.exe`, and `Source/Game` are gone. The Swim Client embeds the engine library.

### What the demos share, or have more than once

What the games needed to part is in the engine now, with neutral names and once. Also there for that: `Engine/Jobs/HelperTasks`
(work on several threads that can be given up) and `LoadTimer`. The rest is a list of what could follow; merging noise
or colour curves would change pictures and generated tracks, so each game keeps its own.
`Racing/` is in `Projects/TakedownRush/Source`, `Strikers/` is `Projects/SuperStrikers/Source`, and the files that begin
with `ManCat` are in the folders of `Projects/ManCat/Source`.

| What | Where |
|---|---|
| Graphics profiles (Low to SWIM, each option, Custom remembered) | Done: `Engine/Runtime/GameGraphics`. A game asks for its set by prefix and title; the names of the saved variables are as they were |
| Pause screen and settings pages | `Engine/Runtime/ThemedPause` for all. The rows of the menus themselves are still made three times (`Racing` `struct Row`, `StrikersRows`, `SandboxHud`): their layout differs in more than style |
| Screen changes | Done: `Engine/Runtime/ScreenSwipe` |
| Music | Done: `Engine/Runtime/MusicPlayer`; each game names its own folder variable |
| Volumes | Done: `Engine/Runtime/Volumes` (variables still `demo_volume*`: settings are saved under them). The start-up film plays at this volume |
| Loading cards | `Engine/Runtime/LoadingCard`: tips, bar, holding, fading, a new interface; how it looks is a UI prefab. Racing and Man Cat are drawn on it; Super Strikers has its own |
| Type and text of the interface | Not moved. Three sets of fonts, `TextOptions` and labels: `Racing/RaceFonts`, `ManCatUi`, `Strikers/Ui/StrikersKit`. Proposed: Engine, `Systems/UI`: a theme (faces, colours, text options) and label helpers |
| Input | `Engine/Input/ActionMap`: named actions that a person can bind anew. `Engine/Input/PressRepeat`: fresh presses, the repeat of held directions and the dead zone, for `RaceInput`, `StrikersInput` and `ManCatInput`, which read the devices themselves. What each button does stays with the games |
| Entities from code | Done: `Engine/Runtime/Spawning` |
| Hash, noise, fbm | Not moved. 9 files: `Sandbox` (`CullDemo`, `ProfileTerrain`), `ManCatCity`, `ManCatRig`, `Racing/{RacingTextures,SceneryTextures,TrackLand,Showreel,RaceFonts}`, `Strikers/{Art/CastSculpt,Art/StadiumKit,Play/PitchThings,Ui/StrikersArt}`. Proposed: Engine, `Math/Noise.h`. The results differ in their bits, and generated tracks and textures depend on them: move one at a time and compare |
| Smooth steps and following | Done: `Engine/Math/Easing`. `Racing/RaceCar` keeps an `Approach` that eases, `Sim/SimMath` of Super Strikers its own mathematics (matches repeat exactly), and `1 - exp(-rate * dt)` is written out in many places: `FollowShare` is that, for new code |
| Random numbers | `Engine/Math/Dice`: the same numbers everywhere, for Takedown Rush's races, places and sounds. `Sim/SimMath` has its own (matches repeat exactly), and `std::mt19937` with `std::uniform_*` is left where changing it would change results |
| Colour | Not moved. The engine has `SrgbToLinear`; `Strikers/{Art/CastFigures,Art/StadiumKit,Play/MatchFx,Play/PitchThings,Ui/StrikersShowcase}` have a `Linear` with the power 2.2 instead. `Hex` twice: `ManCatCity`, `Strikers/Art/CastModelsKit`. Proposed: The engine's, with `Hex` beside it. The two curves differ a little, so colours would shift |
| Building meshes | `Engine/Runtime/Procedural`: `FlatMesh`, `UvMesh`, and `PreparedContent` (materials and meshes prepared by helpers). A finished `FlatMesh` can be a file, so that a game can use a shape without the code that made it (the wrecks in the scrapyard of Super Strikers come from Takedown Rush that way). `CastSculpt`, `CastMesh` and the makers of Man Cat stay theirs |
| Detail levels of generated scenery | Done: `Engine/Systems/Renderer/Runtime/MeshDetail` |
| Painted textures | `Engine/Runtime/Procedural/SurfaceTextures`: the images, ground, concrete, facades, planks, palettes, with the four detail pictures each game has in its `Assets/Textures/Surfaces`. Pictures only one game has stay with it |
| Camera: shake, following, look around | Not moved. `Racing/RaceCamera`, `ManCatPlayer` and `ManCatScenes`, `Strikers/Play/MatchCamera`, `Racing/Showreel`. Proposed: Engine, `Systems/Camera`: shake and damped following as components. The rules of each camera stay |
| Effects | Not moved. `Racing/{RaceFx,WreckFires}`, `Strikers/Play/MatchFx`, `ManCatActors`, `PortalSceneEffects` of Portals: particles set up in code. Proposed: An effect asset for the engine's particles, so that a person tunes them |
| The look of a scene (sky, sun, grade) | Not moved. `Racing/RaceLook`, `ManCatLook`, `Strikers/Art/MatchLook`; each puts settings and render features in and takes them out again. Proposed: The editor's scene settings (Sky, Look) already do it: the games should write those |
| Autopilots and laboratories for tests | Not moved. `ManCatAutopilot`, `Racing/RaceDirector`, `Strikers` (`CastLab`, `StadiumLab`, `StrikersNetLab`). Proposed: They stay with the games |
