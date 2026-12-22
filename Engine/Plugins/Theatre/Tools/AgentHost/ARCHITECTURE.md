# Theatre Agent Architecture

## Summary

Refactor the current prototype into a LangChain-based agent system with a generic LLM backend, separate planning and deterministic execution, a persistent scene observer, compact distributable scene memory, compact skill memory, and a separate episode memory for provenance, intent, and human preference traces.

Jeeves remains the all-seeing orchestrator. Sub-agents no longer call tools directly — they return structured proposals: tool calls, semantic intents, or capability gaps. A deterministic compiler/executor validates executable work and runs bridge calls. Scene context no longer flows through large JSON payloads. The memory system is split into three planes: scene memory for current typed stage state, skill memory for compact agent capability fragments, and episode memory for non-authoritative records of why changes happened and whether they worked for the human.

---

## Key Changes at a Glance

| Area | Before | After |
|---|---|---|
| LLM backend | Direct `AsyncAnthropic` SDK, Anthropic-only | LangChain `BaseChatModel`, any provider |
| Agent tool calling | Agents call tools directly in the runtime loop | Planning agents return `AgentPlan`; executor dispatches |
| Scene context | JSON blobs via `get_scene_snapshot` | Typed `SceneGraph` IR from `theatre_core`; tensor-encoded for distribution |
| Scene memory | None | `SceneMemory`: observe -> diff -> encode -> query |
| Episode memory | None | `EpisodeMemory`: distilled intent/outcome/preference records + vector retrieval |
| User-edit tracking | None | UE-side C++ observer broadcasts changes to Jeeves/AgentHost |
| State distribution | Local (SQLite unsuitable for distributed) | `EncodedScene` as MessagePack over HTTP/message bus |

---

## 1. Generic LLM Backend

### LangChain as the Abstraction

`runtime.py` is rewritten against LangChain's `BaseChatModel`. No `anthropic` SDK import anywhere in the agent host. Provider selection and model config are purely data — read from each agent's allowlist JSON.

### Allowlist JSON Format

```json
{
  "name": "niepce",
  "llm": {
    "provider": "anthropic",
    "model": "claude-sonnet-4-6",
    "api_key_source": "file:.theatre_api_key"
  },
  "allow": [
    "primlib.add_camera",
    "primlib.set_camera_intrinsics",
    "querylib.*"
  ]
}
```

`api_key_source` formats:
- `"file:<path>"` — reads from file (relative to AgentHost root)
- `"env:<VAR>"` — reads from environment variable
- `"none"` — no key (Ollama / local models)

### Pydantic Schema: `LLMProviderConfig` and `AgentAllowlist`

```python
# agents/schemas/config.py

class LLMProvider(str, Enum):
    ANTHROPIC    = "anthropic"
    OPENAI       = "openai"
    AZURE_OPENAI = "azure_openai"
    GOOGLE       = "google"
    OLLAMA       = "ollama"

class LLMProviderConfig(BaseModel):
    provider: LLMProvider
    model: str                    # "claude-sonnet-4-6" | "gpt-4o" | "gemini-2.0-flash" | ...
    api_key_source: str           # "file:.theatre_api_key" | "env:OPENAI_API_KEY" | "none"
    temperature: float = 0.0
    max_tokens: int = 8192
    extra: dict[str, Any] = Field(default_factory=dict)  # azure_endpoint, api_version, base_url, etc.

class AgentAllowlist(BaseModel):
    name: str
    llm: LLMProviderConfig
    allow: list[str]              # glob patterns: "primlib.*", "querylib.get_scene_snapshot"
```

### LLM Factory

```python
# agents/llm_factory.py

def build_chat_model(config: LLMProviderConfig) -> BaseChatModel:
    api_key = _load_key(config.api_key_source)   # file or env
    match config.provider:
        case LLMProvider.ANTHROPIC:
            from langchain_anthropic import ChatAnthropic
            return ChatAnthropic(model=config.model, api_key=api_key,
                                 temperature=config.temperature,
                                 max_tokens=config.max_tokens, **config.extra)
        case LLMProvider.OPENAI:
            from langchain_openai import ChatOpenAI
            return ChatOpenAI(model=config.model, api_key=api_key,
                              temperature=config.temperature,
                              max_tokens=config.max_tokens, **config.extra)
        case LLMProvider.AZURE_OPENAI:
            from langchain_openai import AzureChatOpenAI
            return AzureChatOpenAI(azure_deployment=config.model,
                                   azure_endpoint=config.extra["azure_endpoint"],
                                   api_version=config.extra.get("api_version", "2024-05-01-preview"),
                                   api_key=api_key, **{k: v for k, v in config.extra.items()
                                   if k not in ("azure_endpoint", "api_version")})
        case LLMProvider.GOOGLE:
            from langchain_google_genai import ChatGoogleGenerativeAI
            return ChatGoogleGenerativeAI(model=config.model, google_api_key=api_key,
                                         temperature=config.temperature,
                                         max_output_tokens=config.max_tokens, **config.extra)
        case LLMProvider.OLLAMA:
            from langchain_ollama import ChatOllama
            return ChatOllama(model=config.model, **config.extra)
```

`registry.py` calls `build_chat_model(allowlist.llm)` per-agent. Each agent gets its own `BaseChatModel` instance. There is no shared Anthropic client.

### HITL with LangChain

LangChain's `AgentExecutor` does not support mid-run suspension. The solution is a custom `RunnableWithHITL` wrapper that intercepts `ask_user` tool calls before execution:

```
LangChain Runnable loop
  → emits ToolCall(name="ask_user", ...)
RunnableWithHITL intercepts:
  → raises SuspendForUser(question, pending_results)
service/api.py catches SuspendForUser:
  → stores PendingAskUser (unchanged interface)
  → emits {"type":"ask_user","question":"..."} NDJSON event
Next user message with same conversation_id:
  → resumes Runnable by injecting ToolMessage(ask_user_id, answer)
```

`SuspendForUser` is a Python exception — it unwinds the stack cleanly without patching LangChain internals. Only Jeeves runs with `can_ask_user=True`; sub-agents never see the `ask_user` tool.

---

## 2. Planning and Execution Split

### Flow

```
User request
  → Jeeves (plans, routes)
    → Dunia (decomposes for sub-agents)
      → Niepce / Lumiere / Ollie (return AgentPlan: tool proposals, semantic intents, or capability gaps)
    → DeterministicExecutor (validates + runs proposals)
      → UE bridge (unchanged HTTP dispatch)
    → SceneMemory.observe_change()
    → EpisodeMemory.create_episode_shell() / record_execution()
  → Jeeves assembles final response
  → optional EpisodeMemory.enrich_episode() background task
```

Planning is the only critical-path stage that calls LLMs. Deterministic execution involves no LLM. Episode memory may run optional LLM-based enrichment only after the plan has been compiled and execution is no longer blocked; the system must still produce a valid episode record using deterministic extraction from structured planning/execution data.

This diagram is the initial scene-edit execution path. Jeeves also routes to Marco for asset lookup, Metatron for script breakdown, and Mr Data for diagnostics/read-only analysis; those agents follow the same planning contracts but are outside the first Dunia execution path.

### Pydantic Schemas: Planning

```python
# agents/schemas/planning.py

class ActionProposal(BaseModel):
    action_id: str | None = None          # assigned only by PlanCompiler after merge;
                                          # sub-agents leave this unset
    local_ref: str | None = None          # optional sub-agent-local label for intra-plan dependencies
    label: str | None = None              # optional human-readable semantic label, e.g. "camera.create"
    agent: str                            # "dunia" | "niepce" | "lumiere" | "ollie"
    proposal_kind: ProposalKind = ProposalKind.TOOL_CALL
    tool_name: str | None = None          # TOOL_CALL only; qualified name: "primlib.add_camera"
    arguments: dict[str, Any] = Field(default_factory=dict)
    semantic_intent: SemanticIntent | None = None
                                          # SEMANTIC_INTENT only; compiler/executor expands to tool calls
    capability_gap: CapabilityGap | None = None
                                          # CAPABILITY_GAP only; deterministic non-executable blocker/report
    depends_on_local: list[str] = Field(default_factory=list)
                                          # pre-compile: references local_ref values within this AgentPlan;
                                          # populated by sub-agents; never references action_id
    depends_on: list[str] = Field(default_factory=list)
                                          # post-compile: references action_id values in the merged plan;
                                          # populated by PlanCompiler by resolving depends_on_local → action_id;
                                          # empty until PlanCompiler runs
    rationale: str                        # brief audit trail

class ProposalKind(str, Enum):
    TOOL_CALL       = "tool_call"
    SEMANTIC_INTENT = "semantic_intent"
    CAPABILITY_GAP  = "capability_gap"

class SemanticIntentType(str, Enum):
    CAMERA_PLACEMENT    = "camera_placement"
    FACE_TARGET         = "face_target"
    LIGHT_PLACEMENT     = "light_placement"
    ANIMATE_FACE_TARGET = "animate_face_target"

class SemanticIntent(BaseModel):
    intent_type: SemanticIntentType
    payload: dict[str, Any] = Field(default_factory=dict)

class CapabilityGap(BaseModel):
    intended_action: str
    why_existing_tools_insufficient: str
    suggested_signature: str
    blocking: bool = True

class AgentPlan(BaseModel):
    agent: str                    # "niepce" | "lumiere" | "ollie"
    goal: str                     # the brief passed by the parent
    proposals: list[ActionProposal]
    confidence: float = Field(default=1.0, ge=0.0, le=1.0)
    notes: str = ""               # surface ambiguities or blockers to Dunia/Jeeves
```

