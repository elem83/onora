# o0 plan

## What is o0?

o0 is a language serving as a proof of concept of a planned onora-onoralang interop system.

it compiles our ECS DSL into a shared library containing the system scheduler, generated LLVM kernels, and C ABI entry points. entity storage lives in an engine owned arena, passed in at dsl_init, so the .so can be unloaded and reloaded without losing gameplay state.


## Decisions

### The DSL is the ECS

the DSL owns:
- entities and EntityId allocation
- components
- archetype/entity storage layout and chunking
- systems and system execution (BUT THE ENGINE CALLS THESE. they are just _run_ by the DSL)
- command buffers
- dirty bitsets
- game state

the engine does not own gameplay entities.

### The Engine becomes a Hardware Abstraction Layer

the engine owns:
- GLFW window
- renderer
- input polling
- camera upload
- Jolt world and stepping
- UI (ImGui) — exposed to DSL via engine.ui.*
- scene JSON parsing and scene lifecycle
- audio backend
- the arena’s underlying memory (mmap’d, engine owned)
- profiling
- hot reload triggering

the engine depends on the DSL's ABI. the DSL depends on the engine's abi. 

the engine never handles DSL EntityIds. It only deals with batch local indices during scene spawn, and opaque scene_handles otherwise.

```
Runtime
      |
      v
SceneManager (engine)
      |  parses .scene.json
      |  produces EntitySpawnDesc[]
      v
dsl_scene_begin(scene_handle)          <- DSL callback
dsl_scene_spawn(entity_desc) x N       <- DSL callback per entity
dsl_scene_end(scene_handle)            <- DSL callback
      |
      v
DSL creates entities, attaches components
```

unload: SceneManager (engine) -> dsl_scene_unload(scene_handle) -> DSL despawns tracked entities

the DSL can also request scene changes

```
engine.scene.load("levels/boss.scene.json");
engine.scene.unload(current_scene_handle);
```

## What Does the o0 Compiler Do?

parsing, resolving imports, typechecking, lowering to IR, emitting .o files, linking to a final .so file

## What Happens to `entt`?

**entt is removed**.
no entt::registry for gameplay entities, no gameplay components defined in C++ and no C++ gameplay systems.

## What is an LLVM Kernel?

an LLVM kernel is a generated LLVM IR function implementing one system.

```
component Position {
    x: f32,
    y: f32,
}

component Velocity {
    x: f32,
    y: f32,
}

component Enemy {
    speed: f32,
}

resource Time {
    dt: f32,
}

#[parallel]
system movement(
    q: query (&mut Position, &Velocity),
    time: &Time,
) {
    for e in q {
        e.Position.x += e.Velocity.x * time.dt;
        e.Position.y += e.Velocity.y * time.dt;
    }
}
```

the system `movement` can become a `movement_kernel` in the IR.

## Non Goals for o0

- making it a general purpose programming language
- a garbage collector
- a borrow checker
- a language server
- a debugger
- a visual scripting layer
- reflection for arbitrary C++ types
- no migration hooks for hot reload (layout change drops state, no field migration)
- no mid frame hot reload (only at stage boundaries)

## Hot Reload Idea

the .so is a black box. if gameplay state lives inside it, dlclose kills the game. so state must live outside

Design:
    Engine mmaps a large arena at startup (e.g. 512 MB, growable). This memory is owned by the host process, not the .so.
    Engine passes the arena pointer, size, and expected_layout_hash to dsl_init (see o0spec §ABI, DslHostInfo/DslInitResult).
    DSL allocates its archetype storage, component arrays, resource tables, command buffers, and dirty bitsets inside that arena.
    On reload (only at stage boundaries):
        Engine calls dsl_prepare_reload() -> DSL flushes pending commands, finishes frame cleanly.
        Engine calls dsl_shutdown() -> DSL frees DSL-side state, keeps engine-owned arena memory intact.
        Engine dlcloses old .so.
        Engine loads new .so.
        Engine calls dsl_init again with the same arena and the new expected_layout_hash.
        dsl_init returns a DslInitResult:
            Path A (match, DSL_INIT_OK): expected_layout_hash == dsl_get_layout_hash().
                DSL adopts existing archetypes, resumes. Every component array, resource,
                entity, command buffer, dirty bitset in the arena survives.
            Path B (mismatch, DSL_INIT_ERR_LAYOUT_MISMATCH): layout changed.
                Engine calls reset_arena() (zero arena header), re-calls dsl_init
                (now DSL_INIT_OK on the fresh arena), then engine.reload_current_scenes()
                (re-parse JSONs → dsl_scene_begin / dsl_scene_spawn / dsl_scene_end) and resumes.
                Prior runtime state is dropped; scenes are re-spawned from source.
        Only an ABI version mismatch (DSL_INIT_ERR_ABI_MISMATCH) refuses the load.
        A layout hash mismatch never refuses reload; it takes Path B.

every component array, resource, entity, command buffer, dirty bitset and all in the arena survive the hotreload on Path A.

on Path B (layout hash mismatch), the engine resets the arena and re-spawns scenes, ie, state isnt preserved. 
