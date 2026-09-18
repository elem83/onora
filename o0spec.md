# o0 spec

Notes:
- Attributes use `#[...]` form: `#[stage(Update)]`, `#[parallel]`, `#[render]`.
- All handles crossing the FFI are `u64` (opaque engine-side index+generation packed into 64 bits).
- DSL-side `Handle[Mesh]` / `Handle[Material]` lower to `u64` at the ABI.

## Primitive Types

```
bool
i32
u32
i64
u64
f32
f64
usize
```

## Builtin Types
```
Vec2
Vec3
Quat
Mat4
```

memory layouts must be explicit with no hidden padding.

## EntityID

a u64.
low 32 bits: entity index
high 32 bits: generation

## Handles

handles are nominal typed integers.

```
struct Handle<T> {
    index: u32,
    generation: u32,
}
```

eg:

```
Handle[Mesh];
Handle[Material];
Handle[Audio];
```

same memory layout but during compile time, Handle[Mesh] is different from Handle[Material]

## Components

components are plain C structs like thing (they lower to plain C struts)

```
component Position {
    x: f32,
    y: f32,
    z: f32,
}
```


allowed fields:
- primitives
- Vec2
- Vec3
- Quat
- EntityId
- handles
- fixed size arrays of allowed POD types

banned fields:
- strings
- dynamic arrays
- maps
- pointers
- references
- closures
- GC objects (not an issue since no GC in o0)

builtin components

```
component Transform {
    position: Vec3,
    rotation: Quat,
    scale: Vec3,
    parent: EntityId,
    world: Mat4,
}

component Parent {
    parent: EntityId,
}

component PhysicsBody {
    body_id: u64,       // opaque Jolt body handle
    valid: bool,
}

component Rigidbody {
    shape: u8,          // 0=box, 1=sphere, 2=capsule, 3=cylinder
    half_extents: Vec3,
    radius: f32,
    height: f32,
    is_static: bool,
    restitution: f32,
    friction: f32,
    mass: f32,
}
```

## Tag Components

zero sized components are allowed.

```
component Dead {}
component PlayerTag {}
component EnemyTag {}
```

## Resources

resources are global singletons.

```
resource Time {
    dt: f32 = 0.0,
    elapsed: f32 = 0.0,
    frame: u64 = 0,
}

resource GameState {
    score: u32 = 0,
    health: i32 = 100,
    wave: u32 = 1,
    game_over: bool = false,
}
```

rules:
- &T means readonly
- &mut T means mutable
- resources are not entities
- resources are not stored in archetype arrays

they can have HashMaps or Strings or Vecs etc

builtin physics events resource (replaces any drain callback):

```
resource PhysicsEvents {
    events: [DslEvent; 512],
    count: u32,
}

struct DslEvent {
    type: u32,      // 0 = collision, 1 = trigger, ...
    entity_a: EntityId,
    entity_b: EntityId,
    px: f32, py: f32, pz: f32, // contact point
    impulse: f32,
}
```

- the engine appends collision/trigger events into `PhysicsEvents.events` during `physics_step`.
- DSL systems read it as `events: &PhysicsEvents` (never `&mut`, except the builtin sync systems that clear it).
- it is cleared at the start of each `FixedUpdate` flush by generated code.

planned builtin resourcs for o0:

```
resource Time {
    dt: f32,
    elapsed: f32,
    frame: u64,
}

resource FixedTime {
    dt: f32,
}

resource HierarchyIndex {
    children: HashMap<EntityId, Vec<EntityId>>,
    dirty: bool,
}
// a __hierarchy_maintain system runs in PreUpdate to keep it consistent.
```

## Systems

systems are the only primary execution unit.

```
#[stage(Update)]
#[parallel] // error if it couldnt be parallelized
system apply_gravity(
    q: query (&mut Velocity),
    time: &Time,
) {
    for e in q {
        e.Velocity.y -= 9.81 * time.dt;
    }
}

system enemy_ai(
    enemies: query (&mut EnemyTag, &mut Transform, &PhysicsBody),
    players: query (&Transform, &ActiveCameraTag),
    time: &Time,
) {
    for p in players {
        let px = p.Transform.position.x;
        let pz = p.Transform.position.z;
        for e in enemies {
            // uses px, pz
        }
    }
}
```


## Query Syntax

```
query (&mut Position, &Velocity) with EnemyTag, without Dead
```