Minimum `SemanticIntent.payload` contracts:

| Intent type | Required payload keys | Optional payload keys |
|---|---|---|
| `CAMERA_PLACEMENT` | `subject_prim_id: str`, `relation: str` (`front`, `behind`, `profile_left`, `profile_right`, `over_shoulder`, etc.) | `focal_mm: float`, `f_stop: float`, `focus_target_prim_id: str`, `composition: str`, `distance_cm: float`, `height_cm: float`, `camera_offset_direction: null` |
| `FACE_TARGET` | `source_prim_id: str`, `target_prim_id: str` | `preserve_up: bool = True` |
| `LIGHT_PLACEMENT` | `subject_prim_id: str`, `light_role: str` (`key`, `fill`, `rim`, `back`, `practical`, etc.), `relation: str` | `camera_prim_id: str`, `intensity: float`, `color: Vec3f`, `temperature_k: float`, `size_cm: float`, `mood: str` |
| `ANIMATE_FACE_TARGET` | `source_prim_id: str`, `target_prim_id: str`, `start_frame: int`, `end_frame: int` | `preserve_up: bool = True`, `interpolation: str`, `take_name: str` |

`CAMERA_PLACEMENT.camera_offset_direction` is reserved for explicit numeric expert use and should be omitted or `null` for ordinary subject-facing requests. The compiler/executor validates payloads before expansion; invalid payloads become `VALIDATION_ERROR`, not best-effort tool calls.

Sub-agents return `AgentPlan` via LangChain `.with_structured_output(AgentPlan)`. They never call tools directly and never own final action identity. A deterministic `PlanCompiler` owned by both orchestrators, Jeeves and Dunia, merges child plans, resolves any `local_ref` dependencies, expands supported `SEMANTIC_INTENT` proposals into executable `TOOL_CALL` proposals, preserves `CAPABILITY_GAP` proposals as deterministic blockers/reports, and assigns final `action_id` values using:

```text
<turn_id>.<agent>.<delegation_ordinal>.<proposal_ordinal>
```

`turn_id` uses UTC sub-second precision plus a short random suffix: `turn_YYYYMMDDTHHMMSSffffffZ_<base32-40bit>`. This avoids collisions when multiple turns start within the same second. `delegation_ordinal` is the zero-based index of the delegation call within the whole turn, not per agent. If an orchestrator calls Niepce twice in one turn, the second call receives a later ordinal even if both calls target the same agent. `proposal_ordinal` is the zero-based index of the proposal within that returned `AgentPlan`. Example: `turn_20260509T113012123456Z_K7P4Q.niepce.1.0`. Semantic names belong in `label`, not in `action_id`.

Jeeves runs `PlanCompiler` when it merges plans from top-level routed agents such as Dunia, Marco, Metatron, or Mr Data. Dunia runs `PlanCompiler` when it merges its child scene agents such as Niepce, Lumiere, and Ollie. The same compiler implementation and ID rules apply in both places.

### Pydantic Schemas: Execution

```python
# agents/schemas/execution.py

class ExecutionStatus(str, Enum):
    SUCCESS = "success"
    FAILED  = "failed"
    SKIPPED = "skipped"           # upstream dependency failed

class ErrorKind(str, Enum):
    ALLOWLIST_VIOLATION = "allowlist_violation"
    CAPABILITY_GAP      = "capability_gap"
    BRIDGE_ERROR        = "bridge_error"
    VALIDATION_ERROR    = "validation_error"
    DEPENDENCY_SKIP     = "dependency_skip"
    TIMEOUT             = "timeout"
    UNKNOWN             = "unknown"

class ExecutionResult(BaseModel):
    action_id: str
    tool_name: str
    status: ExecutionStatus
    result: str | None = None
    error_kind: ErrorKind | None = None
    error: str | None = None

class ExecutionSummary(BaseModel):
    agent: str
    total: int
    succeeded: int
    failed: int
    skipped: int
    failure_boundary: str | None  # action_id of first failure; None = all succeeded
    results: list[ExecutionResult]

class AllowlistViolation(BaseModel):
    action_id: str
    tool_name: str
    reason: str

class ValidationResult(BaseModel):
    valid: bool
    violations: list[AllowlistViolation] = Field(default_factory=list)
```

### Execution Rules

1. Validate every proposal against the sub-agent's allowlist before running any.
2. Compile supported semantic intents into concrete tool calls before execution. Example: `CAMERA_PLACEMENT` expands through `querylib.find_camera_placements`, then `primlib.add_camera`, then `primlib.set_camera_intrinsics`.
3. Do not execute `CAPABILITY_GAP` proposals. Surface them to Dunia/Jeeves as structured blockers or non-blocking warnings.
4. Topological sort on `depends_on` edges; execute sequentially by default because USD edits can conflict even when the UE bridge serializes game-thread work.
5. If a proposal fails, all proposals that transitively depend on it are marked `SKIPPED`.
6. Return `ExecutionSummary` to Dunia/Jeeves for the next planning turn.
7. No LLM calls during execution.
8. On partial failure: commit completed steps, report the failure boundary. No automatic rollback.
9. Follow-on planning should treat partial edits as repairable scene state. Tools should be idempotent or retry-aware where practical, so a failed step such as "camera added but intrinsics failed" can be repaired without deleting unrelated authored work.
10. Add conflict-aware parallelism later only after actions declare read/write sets for stages, layers, and prim paths.

---

## 3. Scene Graph IR

JSON is no longer the internal format for scene context. `querylib` on the UE side emits the typed node format; agents receive `SceneGraph` objects.

During transition, the existing snapshot field `prim.world_basis_ue` maps into `SceneGraph.world_bases[prim_id]`. New prompts and skills should use `SceneGraph.world_bases`; adapters may still read `world_basis_ue` from legacy snapshot/debug JSON.

### Pydantic Schemas: Primitive Types

```python
# theatre_core/schemas/scene.py

class Vec3f(BaseModel):
    x: float
    y: float
    z: float

class Quatf(BaseModel):
    w: float
    x: float
    y: float
    z: float

class Transform(BaseModel):
    translation: Vec3f
    rotation: Quatf
    scale: Vec3f = Field(default_factory=lambda: Vec3f(x=1.0, y=1.0, z=1.0))

class BasisVectors(BaseModel):
    forward: Vec3f              # UE-space forward for this prim
    right: Vec3f                # UE-space right
    up: Vec3f                   # always (0, 0, 1) in UE space; included for completeness
```

All scene schemas live in a neutral shared package, not in `agents`. `theatre_mcp/wire.py` and the agent runtime both import `Vec3f`, `Quatf`, typed node records, `AnyNode`, and `SceneGraph` from `theatre_core/schemas/scene.py` so MCP never depends on high-level agent modules. `agents/schemas/scene.py`, if kept, should only be a compatibility re-export.

### Pydantic Schemas: Node Records

```python
class PrimType(str, Enum):
    CAMERA    = "camera"
    LIGHT     = "light"
    ASSET     = "asset"
    SCOPE     = "scope"
    TRANSFORM = "transform"
    UNKNOWN   = "unknown"

class SceneNode(BaseModel):
    prim_id: str                  # SdfPath string, e.g. "/Root/Cameras/Shot_01"
    prim_type: PrimType
    name: str                     # last path component
    parent_id: str | None
    children: list[str] = Field(default_factory=list)

class CameraNode(SceneNode):
    prim_type: Literal[PrimType.CAMERA] = PrimType.CAMERA
    focal_mm: float
    sensor_width_mm: float
    sensor_height_mm: float
    clipping_near_cm: float
    clipping_far_cm: float
    f_stop: float | None = None
    focus_distance_cm: float | None = None
    projection: Literal["perspective", "orthographic"] = "perspective"
    transform: Transform

class LightType(str, Enum):
    RECT    = "rect"
    SPHERE  = "sphere"
    DISK    = "disk"
    DISTANT = "distant"
    DOME    = "dome"

class LightNode(SceneNode):
    prim_type: Literal[PrimType.LIGHT] = PrimType.LIGHT
    light_type: LightType
    intensity: float
    color: Vec3f                  # linear RGB
    radius_cm: float | None = None
    width_cm: float | None = None
    height_cm: float | None = None
    transform: Transform

class AssetNode(SceneNode):
    prim_type: Literal[PrimType.ASSET] = PrimType.ASSET
    asset_path: str               # T:/ or content browser reference
    asset_category: str           # from assetlib metadata
    transform: Transform
    bound_min: Vec3f
    bound_max: Vec3f

class ScopeNode(SceneNode):
    prim_type: Literal[PrimType.SCOPE] = PrimType.SCOPE

class TransformNode(SceneNode):
    prim_type: Literal[PrimType.TRANSFORM] = PrimType.TRANSFORM
    transform: Transform

class UnknownNode(SceneNode):
    prim_type: Literal[PrimType.UNKNOWN] = PrimType.UNKNOWN

class SchemaMismatchError(Exception):
    def __init__(self, expected_version: int, received_version: int, schema_name: str) -> None:
        self.expected_version = expected_version
        self.received_version = received_version
        self.schema_name = schema_name
        super().__init__(
            f"{schema_name} schema version mismatch: expected {expected_version}, received {received_version}"
        )

AnyNode = Annotated[
    CameraNode | LightNode | AssetNode | ScopeNode | TransformNode | UnknownNode,
    Field(discriminator="prim_type"),
]
```

