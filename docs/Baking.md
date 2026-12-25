# Baking: how a project makes its assets

A game loads files. It does not work out a mesh, paint a picture or synthesise a sound while it
starts. Code that does such things is a tool: it runs on the machine of whoever makes the game, and
what comes out is an asset like any other. It can be opened, looked at and replaced by a person's own
file.

```
Tools/Bake/*.cpp  ->  <Game>Baker.exe  ->  Assets/Models/*.glb, Textures/*.png, Materials/*.swimmat, Sounds/*.wav
                                            |
                                            +-> cooked once per change (.swim/Cooked), packed by an export
                                            +-> shown by scenes and prefabs, or placed by game code
```

## The baker

```cmake
swim_add_game_baker(MyGame SOURCES Tools/Bake/Main.cpp Tools/Bake/Crates.cpp)
```

```cpp
#include "Tools/AssetBaker/AssetBaker.h"

void Bake(Swim::AssetBaker::Baker& baker)
{
	baker.AddPicture("Textures/Wood.png", [] { return PaintWood(1024); });
	baker.AddText("Materials/Wood.swimmat", [] { return MakeWoodMaterial(); });
	baker.AddModel("Models/Crate.glb", [](Swim::AssetBaker::ModelBuilder& model)
	{
		const auto wood = model.AddMaterial("Materials/Wood.swimmat", { 0.5f, 0.3f, 0.2f, 1.0f });
		model.AddNode("Crate", model.AddMesh("Crate", MakeCrate(), wood));
	});
	baker.AddPhoto("Textures/Rock.jpg", [] { return PaintRock(2048); }); // With grain: far smaller than a .png.
	baker.AddSound("Sounds/Thud.wav", [] { return MakeThud(); });
}
```

Give every model a file of its own. Many small ones that code asks for together go into a folder, made by one function
with a node for each:

```cpp
baker.AddModelFolder("Models/Boats", [](Swim::AssetBaker::ModelBuilder& model)
{
	model.AddNode("Tug", model.AddMesh("Tug", MakeTug(), steel)); // Models/Boats/Tug.glb
	model.AddNode("Raft", model.AddMesh("Raft", MakeRaft(), wood)); // Models/Boats/Raft.glb
});
```

The game reads it with `GetKit("Models/Boats")`, a kit with all of them (`Find("Tug")`), from a project folder or an
exported pack. A model dropped into the folder by hand is in the kit too. One that the function no longer makes is
deleted by the next run, unless somebody changed it.

The target is `MyGameBaker`, in `.swim/Binaries`:

| | |
|---|---|
| `MyGameBaker` | everything; writes only files that changed |
| `MyGameBaker Models/* Textures/Wood.png` | some of it |
| `--list`, `--check` | what there is; what would change |
| `--overwrite` | also files that somebody changed by hand |

Tracks, terrain and buildings take `model.SetCompressed(true)`: their large meshes are then stored in Draco's form,
several times smaller. Places move by up to a millimetre, and vertices come back in another order, so not for a mesh whose vertices code counts.

`Tools/Bake/Baked.json` remembers what was written. A file that somebody has changed since is theirs:
the baker leaves it alone and says so. Functions run on several threads at once, so they must not
write to anything they share. The same input has to give the same bytes: use fixed seeds.

In the editor, **Build > Make Assets** builds the baker and runs it. What is open follows,
and the scene files that use a prefab it made are brought up to date (a baker started by hand does not do that). Agents
have `assets_bake`. For a single model or picture they need no code: `model_make` and `texture_make` ([Editor](Editor.md)).

Where a shape follows from something a person edits (a road, the size of a pitch), the baker reads
the scene file, and the editor's Make Assets is to be run after an edit, as other engines bake light.

## Animations

Movements can be baked too: `.swimanim`, channels of keys (`Swim::Animation::WriteChannelClip`), which people go on editing in the
Animation panel ([Editor](Editor.md)). The game reads a folder of them with `Engine::ClipFolder` and takes over a changed
file while it runs. Super Strikers and Man Cat do it so.

## Materials

A glTF material whose name is a path of the project (`Materials/Wood.swimmat`) *is* that file. All
models that name it share it, and changing the file changes them all. Any other name uses what the
`.glb` says itself.

A `.swimmat` can do what `MaterialDesc` can: cut-out and transparent surfaces, unlit ones, pixel art
and atlases, how rain shows, moving water, ground without a visible tile, car paint. `SurfaceTexture`
is glTF's: occlusion in red (white where there is none), roughness in green, metal in blue.

`CutOut` materials get small copies that keep covering as much as the picture does, so that leaves and
nets do not thin out from afar.

## Skies

`GetContent()->SetSkyPicture("Textures/Sky/Storm.png")` puts a picture round everything: six square
faces side by side, right, left, up, down, ahead (-Z) and behind, each as seen from inside. It answers
true once the sky is there, and `""` takes it away. A scene file has the same as *Sky > Picture*.

## Using a model

| What it is | How |
|---|---|
| Something that stands in a scene | An entity with a **Model** component in the scene file. `Fixed` for what never moves. Parts with one material become one mesh. |
| The same with lights, colliders, particles | A prefab, placed in the scene |
| Pieces that code places (wheels, props, bodies) | `GetContent()->GetKit("Models/Props.glb")`: every node by name, with its meshes and material sets |
| Something with a skeleton | A kit: `ModelPiece::Skins`, for `SkinnedMeshRenderer` |
| Triangles that code bends or measures | `GetKit(path, true)`: `ModelPiece::Geometry` |
| A material that code varies (a team's colour) | `GetMaterialDesc(path, desc)`, change it, `Materials->Create(desc)` |
| A picture for an interface | An Image in the interface's prefab, or `GetPicture` |

```cpp
// Behind the loading screen: ask, wait, use.
Engine::SceneContent* content = GetContent();
const Engine::ModelKit* kit = content->GetKit("Models/Props.glb"); // Null until it is read.

if (content->GetPendingCount() == 0 && kit)
{
	const Engine::ModelPiece* keg = kit->Find("Keg");
	renderer.Parts = keg->Parts;
}
```

Reading, grouping by material and detail levels happen on helper threads. The main thread hands over
finished meshes for a few milliseconds each frame. `Preload(path)` starts early; `Release(folder)`
gives back what a place needed. Detail levels are made while cooking, and for a mesh of many separate
pieces the small ones are left out from afar.

Kits, skies and other files that only code names have to be in the project's `alwaysExport` (a folder is
enough); what scenes, prefabs and models name is found by itself.

## What stays code

What depends on the moment: cloth, nets, ropes, particles, damage to a car's body, layouts that are
different each time. Their materials and the shapes they start from are still files.