inside a `for e in q` loop, field access uses `e.Component.field` form,
and `e.id` yields the `EntityId` (`u64`) of the current entity:

```
for e in q {
    e.Position.x += e.Velocity.x * time.dt;
    let id: EntityId = e.id;
}
```

### Conflicting Queries

```
q1: query (&mut Position),
q2: query (&mut Position),
```

a compile error. a single system cannot mutate the same component through two queries 

## Commands

commands mutate entity structure safely

some commands for o0
```
cmds.spawn()
cmds.insert(e, Component {})
cmds.despawn(e)
```

for o0, we need the function to take it as an arg.
but later, we can make commands specific expressions.

and if a function has those expressions, then we implicitly pass a cmd arg and thse expressions call that passed "command" struct.

commands are deferred.
they are applied after the current stage finishes.

pending spawn IDs:
- `cmds.spawn()` returns a pending spawn ID immediately (usable within the same system).
- the pending ID can be used with `cmds.insert(pending_id, ...)` before flush.
- it resolves to a real `EntityId` at flush time; reading it via `world.get` before flush is an error.

flush order:
- each system writes to its own per-system command buffer (plus one buffer per worker thread for `#[parallel]` systems).
- after the stage finishes, buffers are merged in system registration order (within a system, in deterministic thread order).
- spawns apply before inserts/despawns from the same buffer, in emission order; cross-system ordering follows registration order.

per-system buffers:
- buffers are isolated: two systems in the same stage never share a buffer.
- this is what lets two systems that both use commands run in parallel (see Scheduling).
- `world.get_mut` / random access does not observe unflushed commands.

## System Stages

systems are attached to stages.

```
#[stage(Startup)]
#[stage(PreUpdate)]
#[stage(Update)]
#[stage(PostUpdate)]
#[stage(FixedUpdate)]
```

for now, we do not suppor user defined Render systems.
rendering is handled by generated render gather code.

## Stuff About ||ism

parallelism is decided by dependency analysis on the whole schedule.

for every system, compute:
    reads_components: Set<ComponentId>
    writes_components: Set<ComponentId>
    reads_resources: Set<ResourceId>
    writes_resources: Set<ResourceId>
    uses_commands: bool

two systems in the same stage may run in parallel iff:
    writes_components disjoint
    writes_resources disjoint
    no read/write conflict on same component/resource
    if both use commands, their command buffers are separate and merged in registration order

any function that takes &mut World or calls get_mut poisons the entire system's parallel scheduling

the `#[parallel]` attribute errors if parallelisation failed. the scheduler computes the actual graph.

## Per Thread State

- each worker thread has its own command buffer and dirty bitset.
- after the stage, per-thread buffers are merged in deterministic thread order into their system's buffer;
  per-system buffers are then merged in system registration order.
- dirty bitsets are OR’d.

## Entity Random Access

for rare operations (raycast hits, event driven logic), random access is allowed:

```
let e = events[0].entity_a;
let mut tag = world.get_mut<EnemyTag>(e);
tag.hitFlash = 0.12;
```

Rules:
- world.get<T>(e) reads
- world.get_mut<T>(e) writes
- calling get_mut disqualifies the system from the fast path parallel scheduler; it runs in a serial "mutating access" lane
- returns Option<T> if entity may not exist
- this is a slow path, use it sparingly

## Stuff 

```
let
let mut
if
else
while
for e in query
break
continue
return
fn
struct
enum
impl
```

recursion allowed
generics allowed, monomorphized
closures: monomorphized, no boxing, no dyn
no runtime dispatch

builtin math funcs:

```
abs
min
max
clamp
sqrt
exp
sin
cos
mix
length
normalize
dot
cross
```

## Engine Intrinsics

the dsl talks to the engine through builtin namespaces.
these lower to c abi callbacks.


### Logging

```
engine.log("hello");
```

### Input

```
engine.input.key_down(key)
engine.input.key_pressed(key)
engine.input.mouse_delta()
```

eg:

```
if engine.input.key_pressed(Key::Space) {
    // jump
}
```

key enum
```
enum Key {
    Space,
    LeftShift,
    LeftControl,
    W,
    A,
    S,
    D,
    R,
    MouseLeft,
    MouseRight,
}
```

### Physics

some simple jolt hooks.
the compiler generates three builtin systems; users do not define them:

```
#[stage(PreUpdate)]
system __physics_create(
    q: query (&Rigidbody, &Transform, &mut PhysicsBody),
) // creates a Jolt body for every entity with Rigidbody but no valid PhysicsBody.
  // runs first in PreUpdate, before user systems.

#[stage(FixedUpdate)]
system __physics_push_kinematic(
    q: query (&Transform, &PhysicsBody),
) // pushes kinematic / moved transforms into Jolt before the engine steps.
  // runs as the first FixedUpdate system.

#[stage(FixedUpdate)]
system __physics_sync(
    q: query (&mut Transform, &PhysicsBody),
    events: &PhysicsEvents,
) // pulls Jolt body transforms back into Transform after engine.physics_step.
  // runs as the last FixedUpdate system.
```

rules:
- `Rigidbody` is the source of truth for shape/mass/friction; `PhysicsBody.body_id: u64` is the opaque Jolt handle.
- `__physics_create` calls `physics_create_box` / `physics_create_sphere` via the callbacks.
- removed bodies (despawn / `Rigidbody` removed) are destroyed via `physics_remove_body`.
- contacts observed during the step are appended by the engine to `PhysicsEvents.events`;
  `__physics_sync` does not clear user reads, the runtime clears the vec at the next flush start. 

### Rendering

if an entity has:
```
Transform
MeshRenderer
```

then the compiler generated render gather system emits an instance

eg:

```
#[render]
component MeshRenderer {
    mesh: Handle[Mesh],
    material: Handle[Material],
}
```

`Handle[Mesh]` and `Handle[Material]` are nominally distinct in the DSL but both lower to `u64` at the ABI.

## Render Gather

at render stage, the compiler generated runtime:
- iterates entities with Transform
- iterates entities with #[render] components
- builds a flat instance array
- returns it to the engine

the engine draws it

## UI Interface

```
engine.ui.begin_window("HUD");
engine.ui.text("SCORE", score);
engine.ui.same_line();
engine.ui.bar("HP", health / 100.0);
engine.ui.end_window();
```

these map to ImGui calls inside the engine. DSL never touches ImGui headers.

## Change Detection

one bitset per component per worker thread, plus one merged bitset per component.
at the end of a parallel stage, the main thread ORs all per thread bitsets into the merged bitset for each component.

```
per_component_bitsets[component_id] : [Bitset; num_threads]
merged_bitsets[component_id]         : Bitset
```

merged at stage boundary.

optional no_dirty on fields.
field level dirty tracking disabled.

```
component Transform {
    position: Vec3,
    rotation: Quat,
    scale: Vec3,
    parent: EntityId,

    #[no_dirty]
    world: Mat4,
}
```

## ABI

the generated .so must export a stable c abi.