`SceneNode` is a shared base class only. It is not a direct `AnyNode` variant because Pydantic discriminated unions require each variant to declare `prim_type` as a concrete `Literal[...]`.

`UnknownNode` intentionally has no `transform` or bounds. Unknown prims are opaque records used to preserve hierarchy and identity without making geometry assumptions. If proximity or bounds are needed for an unknown prim, the refresh layer should either classify it as `TransformNode`/`AssetNode` or expose a separate typed query result rather than adding ad hoc fields.

### Scene Graph Container

```python
class SceneGraph(BaseModel):
    stage_path: str
    schema_version: int = 1
    nodes: dict[str, AnyNode]                              # prim_id → typed node
    world_bases: dict[str, BasisVectors] = Field(default_factory=dict)
                                                           # prim_id → UE-space basis vectors;
                                                           # populated on refresh via querylib.get_prim_basis_vectors;
                                                           # empty until first refresh — fall back to live query
    digest: str                                            # SHA-256 of authored-scene canonical JSON bytes; see digest rules below
    captured_at: datetime
```

`digest` is SHA-256 over authored-scene canonical JSON bytes, not debug JSON and not MessagePack. Digest input is `SceneGraph.model_dump(mode="json")` with `digest`, `captured_at`, and derived `world_bases` excluded. `world_bases` is refresh-derived from transforms/helper queries and must not change the authored-scene digest. Objects are recursively sorted by UTF-8 key, arrays preserve order, output uses compact separators `(",", ":")`, `ensure_ascii=False`, and `allow_nan=False`. Implementations must share this canonicalization helper and keep golden test vectors; otherwise observer stale-detection and distributed memory comparison will disagree.

**Prim ID strategy**: SdfPath strings are the primary key. No stable integer IDs — prim renames in UE's outliner are common and would invalidate integer mappings. String interning is an implementation detail of the encoder, not part of the schema.

---

## 4. Scene Observer

### Purpose

Track all changes to a USD stage: agent-driven tool calls, direct user edits in Theatre, and edits made while the agent host was offline. Keep `SceneMemory` up to date without polling the LLM.

The observer is split across two processes:

- **Theatre C++ observer/broadcaster**: lives inside Unreal, where the live USD stage and editor changes are visible.
- **AgentHost observer service**: receives compact change batches, journals them, diffs the canonical `SceneGraph`, and tells `SceneMemory` to refresh.

The C++ side is a sensor and broadcaster only. It does not make semantic agent decisions and does not send full scene snapshots unless explicitly requested for debugging.

### Pydantic Schemas: Observer

```python
# agents/schemas/observer.py

class ChangeSource(str, Enum):
    AGENT_TOOL = "agent_tool"
    USER_EDIT  = "user_edit"
    OFFLINE    = "offline"        # detected via digest mismatch on startup/refresh

class ChangeType(str, Enum):
    ADDED    = "added"
    REMOVED  = "removed"
    MODIFIED = "modified"
    MOVED    = "moved"            # SdfPath rename

class SceneChangeEvent(BaseModel):
    event_id: str                 # UUID4
    stage_path: str
    root_layer: str | None = None
    timestamp: datetime
    source: ChangeSource
    agent_name: str | None = None
    action_id: str | None = None  # present for executor-driven changes
    changed_layers: list[str] = Field(default_factory=list)
    affected_prims: list[str] = Field(default_factory=list)  # SdfPath strings when known
    change_type: ChangeType
    before_digest: str | None = None
    after_digest: str
    transaction_label: str | None = None

class EventJournal(BaseModel):
    stage_path: str
    schema_version: int = 1
    events: list[SceneChangeEvent] = Field(default_factory=list)
```

### Storage

Journals are persisted as NDJSON (one event per line) at:
```
$PROJECTS_ROOT_DIR/<MVL_PROJECT>/.theatre/memory/events/<stage_slug>.ndjson
```

### UE-Side C++ Observer Contract

The Theatre C++ side should:

- Subscribe to available USD/editor layer and object-change broadcasts inside the UE process.
- Batch and debounce noisy low-level notices into coherent change batches.
- Capture `stage_path`, `root_layer`, changed layer identifiers, affected prim paths when available, notice type, timestamp, and the current digest.
- Mark changes as `USER_EDIT` by default.
- Accept an executor-provided `action_id`/transaction label so agent-driven edits can be correlated and recorded as `AGENT_TOOL`.
- Forward compact change batches to AgentHost over HTTP or the existing local service channel.
- Buffer and retry briefly if AgentHost is unavailable.
- Treat undo/redo as normal user edits.

Layer broadcasts are high-quality invalidation hints, not always complete semantic descriptions. If only layer IDs are available, send the layer IDs and digest; AgentHost will refresh and diff the graph to determine affected prims.

### AgentHost Observer Responsibilities

1. **Ingest live batches** from the UE-side broadcaster through `POST /observer/events`.
2. **Journal raw events** as NDJSON before doing heavier work.
3. **Canonicalize events** by comparing the previous persisted `SceneGraph` with the refreshed graph when `affected_prims` or `change_type` are incomplete.
4. **Detect offline changes** on startup/refresh by comparing the last persisted graph digest to the current stage digest, then diff old/new graphs to derive affected prims.
5. **Refresh scene memory** after each committed batch.

Agent-driven changes are also recorded by the executor after each successful tool dispatch. The C++ observer may independently report the same underlying edit; AgentHost should de-duplicate by `action_id`, digest, stage path, and a 2-second correlation window measured from the executor's completion timestamp. If clocks are unreliable, `action_id` plus matching before/after digest wins over wall-clock ordering.

---

## 5. PyTorch Scene Memory

### Design Principle

The encoder-decoder is **deterministic** at first — no model weights, no training. It is a typed, tensor-based serialisation scheme for `SceneGraph` objects. The purpose is distributable compact state: distributed Theatre nodes cannot share a SQLite file, but they can exchange `EncodedScene` payloads over HTTP or a message bus.

PyTorch is intentional even though the initial deterministic encoder uses only basic tensor operations. The install cost is accepted because later phases may use learned embeddings, similarity search, batched tensor transforms, GPU acceleration, or trainable scene priors without replacing the memory substrate.

The latent dimensions capture the meaningful numeric properties of each entity class: what makes a camera a camera (focal length, sensor, transform), what makes a light a light (type, intensity, color, transform). Simple, fixed, versioned.

### Entity Tensor Layouts

Each entity type is a float32 tensor of fixed width. Categorical fields (enums) are encoded as integer IDs from a per-type vocabulary table. Optional fields use a null mask; do not encode missing optional values as `0.0` without a parallel validity bit because zero can be a valid authored value.

| Entity | Dims | Fields (in column order) |
|--------|------|--------------------------|
| `camera` | 18 | `focal_mm, sensor_w, sensor_h, clip_near, clip_far, f_stop?, focus_dist?, projection_id, tx, ty, tz, qw, qx, qy, qz, sx, sy, sz` |
| `light` | 18 | `light_type_id, intensity, r, g, b, radius?, width?, height?, tx, ty, tz, qw, qx, qy, qz, sx, sy, sz` |
| `asset` | 17 | `asset_category_id, bmin_x, bmin_y, bmin_z, bmax_x, bmax_y, bmax_z, tx, ty, tz, qw, qx, qy, qz, sx, sy, sz` |

Columns marked `?` are optional and must be represented in `optional_field_indices` plus `null_mask_bytes`. Do not encode absent optional values as `0.0` without the mask, because zero can be a valid authored value.

### Pydantic Schemas: Memory

