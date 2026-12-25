# Data assets

A data asset is a file with fields: a weapon, a car, a level's rules, a list of tips. The game declares a C++ struct
once; people then make as many files of it as they like in the editor, change them in the inspector, drag them onto
fields, and the game reads them as that struct. There is one kind of file for all of them, `.swimdata`, and it says
itself which type it is of. Nobody writes a file format, a reader or an editor for it.

Things that stand in a scene are entities; one that is used again is a prefab. A data asset has no place in the world.

## An example

```cpp
#include "Engine/Systems/Project/DataAssets.h"
#include "Engine/Systems/Project/GameModule.h"

struct Shot { std::string Name; float Damage = 1.0f; };

struct Weapon
{
	std::string Name;
	float Reload = 1.0f;
	glm::vec3 Trail{ 1.0f };
	std::vector<Shot> Shots;              // Parts with fields of their own, one or a list.
	Engine::AssetPath Model;              // A file.
	Engine::DataRef<Weapon> Upgrade;      // Another data asset.
};

struct Turret { Engine::DataRef<Weapon> Held; };   // A component that names one.

SWIM_GAME(MyGame)
{
	types.Struct<Shot>("Shot").Field("Name", &Shot::Name).Field("Damage", &Shot::Damage);   // Before what uses it.
	types.Data<Weapon>("Weapon", { .Category = "Combat/Weapons", .Tooltip = "What a turret fires.", .Tint = 0xf2a65f })
		.Field("Name", &Weapon::Name)
		.Field("Reload", &Weapon::Reload, { .Tooltip = "Seconds.", .Min = 0.05 })
		.Field("Trail", &Weapon::Trail, { .Flags = Engine::FieldFlags::Color })
		.Field("Shots", &Weapon::Shots)
		.Field("Model", &Weapon::Model, { .Extensions = ".glb" })
		.Field("Upgrade", &Weapon::Upgrade);
	types.Component<Turret>("Turret").Field("Held", &Turret::Held);
}
```

`Category` is the place in the menus (*Create > Data > Combat > Weapons > Weapon*), `Label` the name shown there if it
is another one, `Tint` the colour of its icon. Fields are those of components: ranges, choices, tooltips, `OnlyWhen`.

## Reading them

```cpp
Engine::DataAssets& data = scene.GetContent()->GetData();

Engine::DataHandle<Weapon> held = data.Load(turret.Held);   // Begins to read it on a helper thread.

if (const auto weapon = held.Get())                         // Null until it is there.
{
	Fire(weapon->Shots.front().Damage);
}

for (const auto& each : data.LoadFolder<Weapon>("Weapons")) // All of a type; reads them now.
```

- A file is read once, however many ask for it. `LoadNow` waits; use it while loading, not in the middle of a game.
- `Get` gives a snapshot that never changes. When the file or its fields in the editor change, the next `Get` gives the
  new one, so do not keep the pointer for longer than a frame, or compare `GetVersion` to notice a change.
  `DataAssets::GetRevision` rises when any of them changed.
- `Load`, `LoadNow` and `Get` are for any thread.
- `GetError` says what is wrong with a file, by its name and the field's; it is also in the console. A field that does not
  fit keeps its default, and a file that cannot be read any more leaves the last good object in place.
- Tools and tests that run no scene make a `DataAssets` of their own from a `TypeRegistry` and `ProjectFiles`.

## When the struct changes

Fields are stored by name. A new field has its default in old files; the value of one that is gone stays in the file and
is not read. A field that is called something else now says so:

```cpp
.Field("Reload", &Weapon::Reload, { .FormerNames = { "Cooldown" } })
```

`FormerNames` works for components and parts too. For anything else raise `Version` and change the fields in `Upgrade`, as
for components. Files of a type that no code has (the game was not built, or the type is gone) are left as they are, and
come back with it.

## In the editor

- *Create > Data* in the menu of the Assets panel makes one and lets you type its name.
- Its fields are in the inspector, with undo, and are saved with the scene. They can be changed **while the game plays**:
  the game has the new values at once, and unlike changes to entities they stay when it stops.
- A field that names a data asset takes only those of its type, dropped on it or chosen from the list.
- Moving or renaming a file changes what refers to it. *Find Uses* lists that.
- Agents have `data_types`, `data_list`, `data_get`, `data_create` and `data_set`.

## The file

```json
{
  "$Type": "Weapon",
  "Reload": { "Float": 0.4 },
  "Upgrade": { "Asset": "Weapons/Big Gun.swimdata" }
}
```

The same text as a `.swimmat`, with `$Type`, and `$Version` when it is not 1. An export takes all data assets of the project
and what they refer to, as the bytes scenes are made of; `ReadFields` (`SceneFile/SceneFile.h`) reads both forms. The test
every project has (`FindProjectProblems`) checks their fields and references.

Large tables of numbers that a program bakes do not belong in one: every value is written out by name.