```
#include <stdint.h>
#include <stddef.h>

uint32_t dsl_get_abi_version(void);
uint64_t dsl_get_layout_hash(void);

typedef struct DslHostInfo {
    void*    arena_ptr;
    size_t   arena_size;
    uint64_t expected_layout_hash;
    uint32_t engine_abi_version;
    uint8_t  reset_arena;      // 1 = treat arena as uninitialized
} DslHostInfo;

typedef enum DslInitResult {
    DSL_INIT_OK                 = 0,
    DSL_INIT_ERR_ABI_MISMATCH   = -1,
    DSL_INIT_ERR_LAYOUT_MISMATCH = -2,
    DSL_INIT_ERR_BAD_ARENA      = -3,
    DSL_INIT_ERR_NULL_ARG       = -4,
} DslInitResult;

typedef struct DslEntityField {
    uint32_t    component_id;
    uint32_t    field_index;       // index into component's fields[] from metadata
    uint32_t    offset;     // offset within component struct
    const void* data;       // pointer to value bytes (engine-owned for the call)
    uint32_t    data_size;  // size of pointed-to value in bytes
} DslEntityField;

typedef struct DslEntityDesc {
    uint32_t local_index;                // index of this entity within the scene batch
    uint32_t parent_index;               // index of parent within the same batch, 0xFFFFFFFF = root
    const char* name;
    uint32_t name_len;
    const DslEntityField* fields;
    uint32_t field_count;
} DslEntityDesc;

typedef struct DslEngineCallbacks {
    void* user;

    // logging
    void (*log)(void* user, int32_t level, const char* data, uint32_t len);

    // input
    uint8_t (*input_key_down)(void* user, uint32_t key);
    uint8_t (*input_key_pressed)(void* user, uint32_t key);
    void    (*input_mouse_delta)(void* user, float* x, float* y);

    // camera
    void (*camera_set)(void* user, float x, float y, float z,
                       float yaw, float pitch, float fov);

    // physics
    uint64_t (*physics_create_box)(void* user,
        float hx, float hy, float hz,
        float px, float py, float pz,
        float qx, float qy, float qz, float qw,
        uint8_t is_static, float restitution, float friction,
        uint64_t entity_cookie);

    uint64_t (*physics_create_sphere)(void* user,
        float radius, float px, float py, float pz,
        uint8_t is_static, float restitution, float friction,
        uint64_t entity_cookie);

    void (*physics_remove_body)(void* user, uint64_t body_id);

    void (*physics_apply_impulse)(void* user, uint64_t body_id,
                                  float ix, float iy, float iz);

    void (*physics_set_linear_velocity)(void* user, uint64_t body_id,
                                        float vx, float vy, float vz);

    void (*physics_get_transform)(void* user, uint64_t body_id,
                                  float* out_mat16);

    uint64_t (*physics_ray_cast)(void* user,
        float ox, float oy, float oz,
        float dx, float dy, float dz,
        float max_dist); // returns entity_id. 0 if no hit

    uint64_t (*physics_get_body_id)(void* user, uint64_t entity_id);

    // scene
    void (*scene_load)(void* user, const char* path, uint32_t len);
    void (*scene_unload)(void* user, uint64_t scene_handle);

    // NOTE: no events_drain callback. physics/collision events flow
    // through the PhysicsEvents resource (Vec<DslEvent>), written by
    // the engine during physics_step and read by DSL systems.

    // UI
    // (opaque; DSL calls through engine.ui.* intrinsics which use these)
    void* ui_ctx;
    void (*ui_window_begin)(void* user, const char* name, uint32_t len);
    void (*ui_window_end)(void* user);
    void (*ui_text)(void* user, const char* s, uint32_t len);
    void (*ui_bar)(void* user, const char* label, uint32_t label_len,
                   float value);

    // asset handles
    uint64_t (*asset_load_mesh)(void* user, const char* path, uint32_t len);
    uint64_t (*asset_load_material)(void* user, const char* path, uint32_t len);

} DslEngineCallbacks;

typedef struct DslStageInfo {
    float    dt;
    float    fixed_dt;
    uint64_t frame;
    double   elapsed;
} DslStageInfo;

typedef struct DslRenderInstance {
    float    model[16];
    uint64_t mesh;       // Handle<Mesh> as u64
    uint64_t material;   // Handle<Material> as u64
    float    aabb_min[3];
    float    aabb_max[3];
    uint8_t  has_bounds;
} DslRenderInstance;

typedef struct DslRenderFrame {
    DslRenderInstance* instances;
    uint32_t           count;
} DslRenderFrame;

typedef struct DslEvent {
    uint32_t type;         // 0 = collision, 1 = trigger, ...
    uint64_t entity_a;     // EntityId as u64
    uint64_t entity_b;     // EntityId as u64
    float    px, py, pz;   // contact point
    float    impulse;
} DslEvent;
// DslEvent is the element type of the PhysicsEvents resource Vec; there is no drain callback.

DslInitResult dsl_init(const DslHostInfo* host, const DslEngineCallbacks* cb);
void dsl_shutdown(void);        // frees DSL-side state, keeps engine-owned arena memory intact
void dsl_prepare_reload(void);

void dsl_scene_begin(uint64_t scene_handle);
void dsl_scene_spawn(const DslEntityDesc* desc);
void dsl_scene_end(uint64_t scene_handle);
void dsl_scene_unload(uint64_t scene_handle);

void dsl_startup(void);
void dsl_pre_update(const DslStageInfo* info);
void dsl_update(const DslStageInfo* info);
void dsl_post_update(const DslStageInfo* info);
void dsl_fixed_update(const DslStageInfo* info);
void dsl_pre_physics(dt);
void dsl_render(DslRenderFrame* out);
```

we cannot use bool across FFI. use uint8_t.
all handles crossing the FFI are u64 (mesh, material, body/entity cookies).