```python
# agents/schemas/memory.py

class EntityTensorLayout(BaseModel):
    entity_type: PrimType
    schema_version: int = 1
    field_names: list[str]                              # length == tensor_dim
    tensor_dim: int
    categorical_fields: dict[str, dict[str, int]]       # field_name → {value_str → int_id}
    optional_field_indices: list[int]                   # unique sorted column indices of optional fields,
                                                        # in the same order as null mask bits;
                                                        # every index must be >= 0 and < tensor_dim;
                                                        # empty → null_mask_bytes is always None

class EncodedEntityBlock(BaseModel):
    entity_type: PrimType
    prim_ids: list[str]                                 # parallel to tensor rows
    tensor_bytes: bytes                                 # raw contiguous tensor bytes, not torch.save/pickle
    tensor_shape: tuple[int, int]                       # (N, tensor_dim)
    tensor_dtype: Literal["float32"] = "float32"
    byte_order: Literal["little"] = "little"
    null_mask_bytes: bytes | None = None                # (N × len(optional_field_indices)) bit matrix.
                                                        # Let M = len(optional_field_indices); expected byte length
                                                        # is ceil(N * M / 8). Bits are row-major, MSB first:
                                                        # k = i*M + j maps to byte[k // 8] & (0x80 >> (k % 8)).
                                                        # 1 means row i has optional_field_indices[j] present.
                                                        # Unused trailing padding bits must be 0.
                                                        # None when M == 0.
    layout: EntityTensorLayout

class EncodedScene(BaseModel):
    stage_path: str
    schema_version: int = 1
    blocks: dict[str, EncodedEntityBlock]               # entity_type.value → block
    digest: str                                         # must match source SceneGraph.digest
    encoded_at: datetime

class MemoryStatus(BaseModel):
    stage_path: str
    schema_version: int
    last_encoded_at: datetime | None
    last_observed_at: datetime | None
    digest: str | None
    entity_counts: dict[str, int]

class QueryType(str, Enum):
    BY_TYPE      = "by_type"
    BY_NAME      = "by_name"
    BY_PROXIMITY = "by_proximity"
    BY_PARENT    = "by_parent"

class QueryRequest(BaseModel):
    stage_path: str
    query_type: QueryType
    filters: dict[str, Any] = Field(default_factory=dict)
                                                            # BY_TYPE: {"prim_type": "camera"}
                                                            # BY_NAME: {"name_contains": "Shot"}
                                                            # BY_PARENT: {"parent_id": "/Root/Props"}
                                                            # BY_PROXIMITY: {"center": {"x": 0, "y": 0, "z": 0}, "radius_cm": 500, "prim_types": ["asset", "camera"]}
    limit: int = 50
    cursor: str | None = None                                # opaque pagination cursor returned by previous query

class QueryResponse(BaseModel):
    query: QueryRequest
    results: list[AnyNode]
    total_matched: int
    next_cursor: str | None = None                           # None when no further page exists
    encoded_at: datetime
```

`SchemaMismatchError` lives in `theatre_core/schemas/scene.py` with `SceneGraph` so AgentHost, MCP, and future C++ bindings can share version-checking semantics without importing `agents`.

`SceneMemory.decode(encoded: EncodedScene) -> SceneGraph` must reject unsupported `SceneGraph` or `EncodedScene` versions by raising `SchemaMismatchError`. It never returns the error as a value. Callers should catch it, discard the stale payload, and request a fresh encode from a compatible AgentHost instead of attempting partial decode.

Query cursors are opaque to callers. The first implementation may encode a stable sorted result offset, but callers must treat it as an uninterpreted token because future memory backends may page by block ID, tensor row, or search index cursor.

### Memory API

```python
# agents/memory.py

class SceneMemory:
    async def observe_change(self, stage_path: str, batch: list[SceneChangeEvent]) -> None
    async def refresh(self, stage_path: str) -> SceneGraph
    def encode(self, graph: SceneGraph) -> EncodedScene
    def decode(self, encoded: EncodedScene) -> SceneGraph
    async def query(self, req: QueryRequest) -> QueryResponse
    def export_debug_json(self, stage_path: str) -> str
    async def status(self, stage_path: str) -> MemoryStatus
```

### Distribution Wire Format

`EncodedScene` serialises to MessagePack. Tensor data is stored as raw contiguous bytes plus explicit dtype, shape, byte order, and optional null masks. Do not use `torch.save()` for the wire payload; it is pickle-based and too version-sensitive for distributed interchange. On receive, `decode()` reconstructs a full `SceneGraph` without any UE bridge call.

Persist encoded scenes at:
```
$PROJECTS_ROOT_DIR/<MVL_PROJECT>/.theatre/memory/scenes/<stage_slug>.msgpack
```

---

## 6. Skill Memory

### Design Principle

Skill files (`.md` under `agents/skills/`) are the authoritative human-readable form. They are **never included in prompts verbatim** — that burns proportional tokens on every API call. Instead, each skill is encoded once into a compact `EncodedSkill` stored in the shared memory directory alongside scene data. At agent build time, `SkillMemory.load_for_agent()` decodes all skills for that agent and produces a minimal prompt fragment. This fragment is the only skill content in the system prompt.

Encoding parses the markdown into typed sections — Rules, Knowledge, Operations — and strips prose explanation, retaining only the distilled directives and facts. The decoded output is short, structured text. Because the encoded form is content-addressed by `source_digest` (SHA-256 of the source `.md`), skills are re-encoded only when the source file changes. Multiple AgentHost instances share encoded skills from the same `.theatre/memory/skills/` directory.

Parsing rules are deterministic:

1. Only `## Rules`, `## Knowledge`, and `## Operations` are encoded.
2. Bullet items under `Rules` and `Knowledge` become individual `entries`.
3. Under `Operations`, each `### <operation_name>` heading is preserved as a `SkillSection.name`; numbered steps below it become ordered `entries`.
4. Paragraph prose outside bullets/numbered steps is ignored.
5. Entry order is source order; whitespace is normalized to single spaces; markdown links are kept as plain text labels plus targets.
6. Duplicate entries are not de-duplicated during encode, so source order and author intent remain auditable.

### Pydantic Schemas: Skill Memory

```python
# agents/schemas/skill_memory.py

class SkillSectionType(str, Enum):
    RULES      = "rules"       # imperative directives: what the agent must/must not do
    KNOWLEDGE  = "knowledge"   # declarative facts the agent should know
    OPERATIONS = "operations"  # named multi-step procedures with ordered steps

class SkillSection(BaseModel):
    section_type: SkillSectionType
    name: str                  # e.g. "coordinate_rules", "lens_knowledge"
    entries: list[str]         # compact one-line directive or fact strings;
                               # prose explanation stripped at encode time

class EncodedSkill(BaseModel):
    skill_name: str            # e.g. "spatial_semantics"
    schema_version: int = 1
    sections: list[SkillSection]
    source_digest: str         # SHA-256 of source .md — stale when changed
    encoded_at: datetime
```

### Skill Memory API

```python
# agents/skill_memory.py

class SkillMemory:
    def encode(self, skill_path: Path) -> EncodedSkill
        # Parse skill .md → typed sections → EncodedSkill.
        # Persists to .theatre/memory/skills/<skill_name>.msgpack.

    def decode(self, encoded: EncodedSkill) -> str
        # EncodedSkill → minimal prompt fragment.
        # Output: section-type headers + bullet-list entries. No prose.

    def load_for_agent(self, agent_name: str, skill_names: list[str]) -> str
        # Decode all named skills and concatenate fragments.
        # Called once at agent build time. Result is baked into the
        # static (cached) region of the system prompt.

    def is_stale(self, skill_name: str, skill_path: Path) -> bool
        # True if source_digest of persisted EncodedSkill differs from
        # current file hash. Re-encode on stale.
```

### System Prompt Assembly

At agent build time (`registry.py`), the system prompt is assembled in two layers:

```
[role contract — from system_prompts/<name>.md — short, agent-specific]
[decoded skill fragments — from SkillMemory.load_for_agent() — rules + facts only]
```

Dynamic content — scene queries, plan context, user turn — is never in the system prompt. This keeps the static region small enough for provider-side prompt caching to be effective on every call.

On providers that support caching (Anthropic `cache_control`, OpenAI Predicted Outputs), the assembled static system prompt is the cache target. On providers without caching, the compact encoding still reduces raw token cost relative to verbatim skill prose.

### Skill Storage

```
$PROJECTS_ROOT_DIR/<MVL_PROJECT>/.theatre/memory/skills/<skill_name>.msgpack
```

If no project-level skills directory exists (MCP-only mode or first run), `SkillMemory` encodes from source on demand without persisting.

---

## 7. Episode Memory

### Design Principle

Episode memory is the third memory plane:

```text
SkillMemory     what agents know how to do
SceneMemory     what the stage currently contains
EpisodeMemory   how prior changes came to be, and how the human judged them
```

Episode memory is **never ground truth**. It is a bag of provenance, intent, outcome, and preference traces. A retrieved episode can explain a likely reason for a scene state or suggest a precedent, but it must not assert that an object currently exists, that a transform is current, or that an old user preference applies universally. Current scene facts always come from `SceneMemory` or the live bridge.

The episode layer must not store raw chat transcripts. It stores distilled latent information from structured plans, delegated tasks, execution summaries, and feedback. The durable record should be compact, auditable, and structured enough to filter before vector search. The vector index is a retrieval accelerator over those distilled fields, not the source of truth.

The core invariant is:

```text
user request intent -> compiled/executed change -> before/after scene digests -> affected prims -> human outcome signal
```

### What Episode Memory Captures

Each episode represents one meaningful user-facing change attempt. It may include zero or more executed actions. Failed, skipped, rejected, and adjusted attempts are valuable and should be stored because they describe negative preference and capability boundaries.

Store:

1. The latent user intent: task types, subject, mood/style, constraints, references, and omitted defaults chosen by the agent.
2. The execution context: stage path, before/after scene digests, affected prim IDs, delegated agents, plan IDs, action summaries, and success/failure counts.
3. The human outcome: accepted, rejected, adjusted, unknown, or superseded, plus evidence and confidence.
4. Compact retrieval text: short distilled summaries used for embeddings.

Do not store:

1. Raw chat messages.
2. Full scene JSON.
3. Full tool payload/result bodies when a small action summary is enough.
4. Private API keys, local machine paths, or provider-specific prompt traces.

### Feedback Semantics

Feedback labels are contextual. `accepted` means "accepted for this request, scene digest, and affected prim set", not "the user always likes this style." `rejected` means "this attempt did not satisfy the current request", not "never use this technique." `adjusted` is especially important: it means the previous attempt was informative but incomplete, and the follow-up request should be linked as a correction.

Use an explicit source field:

```text
explicit     user clicked keep/accept/reject/adjust or used a UI control
inferred     classifier inferred from the user's next utterance
system       derived from execution failure/supersession
unknown      no useful signal yet
```

The classifier must output `confidence`. Low-confidence inferred feedback should be stored but should not strongly bias future planning. Phrases like "good, but move it left", "closer", "not quite", and silence must not collapse into simple approval.

### Hybrid Storage Model

Episode memory uses a structured store plus a vector index:

```text
.theatre/memory/episodes/<stage_slug>.ndjson
.theatre/memory/episodes/by_id/<episode_id>.msgpack
.theatre/memory/episodes/vector/<index_name>/
```

The append-only NDJSON journal is the audit log. The by-ID MessagePack payload is the compact random-access record. The vector directory is rebuildable from MessagePack records and must never be the only durable copy.

The first implementation may use a simple local vector backend such as FAISS, hnswlib, sqlite-vss, or a small in-process NumPy index. Treat the backend as replaceable behind an `EpisodeVectorIndex` interface. The file format must include `embedding_model`, `embedding_dim`, and `embedding_version` so a model change can trigger re-indexing.

### Pydantic Schemas: Episode Memory

```python
# agents/schemas/episode_memory.py

class FeedbackLabel(str, Enum):
    ACCEPTED   = "accepted"
    REJECTED   = "rejected"
    ADJUSTED   = "adjusted"
    SUPERSEDED = "superseded"
    UNKNOWN    = "unknown"

class FeedbackSource(str, Enum):
    EXPLICIT = "explicit"
    INFERRED = "inferred"
    SYSTEM   = "system"
    UNKNOWN  = "unknown"

class EpisodeStatus(str, Enum):
    OPEN      = "open"       # shell created; execution has not completed
    RECORDED  = "recorded"   # execution linked; feedback may still be unknown
    ORPHANED  = "orphaned"   # prior process died before execution linkage
    CLOSED    = "closed"     # final enough for retrieval and normal display

class EpisodeTaskType(str, Enum):
    CAMERA_PLACEMENT    = "camera_placement"
    LIGHTING            = "lighting"
    ASSET_PLACEMENT     = "asset_placement"
    FACE_TARGET         = "face_target"
    ANIMATION           = "animation"
    SCENE_QUERY         = "scene_query"
    UNKNOWN             = "unknown"

class EpisodeIntent(BaseModel):
    task_types: list[EpisodeTaskType] = Field(default_factory=list)
    subject_refs: list[str] = Field(default_factory=list)       # names or prim IDs as understood then
    style_tags: list[str] = Field(default_factory=list)         # e.g. "intimate", "low_angle", "melancholic"
    constraints: list[str] = Field(default_factory=list)        # concise distilled constraints
    summary: str = ""                                           # compact latent request summary; no raw chat

class EpisodeActionSummary(BaseModel):
    action_id: str
    agent: str
    tool_name: str | None = None
    semantic_intent_type: SemanticIntentType | None = None
    affected_prim_ids: list[str] = Field(default_factory=list)
    status: ExecutionStatus
    summary: str                                                # compact action result/error summary

class EpisodeFeedback(BaseModel):
    label: FeedbackLabel = FeedbackLabel.UNKNOWN
    source: FeedbackSource = FeedbackSource.UNKNOWN
    confidence: float = Field(default=0.0, ge=0.0, le=1.0)
    evidence_summary: str = ""                                  # distilled evidence only

class EpisodeRetrievalText(BaseModel):
    intent_text: str | None = None
    outcome_text: str | None = None
    preference_text: str | None = None

class EncodedEpisode(BaseModel):
    episode_id: str                                             # ep_YYYYMMDDTHHMMSSffffffZ_<base32-40bit>
    schema_version: int = 1
    status: EpisodeStatus = EpisodeStatus.OPEN
    conversation_id: str | None = None
    stage_path: str
    before_digest: str | None = None
    after_digest: str | None = None
    supersedes_episode_id: str | None = None                    # correction/supersession relationship between episodes
    created_at: datetime
    updated_at: datetime
    intent: EpisodeIntent
    actions: list[EpisodeActionSummary] = Field(default_factory=list)
    affected_prim_ids: list[str] = Field(default_factory=list)
    feedback: EpisodeFeedback = Field(default_factory=EpisodeFeedback)
    retrieval_text: EpisodeRetrievalText = Field(default_factory=EpisodeRetrievalText)
    # field_name -> vector_id in EpisodeVectorIndex
    embedding_refs: dict[str, str] = Field(default_factory=dict)
```

`episode_id` uses the same timestamp-plus-random style as action IDs but without agent/proposal suffixes: `ep_YYYYMMDDTHHMMSSffffffZ_<base32-40bit>`. It must be generated once by AgentHost when the durable episode shell is created and must remain stable across feedback updates and vector re-indexing.

`SemanticIntentType` should not be copied as a bare string. If importing it from `agents.schemas.planning` would create an ownership cycle, move the enum to a shared schema module such as `theatre_core/schemas/intent.py` and import it from both planning and episode schemas.

### Vector Payloads

Do not embed one large blob. Embed separate fields so retrieval can answer different questions:

```text
intent_embedding      "close intimate camera on Hero, shallow depth of field, melancholic tone"
outcome_embedding     "added camera Cam_03, low frontal angle, 85mm, action succeeded"
preference_embedding  "accepted after lowering camera and tightening lens"
```

This supports different retrieval modes:

1. Similar request retrieval: compare against `intent_embedding`.
2. Similar outcome retrieval: compare against `outcome_embedding`.
3. Preference retrieval: compare against `preference_embedding`, filtered by feedback label/source/confidence.

All vector hits must return episode IDs plus scores. The caller then loads structured `EncodedEpisode` records and applies deterministic filters before including anything in a prompt. Retrieval explanations are generated deterministically from the matched vector field, score, applied filters, and continuity/preference signals. Do not call an LLM to produce `EpisodeHit.reason`.

Example reason:

```text
mode=vector; field=intent; score=0.8732; filters=stage_path,task_types,statuses; signals=explicit_feedback,prim_overlap
mode=structural; sort=updated_at_desc; filters=stage_path,task_types,statuses; signals=explicit_feedback
```

### Episode Vector Index API

`EpisodeVectorIndex` is a replaceable backend boundary. Implementations may use FAISS, hnswlib, sqlite-vss, NumPy, or a remote vector service later, but all backends must satisfy the same contract and return deterministic metadata.