engine refuses to load if `host->engine_abi_version != dsl_get_abi_version()`;
`dsl_init` returns `DSL_INIT_ERR_ABI_MISMATCH` in that case.
layout mismatch never refuses reload, it selects the reload path:

- Path A (`host->expected_layout_hash == dsl_get_layout_hash()`):
  `dsl_init` returns `DSL_INIT_OK` and adopts existing arena state; resume normal loop.
- Path B (layout hash differs):
  `dsl_init` returns `DSL_INIT_ERR_LAYOUT_MISMATCH`; engine calls
  `dsl_shutdown()` re-calls `dsl_init`
  (now `DSL_INIT_OK` on the fresh arena), then `engine.reload_current_scenes()`
  (re-parse JSONs → `dsl_scene_begin` / `dsl_scene_spawn` / `dsl_scene_end`), then resume.

expected_layout_hash is read from the .so's sibling .meta.json file, not from the .so itself. dsl_get_layout_hash() is called only to confirm the .so matches the meta file.

## Scene

scene spawn is batched between `dsl_scene_begin(scene_handle)` and `dsl_scene_end(scene_handle)`:

- each `dsl_scene_spawn` carries one `DslEntityDesc` with a batch-local `local_index`.
- `parent_index` refers to another `local_index` in the same batch; `0xFFFFFFFF` = root.
- the DSL builds a `local_index -> EntityId` map for the batch, so children spawned
  before parents still resolve (two-pass resolve at `dsl_scene_end`).
- the DSL tracks `scene_handle -> Vec<EntityId>` for later unload.

a scene_handle is a u64 allocated by the engine. it's opaque to the DSL, ie, used only to correlate dsl_scene_begin and dsl_scene_end. Value 0 is reserved as "invalid scene handle"

persistence and detach:

```
component DontDestroyOnLoad {}  // tag: entity survives scene_unload
```

- `dsl_scene_unload(scene_handle)` despawns all tracked entities except those with `DontDestroyOnLoad`.
- `detach_entity(e)` (command) removes `e` from its scene tracking list without despawning,
  so a later unload leaves it alive (used to carry player/state across scenes).

### Metadata

because the .so is a black box, the compiler emits a .meta.json file next to it. This allows external tools (like our future editor or other tools) to understand the memory layout without parsing the DSL source.

the compiler must generate metadata

eg:
```
{
  "abi_version": 1,
  "layout_hash": "0x9a3c1b7e5f2d4a08",
  "compiler_version": "0.1.0",
  "llvm_version": "21",
  "components": [
    {
      "id": 0,
      "name": "Transform",
      "size_bytes": 112,
      "align_bytes": 16,
      "dirty_tracked": true,
      "fields": [
            {"name": "position", "type": "Vec3",     "offset": 0},
            {"name": "rotation", "type": "Quat",     "offset": 12},
            {"name": "scale",    "type": "Vec3",     "offset": 28},
            {"name": "parent",   "type": "EntityId", "offset": 40},
            {"name": "world",    "type": "Mat4",     "offset": 48}
        ]
    }
  ],
  "resources": [
    {
      "id": 0,
      "name": "Time",
      "size_bytes": 16,
      "fields": [
        {"name": "dt",      "type": "f32", "offset": 0},
        {"name": "elapsed", "type": "f32", "offset": 4},
        {"name": "frame",   "type": "u64", "offset": 8}
      ]
    }
  ],
  "systems": [
    {
      "name": "apply_gravity",
      "stage": "Update",
      "reads_components": ["Velocity"],
      "writes_components": ["Velocity"],
      "reads_resources": ["Time"],
      "writes_resources": [],
      "uses_commands": false
    }
  ]
}
```

## Scheduling

per-system command buffers are merged in system registration order at each stage boundary
(parallel threads within one system merge in deterministic thread order first).
the scheduler may run dependency-disjoint systems concurrently, but the observable
command application order is always registration order.

this is roughly what the engine should do.

```
dsl_startup
loop:
    dsl_pre_update
    dsl_update
    dsl_post_update
    while accumulator >= fixed_dt:
        dsl_pre_physics(fixed_dt)       // push kinematic transforms, etc.
        engine.physics_step(fixed_dt)
        dsl_fixed_update(fixed_dt)      // read transforms, handle events
    dsl_render(out)
    engine.render(out)
```

physics_step is called by the engine, not through the ABI. it's an internal engine call. dsl_fixed_update is the DSL callback.