```python
# agents/episode_vector_index.py

class EpisodeVectorRecord(BaseModel):
    vector_id: str                         # must be f"{episode_id}:{field}"
    episode_id: str
    field: Literal["intent", "outcome", "preference"]
    embedding: list[float]
    embedding_model: str
    embedding_version: str
    metadata: dict[str, str] = Field(default_factory=dict)

class EpisodeVectorHit(BaseModel):
    vector_id: str
    episode_id: str
    field: Literal["intent", "outcome", "preference"]
    score: float                           # cosine similarity in [0, 1] for local v1
    metadata: dict[str, str] = Field(default_factory=dict)

class EpisodeVectorIndex(Protocol):
    def upsert(self, records: list[EpisodeVectorRecord]) -> None
        # Insert or replace records by vector_id. Must be idempotent.

    def search(
        self,
        embedding: list[float],
        fields: list[Literal["intent", "outcome", "preference"]],
        limit: int,
        stage_path: str | None = None,
    ) -> list[EpisodeVectorHit]
        # Return nearest hits sorted by descending score.
        # Backend filters may be coarse; EpisodeMemory applies authoritative filters afterward.

    def delete(self, vector_ids: list[str] | None = None, episode_ids: list[str] | None = None) -> None
        # Delete by vector IDs and/or all vectors belonging to episode IDs.

    def rebuild(self, records: Iterable[EpisodeVectorRecord]) -> None
        # Drop and rebuild the index from pre-computed vector records.
        # The index backend does not embed text.

    def status(self) -> dict[str, Any]
        # Return index metadata: backend, embedding_model, embedding_version, dimensions, count, stale flag.
```

`vector_id` format is fixed: `"{episode_id}:{field}"`, where `field` is one of `intent`, `outcome`, or `preference`. This lets `EpisodeMemory` construct IDs for replacement/deletion without backend-specific knowledge.

The vector index backend is vector-only. It never embeds text and never calls an LLM. `EpisodeMemory` owns a configured `Embedder` component that converts query text and episode retrieval text into vectors before calling `EpisodeVectorIndex`. The embedder exposes `embedding_model`, `embedding_version`, and `embedding_dim`; these must match `EpisodeVectorIndex.status()` metadata before vector scores are trusted. If they do not match, mark the index stale and require `EpisodeMemory.rebuild_index()` to re-embed retrieval texts and pass pre-computed `EpisodeVectorRecord` values into `EpisodeVectorIndex.rebuild()`.

### Episode Embedder API

`Embedder` is the only component that turns text into vectors. It is owned by `EpisodeMemory`, not by `EpisodeVectorIndex`.

```python
# agents/episode_embedder.py

class Embedder(Protocol):
    embedding_model: str
    embedding_version: str
    embedding_dim: int

    def embed(self, text: str) -> list[float]
        # Embed one non-empty text string.

    def embed_batch(self, texts: list[str]) -> list[list[float]]
        # Batch embedding for enrich/rebuild paths.
        # Return list order must match input order.
```

`embed_batch()` is required because `rebuild_index()` may need to re-embed thousands of retrieval texts. Implementations should reject empty strings or normalize them before embedding; `EpisodeMemory` should skip missing retrieval fields rather than embedding empty text.

### Episode Store API

`EpisodeStore` owns durable structured storage: the append-only NDJSON journal plus by-ID MessagePack records. It is intentionally separate from the vector index so the index can be deleted and rebuilt.

```python
# agents/episode_store.py

class EpisodeStore(Protocol):
    def append(self, episode: EncodedEpisode) -> None
        # Append to stage journal and write/update by-ID MessagePack.

    def update(self, episode: EncodedEpisode) -> None
        # Write an updated by-ID MessagePack record and append an update event to the journal.

    def get(self, episode_id: str) -> EncodedEpisode | None

    def list(
        self,
        stage_path: str | None = None,
        statuses: list[EpisodeStatus] | None = None,
        updated_before: datetime | None = None,
        limit: int | None = None,
    ) -> list[EncodedEpisode]
        # Deterministic order: newest updated_at first.

    def delete(self, episode_ids: list[str]) -> None
        # Remove by-ID records and append tombstone events to journals.
```

### Retrieval Contract

Episode retrieval is filter-first, vector-second:

```python
class EpisodeQuery(BaseModel):
    stage_path: str | None = None
    # Exact-match continuity hint only. Digests are not fuzzy scene-similarity keys.
    current_scene_digest: str | None = None
    # None means default retrieval statuses: RECORDED and CLOSED.
    # Diagnostics can explicitly request OPEN or ORPHANED.
    statuses: list[EpisodeStatus] | None = None
    task_types: list[EpisodeTaskType] = Field(default_factory=list)
    prim_ids: list[str] = Field(default_factory=list)
    feedback_labels: list[FeedbackLabel] = Field(default_factory=list)
    min_feedback_confidence: float = 0.0
    text: str | None = None
    vector_fields: list[Literal["intent", "outcome", "preference"]] = Field(default_factory=lambda: ["intent"])
    limit: int = 8

class EpisodeHit(BaseModel):
    episode: EncodedEpisode
    score: float | None = None
    matched_field: str | None = None
    reason: str
        # Deterministic retrieval explanation, never LLM-generated.
        # Vector format: "mode=vector; field=<field>; score=<0.0000>; filters=<k=v,...>; signals=<signal,...>"
        # Structural format: "mode=structural; sort=updated_at_desc; filters=<k=v,...>; signals=<signal,...>"

class EpisodeQueryResponse(BaseModel):
    query: EpisodeQuery
    hits: list[EpisodeHit]
```

Recommended retrieval order:

1. Filter by `stage_path` and relevant `task_types` when known.
2. If `statuses is None`, restrict to `RECORDED` and `CLOSED`. Diagnostics can pass explicit statuses to include `OPEN` or `ORPHANED`.
3. Prefer episodes whose `affected_prim_ids` overlap with the current subject.
4. If `text is None`, skip vector search and return structurally filtered records in deterministic order, newest first unless a caller requests another sort in a future schema. Structural hits have `score=None` and `matched_field=None`.
5. If `text` is supplied, embed it with EpisodeMemory's configured `Embedder`, search requested `vector_fields`, then apply authoritative structured filters.
6. Prefer accepted/adjusted episodes with explicit feedback over inferred feedback.
7. Exclude rejected episodes from positive style guidance unless the planner is looking for anti-examples.
8. If `current_scene_digest` is supplied, use it only for exact continuity checks: episodes with `after_digest == current_scene_digest` describe how the current scene may have arrived here; episodes with `before_digest == current_scene_digest` describe changes previously attempted from this exact state. Do not treat digest distance as fuzzy scene similarity.
9. Use `before_digest`/`after_digest` as context, not as proof that the current scene still matches.

Retrieved episodes should be summarized into prompts as precedent, not facts:

```text
Relevant prior episode: user previously asked for an intimate camera on Hero.
Outcome: accepted after lowering the camera and tightening lens.
Use as preference signal only; verify current scene via SceneMemory.
```

### Episode Memory API

```python
# agents/episode_memory.py

class EpisodeMemory:
    def __init__(
        self,
        store: EpisodeStore,
        vector_index: EpisodeVectorIndex,
        embedder: Embedder,
        feedback_window_seconds: int = 600,
    ) -> None
        # embedder owns model/version/dimension and is the only component that turns text into vectors.

    async def create_episode_shell(
        self,
        conversation_id: str | None,
        stage_path: str,
        before_digest: str | None,
        compiled_plan: list[ActionProposal],
    ) -> EncodedEpisode
        # Create a durable, minimal episode from structured plan data.
        # No LLM call; no raw chat persisted.

    async def enrich_episode(
        self,
        episode_id: str,
        decomp: DuniaDecomposition | None = None,
        compiled_plan: list[ActionProposal] | None = None,
        summary: ExecutionSummary | None = None,
    ) -> EncodedEpisode
        # Build/refresh EpisodeIntent and retrieval_text from structured data.
        # May use an LLM only in a background task after planning is complete.
        # Must never block planning or deterministic execution.

    async def record_execution(
        self,
        episode_id: str,
        summary: ExecutionSummary,
        after_digest: str | None,
    ) -> EncodedEpisode
        # Append compact action summaries and affected prim IDs.

    async def record_feedback(
        self,
        episode_id: str,
        feedback: EpisodeFeedback,
    ) -> EncodedEpisode
        # Update feedback label/source/confidence and re-index preference field.

    async def classify_feedback(
        self,
        episode_id: str,
        user_reply: str,
    ) -> EpisodeFeedback
        # Classify into accepted/rejected/adjusted/unknown from the reply.
        # The reply is used transiently and is not stored raw.

    async def query(self, req: EpisodeQuery) -> EpisodeQueryResponse

    def rebuild_index(self, stage_path: str | None = None) -> None
        # Load structured episodes, embed typed retrieval_text fields with self.embedder,
        # then pass pre-computed EpisodeVectorRecord values to EpisodeVectorIndex.rebuild().

def pack_episode(episode: EncodedEpisode) -> bytes
    # Stateless MessagePack serialization helper.

def unpack_episode(payload: bytes) -> EncodedEpisode
    # Stateless MessagePack decode + schema validation helper.
```

Episode creation must not put an LLM on the critical path. The runtime already uses LLMs during planning and decomposition; episode memory should reuse those structured outputs instead of re-reading raw chat. `create_episode_shell()` is deterministic and runs after the plan is compiled. `enrich_episode()` may optionally call an LLM only as a background enrichment step after planning has completed, and the user turn must be able to finish with deterministic extraction alone.

`DuniaDecomposition` is the structured decomposition object produced by Dunia: stage path, camera tasks, face-target tasks, animation tasks, notes, and confidence. If this type moves out of `agents/dunia.py`, it should live in a planning/decomposition schema module and remain importable without constructing a runner.

`create_episode_shell()` must persist a minimum viable shell even when `compiled_plan` is empty. Degenerate episodes are useful for capability gaps, no-op turns, read-only turns that were misrouted, and diagnostics. In this case set `status=RECORDED`, `intent.task_types=[EpisodeTaskType.UNKNOWN]` unless a decomposition gives a better type, leave `actions=[]`, keep `after_digest=None`, and store a deterministic outcome text such as "No executable proposals were compiled." Do not skip persistence solely because no actions ran.

### Agent Integration

Jeeves owns episode creation because Jeeves receives the user-facing request and controls conversation continuity. Dunia and specialist agents may contribute action summaries, but they should not create independent user episodes unless explicitly invoked outside Jeeves.

Flow:

1. `/chat` receives a new user turn.
2. Jeeves asks `SceneMemory.status()` for the current digest when a stage is known.
3. Jeeves delegates to Dunia; Dunia decomposes the task, specialists contribute plans, and `PlanCompiler` produces compiled proposals.
4. `EpisodeMemory.create_episode_shell()` creates a durable minimal episode from the compiled plan and `before_digest`. No LLM call is allowed here.
5. The deterministic executor runs the compiled proposals.
6. After successful or partially successful execution, `SceneMemory.refresh()` updates scene state and yields `after_digest`.
7. `EpisodeMemory.record_execution()` links the episode to the before/after digests and affected prim IDs.
8. `EpisodeMemory.enrich_episode()` builds retrieval text and vector payloads from decomposition, plans, and execution summary. If it uses an LLM, run it asynchronously after planning and execution have left the critical path.
9. The UI or a qualifying next user message supplies feedback.
10. `EpisodeMemory.record_feedback()` stores explicit feedback, or `classify_feedback()` stores inferred feedback with confidence.

For adjustment turns, create a new episode and set its feedback/supersession relationship to the previous episode:

```text
episode A: low camera attempt -> adjusted
episode B: move it lower and tighter -> accepted, supersedes A
```

Supersession is stored on the superseding `EncodedEpisode`, not on feedback. This allows a corrective episode to point at the previous attempt even while the new episode's feedback is still `unknown`.

### Status Transitions

Episode status is an implementation state, not a feedback label.

```text
OPEN      create_episode_shell() persisted before execution linkage
RECORDED  record_execution() completed, or shell was a deterministic no-op/capability-gap record
CLOSED    feedback was recorded, or the feedback window expired with UNKNOWN
ORPHANED  startup recovery found an old OPEN episode that never reached RECORDED
```

Allowed transitions:

```text
OPEN -> RECORDED
OPEN -> ORPHANED
RECORDED -> CLOSED
RECORDED -> ORPHANED   # only if maintenance detects a corrupted/incomplete execution record
```

`record_feedback()` should set `status=CLOSED`. If no explicit or inferred feedback arrives within the configured feedback window, a background maintenance pass may close `RECORDED` episodes with `FeedbackLabel.UNKNOWN`. The default feedback window is 600 seconds wall-clock from `updated_at`, configurable per project or AgentHost settings. `CLOSED` episodes are normal retrieval candidates. `RECORDED` episodes remain retrievable by default because useful execution context may exist before feedback arrives. `OPEN` and `ORPHANED` are excluded by default unless explicitly requested through `EpisodeQuery.statuses`.

The maintenance pass is owned by AgentHost service startup, not by request handlers. During FastAPI lifespan startup, create an `EpisodeMaintenanceTask` background loop alongside the HTTP client/agent hierarchy. It runs one startup sweep immediately, then repeats on a configurable interval, default 60 seconds:

1. Mark stale `OPEN` episodes as `ORPHANED` using the orphan rules.
2. Close `RECORDED` episodes whose feedback window expired with `FeedbackLabel.UNKNOWN`.
3. Mark the vector index stale if embedder metadata differs from index metadata.
4. Log counts only; never block `/chat` or execution.

On shutdown, cancel the maintenance task cleanly before closing the HTTP client.

### Feedback Classification Trigger

Do not run `classify_feedback()` on every subsequent user turn. Inferred feedback is attempted only when at least one of these gates is true:

1. The previous episode is still feedback-pending, belongs to the same `conversation_id`, and was updated recently enough to be conversationally adjacent.
2. The new user message contains an explicit adjustment cue such as "make it", "move it", "change it", "undo that", "closer", "not quite", "keep that", "looks good", or directly references a prim created/touched by the previous episode.
3. The UI sends a feedback event or labels the next message as a response to a specific episode.

Read-only questions such as "what cameras are in the scene?" must not be classified as feedback for the previous episode unless they include an explicit evaluative or corrective cue. When the gate is ambiguous, leave feedback as `unknown`.

### Orphan Handling

`create_episode_shell()` persists `status=OPEN` before execution, so crashes and bridge timeouts can leave incomplete episodes. On AgentHost startup, scan for old `OPEN` episodes:

1. If no actions and no `after_digest` were recorded, mark the episode `ORPHANED` with `FeedbackSource.SYSTEM` and `FeedbackLabel.UNKNOWN`.
2. If actions were recorded but `after_digest` is missing, keep the action summaries, mark `ORPHANED`, and allow a later maintenance task to attach a refreshed digest if safe.
3. Orphaned episodes are excluded from positive preference retrieval by default but remain queryable for diagnostics.
4. Do not delete orphaned episodes automatically in v1; they are useful for crash analysis.

### Retention and Pruning

Episode memory is append-heavy and will accumulate stale preference signals. V1 must provide explicit user-initiated deletion by stage and episode ID, but automatic pruning can remain conservative.

Recommended v1 policy:

1. Keep all episodes by default.
2. Exclude very old, low-confidence inferred feedback from default retrieval unless explicitly requested.
3. Allow `EpisodeQuery` to filter by time range and feedback source in a follow-on schema extension.
4. Provide a future pruning command with dry-run output before deletion.

Future pruning candidates:

1. TTL by age for `unknown` and `orphaned` episodes.
2. Maximum episodes per stage, keeping accepted/explicit-feedback episodes preferentially.
3. Deletion of episodes whose `after_digest` is no longer reachable from any known stage history.
4. User-initiated deletion by project, stage, conversation, prim, or episode ID.

### Service Endpoints

```text
POST /episodes/query            EpisodeQuery -> EpisodeQueryResponse
GET  /episodes/{episode_id}      EncodedEpisode
POST /episodes/{episode_id}/feedback
POST /episodes/rebuild-index
```

The chat endpoint may create/update episodes internally, but explicit feedback should have a direct endpoint so UI controls can record high-confidence labels without forcing the classifier to infer from prose.

### Failure Modes and Guardrails

Episode memory can fail quietly without blocking scene authoring. If the vector backend is unavailable, keep writing structured episodes and mark the index stale. If intent distillation fails, store a minimal episode with `task_types=[EpisodeTaskType.UNKNOWN]` and empty retrieval text. If feedback classification is low confidence, store `unknown` or `adjusted` rather than optimistic acceptance.

Never use episode memory to:

1. Resolve whether a prim currently exists.
2. Recover current transforms.
3. Override an explicit user request in the current turn.
4. Apply a preference without checking task type, subject, feedback confidence, and current scene context.

Episode memory is useful precisely because it is not ground truth: it preserves the messy history of attempts, corrections, and taste signals without corrupting scene-state encoding.

---

## 8. Chat Service Updates

### New NDJSON Event Types

Existing event types are unchanged. New events for the planning/execution pipeline:

```python
# Planning started
{"type": "plan",      "agent": "niepce",  "proposals": 4}

# Individual execution step
{"type": "exec_step", "action_id": "turn_20260509T113012123456Z_K7P4Q.niepce.0.0", "label": "camera.create",
 "tool": "primlib.add_camera", "status": "success"}
{"type": "exec_step", "action_id": "turn_20260509T113012123456Z_K7P4Q.niepce.0.1", "label": "camera.intrinsics",
 "tool": "primlib.set_camera_intrinsics", "status": "failed",
 "error_kind": "bridge_error", "error": "prim not found"}

# Execution batch complete
{"type": "exec_done", "agent": "niepce", "succeeded": 3, "failed": 1}
```

### New Endpoints

```
POST /memory/query          QueryRequest → QueryResponse
POST /memory/query/stream   QueryRequest → NDJSON QueryResponse pages
GET  /memory/status?stage=  → MemoryStatus
POST /episodes/query        EpisodeQuery → EpisodeQueryResponse
GET  /episodes/{episode_id} → EncodedEpisode
POST /episodes/{episode_id}/feedback
POST /episodes/rebuild-index
POST /observer/events       list[SceneChangeEvent] → accepted/journaled count
POST /chat/reset            → unchanged
```

The sync endpoint always returns `application/json`. The stream endpoint always returns `application/x-ndjson` and emits one query page per line using the same `QueryResponse` schema. Do not overload one endpoint with an `Accept` header switch in the first implementation.

`/memory/query/stream` is auto-exhausting: the client sends one `QueryRequest`, the server emits pages sequentially until `next_cursor is None`, then closes the response. Clients do not send follow-up cursor requests to the stream endpoint. Cursor-driven pagination belongs to the sync endpoint.

Episode endpoints are JSON-only in the first implementation. Episode query responses must include the structured record, vector score, matched field, and a short retrieval reason. Feedback writes must support explicit UI labels without requiring an LLM classifier.

---

## 9. Files to Create / Modify

| File | Action | Purpose |
|---|---|---|
| `agents/schemas/__init__.py` | **New** | Package root |
| `agents/schemas/config.py` | **New** | `LLMProvider`, `LLMProviderConfig`, `AgentAllowlist` |
| `agents/schemas/planning.py` | **New** | `ActionProposal`, `AgentPlan`, `ProposalKind`, `SemanticIntentType`, `SemanticIntent`, `CapabilityGap` |
| `agents/schemas/execution.py` | **New** | `ExecutionResult`, `ExecutionSummary`, `ValidationResult`, `ErrorKind` |
| `theatre_core/schemas/scene.py` | **New** | Shared scene schemas: `Vec3f`, `Quatf`, `Transform`, `BasisVectors`, `PrimType`, node records, `AnyNode`, `SceneGraph` |
| `agents/schemas/scene.py` | **Optional compat** | Re-export shared scene schemas only; no agent-owned scene schema definitions |
| `agents/schemas/memory.py` | **New** | `EncodedScene`, `EntityTensorLayout`, Memory API types |
| `agents/schemas/skill_memory.py` | **New** | `SkillSectionType`, `SkillSection`, `EncodedSkill` |
| `agents/schemas/episode_memory.py` | **New** | `EncodedEpisode`, intent/outcome/feedback schemas, episode query schemas |
| `agents/episode_store.py` | **New** | Durable NDJSON journal + by-ID MessagePack store contract/implementation |
| `agents/episode_embedder.py` | **New** | Embedding interface and configured local/provider embedder implementation |
| `agents/skill_memory.py` | **New** | `SkillMemory` class |
| `agents/episode_memory.py` | **New** | Episode journal, MessagePack persistence, feedback classification, vector-index integration |
| `agents/episode_vector_index.py` | **New** | Replaceable local vector backend interface and rebuild logic |
| `agents/skills/` | **New dir** | Skill `.md` source files (one per skill) |
| `agents/schemas/observer.py` | **New** | `SceneChangeEvent`, `EventJournal` |
| `agents/llm_factory.py` | **New** | `build_chat_model(LLMProviderConfig) → BaseChatModel` |
| `agents/executor.py` | **New** | `DeterministicExecutor` |
| `agents/memory.py` | **New** | `SceneMemory` class |
| `agents/observer.py` | **New** | `StageObserver` |
| `theatre_core/schemas/__init__.py` | **New** | Shared schema package root |
| `agents/runtime.py` | **Rewrite** | LangChain `Runnable` + `RunnableWithHITL` |
| `agents/registry.py` | **Update** | Parse `AgentAllowlist`, call `build_chat_model()` per-agent |
| `agents/key.py` | **Update** | Support `"file:<path>"` and `"env:<VAR>"` sources |
| `agents/allowlists/*.json` | **Update** | Replace `"model"` with `"llm": {provider, model, api_key_source}` |
| `service/api.py` | **Update** | Catch `SuspendForUser`; emit `plan`/`exec_step`/`exec_done` events; add `/memory/*`, `/episodes/*`, and `/observer/events` endpoints |
| `theatre_mcp/wire.py` | **Update** | Import shared scene schemas from `theatre_core/schemas/scene.py`; never import scene schemas from `agents` |
| `pyproject.toml` | **Update** | Add `langchain-core`, `langchain-anthropic`, `langchain-openai`, `langchain-google-genai`, `langchain-ollama`, `torch`, `msgpack`, and optional vector-index dependencies; declare `theatre_core*` as a package alongside `theatre_mcp*`, `agents*`, `service*` |

---

## 10. Test Plan

| Test file | Coverage |
|---|---|
| `tests/test_llm_factory.py` | Each provider builds without error (mock API key); unknown provider raises |
| `tests/test_planning.py` | `AgentPlan` structured output round-trip via mocked LLM; semantic intents and capability gaps validate cleanly |
| `tests/test_executor.py` | Allowlist validation; structured error kinds; semantic-intent expansion; capability-gap blocking; topological ordering; partial failure + skip propagation; bridge failures |
| `tests/test_scene_ir.py` | `SceneGraph` discriminated union deserialization from `theatre_core`; canonical digest golden vectors excluding `world_bases`; `SceneNode` → `CameraNode` etc.; prim_id integrity |
| `tests/test_memory.py` | `encode(SceneGraph) → EncodedScene → decode()` produces identical graph; schema mismatch returns `SchemaMismatchError`; null masks preserve missing optional fields; paginated queries return stable cursors; `BY_PROXIMITY` filter shape validates; `export_debug_json` is valid JSON; schema version tag present |
| `tests/test_skill_memory.py` | `encode(skill.md)` produces `EncodedSkill` with correct section types; operation headings and ordered steps are preserved; `decode()` output contains no prose, only directives; `is_stale()` detects source file changes; `load_for_agent()` concatenates multiple skills correctly |
| `tests/test_episode_memory.py` | `create_episode_shell()` is deterministic and stores no raw chat; empty compiled plans still persist a minimum shell; typed retrieval text validates; `record_execution()` links before/after digests and affected prim IDs; status transitions are enforced; feedback labels preserve source/confidence; adjusted episodes supersede previous attempts; orphaned open episodes are marked on startup; corrupted vector index can be rebuilt from MessagePack |
| `tests/test_episode_retrieval.py` | Filter-first retrieval; structural-only query returns `score=None` and `matched_field=None`; task-type list filtering; status default/exclusion behavior; deterministic `EpisodeHit.reason`; exact `current_scene_digest` continuity behavior; vector hits load structured records; rejected episodes are not returned as positive guidance unless requested; embedding model/version mismatch marks index stale; feedback classifier gates avoid read-only turns |
| `tests/test_episode_vector_index.py` | `upsert()`, `search()`, `delete()`, `rebuild()`, and `status()` satisfy the backend contract; rebuild from structured episodes is deterministic |
| `tests/test_episode_store.py` | Journal append/update/get/list/delete semantics; tombstone events; deterministic newest-first listing; by-ID MessagePack survives fresh process load |
| `tests/test_episode_embedder.py` | `embed()` and `embed_batch()` expose stable model/version/dim metadata; batch output order matches input |
| `tests/test_episode_maintenance.py` | Startup sweep marks stale `OPEN` episodes orphaned; periodic pass closes expired `RECORDED` episodes; shutdown cancels background task cleanly |
| `tests/test_observer.py` | UE event ingestion; digest mismatch on startup → graph diff + `OFFLINE` events; agent tool dispatch → `AGENT_TOOL` event appended to journal; duplicate C++/executor events are coalesced |
| `tests/test_runtime_hitl.py` | **Preserved unchanged** |
| `tests/test_wire.py` | **Preserved unchanged** |
| `tests/test_key.py` | **Preserved unchanged** |

---

## 11. Assumptions

- LangChain is the LLM abstraction layer. No direct `anthropic`, `openai`, or other provider SDK imports in the agent host outside `llm_factory.py`.
- The UE bridge HTTP interface (`/exec`) is unchanged.
- MCP stdio server (`theatre_mcp/server.py`) is unchanged. Shared scene schemas come from `theatre_core`, not from `agents`.
- `querylib` UE-side scripts will be updated to emit `SceneGraph`-compatible JSON in a follow-on task; the encoder accepts both formats during transition.
- The initial PyTorch encode/decode path is CPU-compatible and has no GPU requirement. Later memory features may opt into GPU acceleration.
- `torch`, `msgpack`, and LangChain provider packages are added as optional extras in `pyproject.toml` to avoid breaking the minimal install for users who only run the MCP server.
- Live user-edit observation requires a UE-side C++ observer/broadcaster. AgentHost alone can only detect offline drift or changes reported through the bridge.
- Episode memory is non-authoritative by design. It may guide planning and explain provenance, but all current scene facts must be verified through `SceneMemory` or the live bridge.
- Episode memory stores distilled intent, outcome, and preference summaries, never raw chat transcripts. Vector indexes are rebuildable accelerators over structured episode records.
- The first vector backend is local and replaceable. Embedding model/version changes require re-indexing before scores are comparable.
