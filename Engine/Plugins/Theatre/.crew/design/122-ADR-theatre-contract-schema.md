# 122 — ADR: `theatre_contract.json`, the one generated contract between the plugin, theatre_py and the agent host

- **Status:** PROPOSED (not ratified). Nothing here is built. No code was changed to write it.
- **Date:** 2026-11-19
- **Parent:** doc 121 (brief, codebase migration), decisions 4, 5 and 7.
- **Door:** ONE-WAY for the file's shape (`contract_schema`), the alias record, and the scope enum. Two-way for where
  each generated file sits, the C++ namespace names and the domain split of wrappers.
- **Evidence rule:** every `file:line` below was read for this ADR on 2026-11-19 (working tree, uncommitted changes included,
  no git). Where a number in doc 121 does not match what is on disk, section 1.2 says so.

---

## 0. Decision in one paragraph

theatre_py **declares** every handler's facts in the handler module (scope, saves, domain, wire types, refusal, aliases) and the
shared rule tables in plain literal modules. One generator in theatre_py reads them **by parsing source, not importing it**, and
writes `theatre_contract.json`. From that file the same run derives `theatre_tools.json` (unchanged shape, additive keys only), a
C++ header + typed wrappers, and shared golden-vector files. All generated files are **committed in the plugin**; the lead's
build never runs Python. Staleness is caught only by **regenerate-and-diff in CI**, never by mtime. Hashed bake strings
(`bake:solverFingerprint` versions) stay where they are; the contract **checks** them, it does not own them.
`theatre_dispatch_agent` enforces scope (unscoped = refused). The agent host handshakes through a new read tool; a host that does
not handshake (the shipped legacy stack) keeps working.

---

## 1. Context

### 1.1 What exists today (verified)

| Fact | Where |
|---|---|
| Handler discovery is filesystem-only over five libs; bare + `lib.cmd` names; collisions raise | `Content/Python/scripts/theatre_dispatch.py:170`, `:210-251`, `:254-277` |
| Dispatcher refuses a theatre_py whose declared Theatre build range excludes this build | `theatre_dispatch.py:183-207`; `C:\dev\python\theatre_py\python\utils\theatre_compat.py:18,23,34-39` |
| `theatre_dispatch_agent` checks `THEATRE_AGENT_REFUSED` and the scene camera, **not** `THEATRE_MUTATION_SCOPE` | `theatre_dispatch.py:362-372`, `:375-415` |
| `/exec` forwards the request body verbatim to `theatre_dispatch_agent`; one bearer token, no caller identity | `Source/TheatreAgentBridge/Private/TheatreAgentBridge.cpp:80-81`, `:534-604`, `:318-345` |
| Tool spec generator **imports** every handler module (needs pxr), emits `x-error` rows instead of failing, copies `THEATRE_MUTATION_SCOPE` to `x-mutation-scope`, drops refused modules | `Content/Python/scripts/tools/gen_theatre_api.py:339-396` (`:378`, `:383-384`, `:367-368`) |
| Regeneration runs **on import, at runtime**, on an mtime test that ignores `_`-prefixed modules and the generator itself | `theatre_dispatch.py:283-290`; `gen_theatre_api.py:437-485` (`:473`) |
| The comment says the `.pyi` is committed; CLAUDE.md says it is not tracked. One of them is wrong. | `theatre_dispatch.py:284` |
| MCP server builds its tools from `theatre_tools.json` (bare names, cmd = `x-lib.name`), registers **no annotations** | `C:\dev\python\theatre_py\mcp_server\tools_generated.py:15-23`, `:123-158`; `mcp_server/server.py:16` |
| choreoGRAPH binder reads `x-mutation-scope` from the file (not MCP), binds read tools from **explicit lists**, auto-binds only `propose_*` with scope `proposal`, refuses to start if a director-only name appears; its `AGENT_REFUSED` set is **hand-kept** (11 names) | `C:\dev\python\theatre-agents\mihira_agents\src\mihira_agents\agents\choreograph\binder.py:9-25`, `:42-58`, `:60-93`, `:144-153`, `:182-195` |
| The shipped host is the **legacy** stack (`server.app:app` = repo-root `server/app.py` + `mvl_agents`), not `mihira_agents` | `C:\deployments\packaging\release.spec.json:34-41`; `C:\dev\python\theatre-agents\server\app.py:13-14,32-39` |
| Legacy Dunia writes through **unscoped** handlers and, on its direct backend, sends **lib-qualified** names to `/exec` | `C:\dev\python\theatre-agents\mvl_agents\agents\dunia\nodes\execute_ops.py:32-40`, `:47-54` |
| Three separate encodings of "does this handler write": the scope constant, write_guard's hand lists, scene_camera's lib list | `theatre_py\python\utils\write_guard.py:19-23,44-78`; `utils\scene_camera.py:29-30,63` |
| Two **inner** command-name allowlists keyed on `lib.cmd` strings; C++ submits into them | `theatre_py\python\animlib\_blocking_proposal.py:57-115,949`; `animlib\apply_manual_route_edit.py:10,126,136`; `Source/Theatre/Public/Blocking/TheatreRouteEdit.h:638-648` |
| C++ wire encoding: `FVector`→`vec3`, `FQuat`/`FRotator`→`quatf`, `FTransform`→`transform`; Python decodes `vec3` to **`Gf.Vec3f` (float32)** and expands `transform` into three kwargs | `Source/Theatre/Public/TheatreStatics.h:84-121`; `theatre_dispatch.py:119-142`, `:313-319` |
| `TheatreExecutePythonCmd` swallows a Python exception as `""`; the `...Json` variant was added to see it | `TheatreStatics.h:294-313`; `Source/Theatre/Private/TheatreStatics.cpp:73-120` |
| Fingerprint CODE keys are a hand array in C++ (20 keys) | `Source/Theatre/Private/Blocking/TheatreShotSimCommon.cpp:489-497` |

### 1.2 Where I disagree with doc 121's numbers

| Doc 121 says | Measured | Evidence |
|---|---|---|
| `THEATRE_BUILD_MAX = 1` never moved | **`THEATRE_BUILD_MAX = 2`**, and `Theatre.uplugin` `"Version": 2`. The module's own docstring still says "1 today and has never been bumped" — that stale sentence is probably the source. `Theatre.uplugin` is in the uncommitted-changes list, so the committed tree may still read 1. | `theatre_compat.py:8-11` vs `:23`; `Theatre.uplugin:3` |
| 90 of 270 tools unscoped | **90 unscoped is right; the totals are not.** 294 dispatchable modules on disk; 21 agent-refused (excluded from the spec, all 21 already scoped); 273 agent-visible = 183 scoped + 90 unscoped. The working-copy `theatre_tools.json` has **272** tools (182 scoped + 90): it is missing `querylib.get_scene_format_version`, i.e. **stale again today**. `write_guard.py:20` says 87 unscoped — also stale. | Glob `{lib}/[!_]*.py` = 294; grep `^THEATRE_MUTATION_SCOPE` = 204 files; grep `^THEATRE_AGENT_REFUSED` = 21; `theatre_tools.json` tool-name count 272, `x-mutation-scope` count 182; `get_scene_format_version` absent |
| 80 raw command strings (Theatre 57, Editor 20, Mocap 3) | **Far more.** 168 lines carry a `"lib.cmd"` literal across 23 files (19 of them in `TheatreRouteGroupTest.cpp`), plus 31 bare-name first arguments to `TheatreExecutePythonCmd[Json]` (23 in `TheatreStatics.cpp`, 3 `TheatreEditor.cpp`, 2 `TheatreCameraConsole`, 1 each harness / `TheatreTimeline.cpp` / `TheatreGenAnimEditor`). By module (literal occurrences, tests excluded): Theatre ≈ 125, TheatreEditor 50, TheatreMocapEditor 4, TheatreCameraConsole 2, TheatreGenAnimEditor 1. About 77 distinct `lib.cmd` names + ≥ 27 distinct bare names. Call sites that build the name in a variable are not in these counts. I could not reproduce 57/20/3 under any pattern I tried. | grep `"(primlib\|animlib\|assetlib\|stagelib\|querylib)\.[a-z_]+"` over `Source/`; grep `TheatreExecutePythonCmd(Json)?\(\s*TEXT\("[a-z_]+"\)` |
| UI hardcodes 63 handler strings | TheatreEditor alone: **50** literal occurrences (`STheatreBlockingActorTab.cpp` 40, `TheatreBlockingTieService.cpp` 5, `TheatreBlockingTraversalConsole.cpp` 2, `TheatreEditor.cpp` 3). Not reproduced. | same greps |
| 10 hand-bumped version constants | **22 hand-bumped fingerprint versions**: 10 in C++ (`TheatreShotSimCommon.h:29,58,64,81,89,94,102,109,117`; `TheatreRouteSit.h:89`) and 12 in Python (`_route_kinematic.py:66,80,86,93,97,101`; `_route_bank.py:38`; `_route_camfollow.py:34`; `_route_clearance.py:36`; `_route_follows.py:50`; `_route_ground.py:55`; `convert_mocap_take.py:40`). Plus ≥ 8 schema-version integers (`_route_take.py:46`, `_direction.py:35`, `_direction_bakes.py:33`, `_direction_kinds.py:30`, `_gen_anim.py:69`, `_gen_anim_snapshot.py:58`, `scene_data.py:48`, `_wrapper_layers.py:91`). | greps for `CodeVersion = TEXT` and `_VERSION = ` |
| ~20 C++↔Python rule mirrors | **Holds.** 21 found; inventory in section 7. | section 7 |
| Python command names are persisted somewhere (asked to check) | **Not found in durable data.** Proposal ops and history are in-memory (`_blocking_proposal.py:37,173-205`); host conversation history is in-memory (`server/app.py:60,109,175`); host traces are `.jsonl` logs written, never read back (`server/app.py:158`). C++ undo transactions are in memory. **Not exhaustive**: I did not scan every USD/take file. Section 10 adds a CI grep so this stays true. | as cited |

Consequence of the last row: renaming `animlib.x` → `routelib.x` is **not** a doc 105 data-format change, provided the CI grep
stays green. It **is** a wire change for three readers: C++ (fixed by wrappers), the two inner allowlists, and the legacy host's
direct backend (`execute_ops.py:32-40`). MCP tool names are **bare** (`tools_generated.py:15-23`), so a lib move with an unchanged
stem changes nothing an agent model sees.

---

## 2. Decision

### 2.1 Declarations (the only hand-written source)

Each dispatchable handler module declares, at module level, as **literals** (the generator reads them with `ast.literal_eval`):

| Constant | Values | Required | Notes |
|---|---|---|---|
| `THEATRE_MUTATION_SCOPE` | `read` \| `session` \| `proposal` \| `write-stage` \| `write-asset` | **yes** — CI red when missing | `session` is NEW (open question Q1): in-memory composition / edit-target only, never authors a layer. Today's `write_guard._VIEWING` (`write_guard.py:58-63`). |
| `THEATRE_SAVES` | `none` \| `layer` \| `disk` | **yes** | `none` = authors nothing; `layer` = authors in memory, never `Save()`/`Export()`; `disk` = may write a file (directly or through a composed helper such as `build_prim_hierarchy_over`). Declared, because docstrings lie: `primlib/add_light.py:23` says "Does NOT save", `:73` calls `master.Save()`. |
| `THEATRE_DOMAIN` | `stage` \| `sequence` \| `camera` \| `sim` \| `asset` \| `query` | no | Default derived from lib by a table in the generator; picks the C++ wrapper namespace / future module (doc 121 decision 7). |
| `THEATRE_WIRE` | `{param: "vec3"\|"quatf"\|"transform"\|"json"}` | when needed | Required for any param a C++ wrapper must encode and whose annotation is ambiguous (`list`, `dict`, `Any`, unannotated). See 4.1 for why this cannot be inferred. |
| `THEATRE_AGENT_REFUSED` | `"<why>"` | no | Unchanged meaning (`theatre_dispatch.py:362-372`). |
| `THEATRE_ALIASES` | `[{"name": "animlib.set_route_mark", "last_caller_build": 2}]` | no | Old names that resolve to this handler. Section 6. |

Shared rule data lives in existing literal constants (e.g. `animlib/_route_bakeable.py:166`) plus **one new** literal module,
`theatre_py/python/utils/contract_rules.py`, for tables that today exist only in C++ (fingerprint code keys, the offset op name,
the refusal prefix). The generator's `RULE_SOURCES` table names each `(module, constant)`; a missing constant is a hard error.

### 2.2 The file — `theatre_contract.json`

JSON, UTF-8, LF, keys sorted, two-space indent, **no timestamps** (byte-stable so `git diff --exit-code` is meaningful). Annotated
example (comments are for this document; the file has none):

```jsonc
{
  "contract_schema": 1,                       // shape of THIS file; consumers refuse a value they don't know
  "surface": {
    "version": "1.0.0",                       // semver of the handler surface (section 5)
    "hash": "sha256:9c1e...",                 // over canonical handler entries EXCLUDING doc text
    "theatre_py_rev": "a759a38"               // git rev the generator ran on; the only provenance field
  },
  "theatre_build": { "min": 1, "max": 2 },    // copied from utils/theatre_compat.py; NOT a contract version
  "scene_format": { "python_writes": 2, "legacy": 1, "key": "theatre:sceneFormat" },
  "scopes": ["read", "session", "proposal", "write-stage", "write-asset"],
  "wire_types": {
    "vec3":      { "fields": ["x","y","z"], "python": "Gf.Vec3f", "precision": "float32" },
    "quatf":     { "fields": ["w","x","y","z"], "python": "Gf.Quatf", "precision": "float32" },
    "transform": { "fields": ["location","rotation","scale"], "expands_kwargs": true }
  },
  "handlers": {
    "primlib.add_light": {
      "lib": "primlib", "name": "add_light", "domain": "stage",
      "scope": "write-stage",                 // was unscoped: assigned in migration step M2
      "saves": "disk",
      "agent_refused": null,
      "allowlists": [],                       // membership in proposal WHITELIST / _MANUAL_CMDS
      "params": [
        { "name": "stage_path", "type": "str",  "required": true },
        { "name": "light_type", "type": "str",  "required": true },
        { "name": "location",   "type": "list", "wire": "vec3", "required": true },
        { "name": "shot_only",  "type": "bool", "required": false, "default": false }
      ],
      "returns": "str",
      "doc": "Define a UsdLux light prim in master, ...",
      "aliases": []
    },
    "routelib.set_route_mark": {              // illustrative: AFTER the doc 121 decision-7 move
      "lib": "routelib", "name": "set_route_mark", "domain": "sequence",
      "scope": "write-stage", "saves": "layer", "agent_refused": null,
      "allowlists": ["proposal", "manual_edit"],
      "params": [ "..." ],
      "aliases": [ { "name": "animlib.set_route_mark", "introduced_build": 3, "last_caller_build": 2 } ]
    },
    "querylib.get_route_take": { "scope": "read", "saves": "none", "...": "..." }
  },
  "aliases": {                                // flat index, derived from handlers[*].aliases, for O(1) resolution
    "animlib.set_route_mark": "routelib.set_route_mark"
  },
  "rules": {
    "standing_beat_kinds": { "value": ["fall","idle","lookAround","perform","turn"],
                             "source": "animlib/_route_bakeable.py:STANDING_BEAT_KINDS",
                             "cpp_check": "TheatreRouteTiming::IsStandingBeatKind" },
    "already_down_lead_seconds": { "value": 3.0, "source": "animlib/_route_take.py:ALREADY_DOWN_SECONDS",
                                   "cpp_check": "TheatreRouteTiming::GAlreadyDownLeadSeconds" },
    "offset_op_name": { "value": "xformOp:transform:theatreOffset", "source": "primlib/_xform_offset.py:OFFSET_OP_NAME",
                        "cpp_check": "TheatreTakeOffset::OffsetOpName" },
    "refused_prefix": { "value": "THEATRE_REFUSED:", "...": "..." }
  },
  "fingerprint": {
    "code_keys": ["bank","camfollow","clear","code","convoy","engine","face","faceoff","fall","getup","ground",
                  "hold","pair","route","sit","stride","sync","tuck","upper","vaultdrop"],
    "python_versions": { "bank": "route-bank/1 2026-11-04", "...": "..." },   // OBSERVED, never generated into C++
    "owners": { "code": "both (C++ GCodeVersion; Python KINEMATIC_CODE_VERSION on kinematic takes)", "bank": "python", "sit": "cpp", "...": "..." }
  },
  "goldens": [ "golden/standing_take.json", "golden/pair_catalogue.json", "..." ],   // section 7
  "cpp_calls": ["primlib.add_light", "querylib.get_route_take", "..."]             // section 4.1, CI-maintained
}
```

Field rules: `handlers` keyed by canonical `lib.name`; every handler has every field (no optional-by-omission except `default`);
`params` in signature order; `*args`/`**kwargs` in a handler signature is a generator error (the wrapper and MCP cannot type it).

---

## 3. Generation pipeline

1. **Generator lives in theatre_py** (`theatre_py/tools/gen_contract.py`), because the declarations live there and theatre_py ships
   on its own (`theatre_compat.py:3-5`). The plugin's `gen_theatre_api.py` is retired; the plugin keeps no generator logic.
2. **Parse, don't import.** `ast` over each `{lib}/[!_]*.py`: the public function whose name equals the stem, its signature,
   annotations as source text, `ast.literal_eval` defaults, `ast.get_docstring`, and the module-level constants of 2.1.
   Reasons: no pxr / UE needed (runs on the Jenkins box with plain Python 3.11), no module bodies executed, no `write_guard`
   wrapping in the way, and an unparseable handler is a **hard error**, never an `x-error` row (`gen_theatre_api.py:378,388`).
   A handler re-exported or built dynamically (not a plain `def`) fails generation and must be rewritten as a plain `def`.
3. Outputs, all from one run, all deterministic:
   - `theatre_contract.json`
   - `theatre_tools.json` — **derived view**, same shape as today plus additive keys (`x-saves`, `x-surface-version`,
     `x-domain`). Readers that ignore unknown keys (binder `binder.py:123-139`, MCP `tools_generated.py:123-158`) are unaffected.
   - `theatre_api.pyi` — kept, untracked (settle the `theatre_dispatch.py:284` contradiction by fixing the comment).
   - `TheatreContract.generated.h` / `.cpp` — constants + typed wrappers (section 4.1).
   - `golden/*.json` — shared test vectors (section 7).
4. **Where the outputs live: committed in the plugin.** `Content/Python/scripts/theatre_contract.json`,
   `Content/Python/scripts/theatre_tools.json` (path unchanged: three consumers hard-code it,
   `mihira_agents\tests\unit\_choreograph_fixtures.py:31`, `test_static_invariants.py:27`, `scripts\latency_eval.py:43`),
   `Source/Theatre/Public/Generated/` today, moving to `TheatreCore` when doc 121's module split lands, and
   `Content/Contract/golden/`. The lead's UBT build reads committed files only and never needs a theatre_py checkout.
5. **No runtime regeneration.** Delete the import-time `is_stale()`/`generate()` call (`theatre_dispatch.py:283-290`). It writes
   into the install tree at runtime, its mtime test is blind to `_` modules (`gen_theatre_api.py:473`), and it was the mechanism
   that let the spec go five weeks stale. Freshness is CI's job (section 10).

Pushback 1 (cross-repo build coupling) — **accepted, resolved this way**: the coupling moves from the build to CI. The plugin pins
the rev it was generated from (`surface.theatre_py_rev`); the verify job checks out theatre_py at that rev, regenerates, and
fails on any diff. A developer changing a handler runs the generator and commits the plugin diff alongside — two PRs, same review.

---

## 4. Consumers

### 4.1 C++: generated header + typed wrappers

**Real call site today** (`Source/Theatre/Private/TheatreStatics.cpp:346-358`): positional `[StagePath, Type, Location]` with
`Location` an `FVector` (→ `vec3`), kwarg `shot_only` only when true, result ignored, a Python exception swallowed to `""`
(`TheatreStatics.h:296-301`). Handler: `primlib/add_light.py:20` `def add_light(stage_path: str, light_type: str, location: list,
shot_only: bool = False) -> str`, which saves master (`:73`) and is unscoped today.

**Generated** (namespace from `domain`; one struct per handler; exact text illustrative):

```cpp
// GENERATED from theatre_contract.json (contract_schema 1, surface 1.0.0, sha256:9c1e...). Do not edit.
namespace TheatreCmd::Stage
{
	/** primlib.add_light | scope write-stage | saves DISK | agent: allowed
	 *  Define a UsdLux light prim in master, ... (first paragraph of the docstring) */
	struct FAddLightArgs
	{
		FString StagePath;          // stage_path: str, required
		FString LightType;          // light_type: str, required
		FVector Location;           // location: THEATRE_WIRE vec3 -> {"__type__":"vec3",x,y,z} -> Gf.Vec3f (float32)
		TOptional<bool> ShotOnly;   // shot_only: bool = False; unset = omitted, the handler's default applies
	};
	inline constexpr ETheatreSaves AddLightSaves = ETheatreSaves::Disk;
	inline constexpr ETheatreScope AddLightScope = ETheatreScope::WriteStage;
	THEATRE_API FTheatreCallResult AddLight(const FAddLightArgs& Args);
}

// .generated.cpp
FTheatreCallResult TheatreCmd::Stage::AddLight(const FAddLightArgs& A)
{
	TSharedRef<FJsonObject> K = MakeShared<FJsonObject>();
	K->SetField(TEXT("stage_path"), TheatreJson::Val(A.StagePath));
	K->SetField(TEXT("light_type"), TheatreJson::Val(A.LightType));
	K->SetField(TEXT("location"),   TheatreJson::Val(A.Location));          // existing overload, TheatreStatics.h:84
	if (A.ShotOnly.IsSet()) { K->SetField(TEXT("shot_only"), TheatreJson::Val(A.ShotOnly.GetValue())); }
	return TheatreContract::Call(TEXT("primlib.add_light"), K);              // the ONLY place the string exists
}
```

Call site becomes `TheatreCmd::Stage::AddLight({StagePath, Type, Location, bShotOnly ? TOptional<bool>(true) : TOptional<bool>()});`.

Rules the generator follows:
- **Kwargs only.** Every argument is sent by name; unset optionals are omitted (same policy as `tools_generated.py:143-146`).
  Python binds by name, so the decoded call is identical to today's positional one.
- **Wire type preserved, never "improved".** C++ `TheatreJson::Val` overloads stay the encoders. A `list` param that C++ feeds
  an `FVector` today **must** be declared `THEATRE_WIRE = {"location": "vec3"}`; the generator refuses to emit a wrapper for an
  ambiguous param without one. Inferring "list → `TArray<double>`" would silently switch the handler from a float32 `Gf.Vec3f`
  (`theatre_dispatch.py:121`) to float64 Python floats — plausibly-identical scenes that differ in the last bits of every
  authored position. `transform` params are emitted knowing the dispatcher expands them into `location/rotation/scale`
  (`theatre_dispatch.py:315-317`); a handler declaring a `transform` param must actually accept those three names (generator check).
- **`saves` surfaces** as the `...Saves` constant and in the doc comment; callers that manage dirty state or save prompts can
  `static_assert` on it. It is metadata, not behaviour: the wrapper does not save or skip saving.
- **Result:** `FTheatreCallResult { bool bOk; FString Error; FString Text; TSharedPtr<FJsonValue> Json; }`, built on the
  `TheatreExecutePythonCmdJson` path (`TheatreStatics.cpp:73-120`) so a Python exception is **reported**, not swallowed, with
  the repr un-escaping the GenAnim path already does (`TheatreStatics.h:305-308`). This is a behaviour change for callers that
  relied on `""`; each migrated call site must handle `bOk == false` (log at least) — reviewed per slice.
- **Inner allowlist ops** (`SubmitEdit(Cmd, ...)`, `TheatreRouteEdit.h:644`): the generator emits a typed
  `TheatreCmd::ManualEdit::FSetRouteMark` step builder for each handler whose `allowlists` contains `manual_edit`, so the 40 strings
  in `STheatreBlockingActorTab.cpp` disappear too.

**"Build fails on unknown name", mechanically:**
1. C++ never spells a command string outside `Generated/`. A handler removed or renamed in theatre_py → regenerated header lacks
   `TheatreCmd::…::Fn` → every call site is a **compile error** on the next build. Wrappers exist for every handler; only used
   ones matter.
2. After migration, `TheatreExecutePythonCmd`/`...Json` move to `private:` behind `TheatreContract::Call` (or `UE_DEPRECATED` for
   one release first). Any new raw call fails to compile.
3. CI lint (section 10, C6) fails on any `TEXT("(primlib|animlib|assetlib|stagelib|querylib|routelib|sequencelib|cameralib)\.`
   literal outside `Generated/` — covers strings built for `SubmitEdit`, logs excepted by an explicit allow-comment.
4. **Cross-repo half:** theatre_py ships patches on its own, so a theatre_py patch could remove a handler a *shipped* C++ build
   calls; no compiler sees that. The contract carries `cpp_calls` (names the plugin's C++ actually uses, computed by CI from
   `TheatreCmd::` usages and diff-checked). theatre_py keeps `contract/cpp_calls/build_<N>.json` for every build in
   `[THEATRE_BUILD_MIN, THEATRE_BUILD_MAX]`; theatre_py CI fails if any listed name is missing (and not aliased) or its required
   params changed. At load, the dispatcher re-checks the running build's list against the live index and raises like
   `_check_theatre_py_compat` does (`theatre_dispatch.py:196-207`).

### 4.2 Dispatcher

- `_build_index` additionally loads the committed contract, registers `aliases` into `_NAMESPACED` (old name → new dotted),
  and runs the `cpp_calls` check above.
- `_canonical_cmd` (`theatre_dispatch.py:340-349`) resolves aliases first, so refusal, scope and scene-camera checks are judged on the
  canonical name. The inner allowlists (`_blocking_proposal.WHITELIST`, `apply_manual_route_edit._MANUAL_CMDS`) call the same
  canonicaliser before membership tests — otherwise an aliased op is refused there even though the dispatcher accepts it.
- `write_guard.is_guarded` becomes `scope in {"write-stage","write-asset"}`; `_UNSCOPED_READS` and `_VIEWING` are deleted once
  every handler is scoped (they become `read` / `session`). `scene_camera.is_read` uses `scope == "read"` instead of the lib name
  (`scene_camera.py:29-30`) — the lib-name rule breaks the moment handlers move out of `querylib`.

### 4.3 Agent host

- `theatre_tools.json` keeps working for both stacks (additive keys only).
- choreoGRAPH's hand-kept `AGENT_REFUSED` (`binder.py:42-55`, 11 names vs 21 refused modules) is replaced by the contract's
  `agent_refused`, read from `theatre_contract.json` beside `THEATRE_TOOLS_JSON`.
- Handshake: section 5.3.

### 4.4 MCP annotations

`tools_generated.py` registers `ToolAnnotations` (fields verified against the MCP 2025-06-18 schema: `readOnlyHint`,
`destructiveHint`, `idempotentHint`, `openWorldHint`) from the contract:

| scope | readOnlyHint | destructiveHint | openWorldHint |
|---|---|---|---|
| read | true | false | true only for `assetlib` HTTP reads, else false |
| session | false | false | false |
| proposal | false | false | false |
| write-stage / write-asset | false | true | false |

The spec says clients **MUST** treat annotations as untrusted. They are a convenience for generic MCP clients; **enforcement is in
the dispatcher** (section 9), and choreoGRAPH keeps reading scope from the contract file, not from annotations.

---

## 5. Versioning and the handshake

### 5.1 Three numbers, three questions — do not merge them

| Number | Question it answers | Owner | Bumped when |
|---|---|---|---|
| `contract_schema` (int) | "Can I parse this file?" | generator | the JSON shape changes incompatibly. Readers refuse unknown values. Additive fields do not bump it. |
| `surface.version` (semver) + `surface.hash` | "Which handler API is this?" | generator, computed | MAJOR: handler removed, alias expired, required param added, param removed/renamed, param type or wire changed, scope **widened** (e.g. read → write-stage). MINOR: handler added, optional param added, alias added, scope narrowed. PATCH: doc text only (hash unchanged). The generator **computes** the bump by diffing against the previous committed contract and refuses a hand-written version that understates it. |
| `theatre_build` (`Theatre.uplugin` `Version` + `THEATRE_BUILD_MIN/MAX`) | "May this theatre_py run inside this Theatre build at all?" | release | unchanged rule (`theatre_compat.py:7-11`). The contract only **copies** the range. |

Pushback 4 — **accepted**: these stay separate. A surface MAJOR that removes something an older still-supported build calls is
caught by the `cpp_calls` check (4.1 point 4), which forces `THEATRE_BUILD_MIN` up in the same theatre_py release.

### 5.2 Scene format

Not a contract version. C++ already resolves it at runtime from theatre_py's answer (`TheatreSceneFormat.h:29-42`,
`ResolveActiveVersion`) and the two values legitimately differ today (C++ 3 gated, Python 2: `scene_format.py:42`). The contract
records `python_writes`; CI check C8 asserts `python_writes <= TheatreSceneFormat::CurrentVersion` and that the stamp key equals
`TheatreSceneFormat.cpp:117`'s literal.

### 5.3 Agent-host handshake

New handler `querylib.get_theatre_contract(detail: str = "summary")`, scope `read`, computed from the **live** index (not the
committed file — a theatre_py patch may be newer than the build): `{contract_schema, surface: {version, hash}, theatre_build,
committed_surface_hash, tools: {name: {scope, params_hash}}}`. No C++ change: it goes through `/exec` like any read.

The host ships a `requires` block per agent: `{"contract_schema": 1, "surface": ">=1.4,<2", "tools": {"get_route_take": "read",
"propose_ops": "proposal", ...}, "optional": ["do_raycast", ...]}`.

| Outcome | Host action |
|---|---|
| `get_theatre_contract` unknown (older theatre_py) | **warn** once, continue with today's behaviour (binder still fail-closed on `x-mutation-scope`). |
| `contract_schema` unknown | **refuse** to start that agent. |
| surface MAJOR outside range | **refuse** that agent; others start. |
| a required tool missing, or its scope differs | **refuse** that agent (same as `binder.py:182-195` today). |
| an optional tool missing / mis-scoped | **degrade**: skip it, log why (today's `skipped`). |
| MINOR / PATCH newer than the host knows | proceed. |

The legacy stack (`mvl_agents`) never calls the handshake; nothing in Theatre requires it to. It keeps working as long as its
tools are scoped and allowed (section 9) — that ordering is migration step M2 before M5.

---

## 6. Aliases

**Record** (in the handler's module, mirrored into the contract): `{"name": <old lib.name>, "introduced_build": <first Theatre build
whose C++ uses the new name>, "last_caller_build": <last Theatre build whose C++ still sends the old name>}`.

**"One release" measured by build number, not by calendar or surface version.** The reason an alias must exist is that a shipped
Theatre build *N* has the old string compiled into it and theatre_py is patched independently. So the alias lives exactly as long
as theatre_py supports a build that calls the old name: **remove when `THEATRE_BUILD_MIN > last_caller_build`**. Generator rules:
an alias whose `last_caller_build < THEATRE_BUILD_MIN` is an error ("delete this alias"); deleting one while `THEATRE_BUILD_MIN <=
last_caller_build` is an error. With today's cadence (MIN trails MAX by one), that is one release.

**Resolution:** dispatcher `_NAMESPACED[old] = new dotted`; `_canonical_cmd` maps old → new before any check; one
`[theatre_dispatch] DEPRECATED name animlib.set_route_mark -> routelib.set_route_mark` log line per name per session. Bare names are
untouched by a lib move. A **stem** rename (bare name changes) is out of scope for doc 121 decision 7 and is a surface MAJOR;
see Q4.

**Tool spec:** expose **only canonical** entries. MCP names are bare and `x-lib` is read per call (`tools_generated.py:135`), so a
lib move is invisible to models, skills (29 bare names in the previz `SKILL.md`s per `tools_generated.py:18-21`) and permission
matchers. Exposing both would double the tool list and let a model learn the old name. The legacy host's direct backend
(`execute_ops.py:32-40`) sends lib-qualified names and is exactly what the alias period protects.

---

## 7. Rules: what becomes data, what stays duplicated logic

Pushback 3 — **partly rejected**: most mirrors are logic, not tables. Moving logic into JSON means re-implementing baker
predicates as data interpreters on the C++ side, which doc 121 forbids ("no rewrite of baker/solver logic"). Data goes in the
contract; logic gets **shared golden vectors**: inputs + expected outputs generated once from the Python implementation, committed
under `Content/Contract/golden/`, run by a pytest and by a C++ automation test against the same file.

| # | Mirror | Python side | C++ side | Disposition |
|---|---|---|---|---|
| R1 | Standing in-place beat kinds | `animlib/_route_bakeable.py:166` | `TheatreRouteTiming.cpp:1116-1119` | **data**, C++ checked |
| R2 | Fingerprint CODE key set | key emitters `_route_kinematic.py:66-101`, `_route_bank.py:38`, `_route_clearance.py:36`, `_route_follows.py:50`, `_route_camfollow.py:34` | `TheatreShotSimCommon.cpp:489-497` | **data** (section 8) |
| R3 | Already-down lead seconds | `animlib/_route_take.py:212` | `TheatreRouteTiming.h:504` | **data** |
| R4 | Offset op name + manifest override marker | `primlib/_xform_offset.py:35`, `stagelib/_manifest_utils` | `TheatreTakeOffsetWriteBack.cpp:53-60` | **data** |
| R5 | Scene-format stamp key / version | `utils/scene_format.py:36,42` | `TheatreSceneFormat.cpp:117`, `TheatreSceneFormat.h:27-30` | **data** + C8 inequality |
| R6 | Refusal prefix | `theatre_dispatch.py:333` | `TheatreAgentBridge.cpp:99-104` | **data** |
| R7 | `__type__` wire tags | `theatre_dispatch.py:137-142`, `gen_theatre_api.py:151-216` | `TheatreStatics.h:84-121` | **data** (`wire_types`) |
| R8 | Validity / refusal code strings (e.g. `FALL_ALREADY_DOWN_NOT_START`, in-stride codes) | `_route_take`, `_route_posture` | `TheatreRouteTiming.h:506`, `TheatreRouteInStride.h:43` | **data**: a code registry (name → owning side), C++ checked |
| R9 | Scene camera path rule (three copies) | `utils/scene_camera.py:24-26`; `mcp_server/scene_camera_guard.py` | `Public/TheatreSceneCamera.h:21` | **data** (regex) + golden paths |
| R10 | Proposal op allowlist / manual-edit allowlist | `_blocking_proposal.py:57-115`; `apply_manual_route_edit.py:10` | `TheatreRouteEdit.h:638-648` submits into them | **data** (`allowlists`); C++ typed step builders |
| R11 | "Is it a write" | scope; `write_guard.py:47-63`; `scene_camera.py:29-30` | — | **data** (scope replaces the lists) |
| R12 | Director-only names on the host | `THEATRE_AGENT_REFUSED` (21 modules) | binder `AGENT_REFUSED` (`binder.py:42-55`) | **data** (`agent_refused`) |
| R13 | Bakeable kinds vs C++ refusals | `_route_bakeable.py:6-12,37-180` | `StartRouteBake`, `TheatreRouteTiming::BuildPlaySteps` | **logic → golden**: per kind, a minimal take; expected bake verdict |
| R14 | Standing-take rule | `querylib/_route_solve_preview.py:202` | `TheatreRouteTiming.h:489-500` | **logic → golden** |
| R15 | Standing pair / after get-up shapes | `is_standing_pair_take` | `TheatreRouteTiming.h:472-474`; `TheatreGenAnimBaker.cpp:2883,4387` | **logic → golden** |
| R16 | Pair catalogue parse | `animlib/_pair_catalogue.py` | `TheatreFightPairs.h:12` (tests `TheatreFightPairsTest.cpp:114,153` already "MirrorsPython") | **logic → golden**; convert the existing hand fixtures to the shared file |
| R17 | Default take choice | `querylib/list_blocking_cast.py:150` | `TheatreRouteEdit.h:473` | **logic → golden** |
| R18 | Upper-body timing + validity | `_route_upper` | `TheatreUpperBody.cpp:286` | **logic → golden** |
| R19 | Sit "not last" sentence (verbatim) | `_route_sit` | `TheatreRouteTiming.cpp:949` | **data** (sentence string) |
| R20 | Perform `loop` refusal note | `_route_bakeable.py:114-115` | `TheatreRouteTiming.cpp:282` | covered by R13 golden |
| R21 | Content digest / sync lock | `utils/content_digest.py:3`, `utils/sync_lock.py:4` | showsync (Python, not C++) | **out of scope** of this contract; already has a golden vector (CLAUDE.md, doc 113) |

**C++ side in phase 1 is CHECKED, not OWNED**: the hand-written C++ constants/functions stay; a generated header exposes the
contract values; an automation test (`Theatre.Contract.Rules`) asserts equality (R1: `IsStandingBeatKind(k)` for every kind in the
direction registry equals membership in the generated set; R3/R4/R6: string/number equality). A Python edit regenerates the header
and the C++ test goes red. Switching a C++ constant to *use* the generated value is a later, per-rule two-way door.

Golden generation needs the Python implementation, so goldens are produced by the generator run (pure functions only, no pxr);
R13 needs a bake verdict and can only use `TheatreRouteTiming::BuildPlaySteps` / the refusal path without a world — if a kind's
verdict needs a world, that kind's golden is marked `world_required` and stays a manual check (stated, not hidden).

---

## 8. Fingerprints (pushback 2)

`bake:solverFingerprint` hashes **version strings** and is compared by **key class**. These are different risks:

- **Version strings (hashed): contract-OBSERVED, never generated into C++.** Python-owned ones are recorded in
  `fingerprint.python_versions` for diagnostics and the handshake; C++-owned ones stay in `TheatreShotSimCommon.h` /
  `TheatreRouteSit.h` and are not even copied. Nothing the generator writes can reach a hashed string, so byte-identity of every
  recorded fingerprint holds **by construction**. Making the contract the source would require the generated C++ literal to be
  byte-identical (dates and comments included) for 10 strings, buy nothing a broken mirror needs, and put a cross-repo regen in
  the path of every hand-bump. Rejected.
- **Code-key set (not hashed, only classifies a difference): contract data, C++ checked.** A Python key added without the C++
  array silently reads "SOLVER CHANGED" instead of "BAKE CODE CHANGED" (`TheatreShotSimCommon.cpp:509-558`). The new literal
  `utils/contract_rules.FINGERPRINT_CODE_KEYS` (all 20) is the declared set; `Theatre.Contract.Rules` asserts the C++ `CodeKeys[]`
  equals it; a pytest asserts every key the Python fingerprint builders emit for the R13 fixtures is in it.
- **Proof that nothing moved** (run once per migration slice that touches a bake caller, by the lead):
  1. GenAnim gate unchanged: per-step root CSV md5 **`5bc2920f`** (CLAUDE.md "Test conventions").
  2. **Out-of-date census**: before and after, list every take's fingerprint verdict on the test shots
     (`querylib.list_route_takes`, `querylib.list_gen_anim_takes`). Identical lists = no recorded take flipped to
     BAKE CODE CHANGED. This uses the existing compare (`CompareSolverFingerprints`) and needs no new capture mode.
  3. Existing C++ test that already pins fingerprint parsing (`TheatreRouteKinematicTest.cpp:95-119`) stays green.

---

## 9. Scope enforcement in `theatre_dispatch_agent` (pushback 7)

- **Who is the caller?** There is no identity on `/exec`: one shared bearer token (`TheatreAgentBridge.cpp:318-345`), body forwarded
  verbatim (`:604`). So the dispatcher cannot know *which* agent is calling; claiming per-agent authorisation would be false.
- **v1 rule (no C++ change):**
  1. canonicalise (aliases), then
  2. `agent_refused` → refuse (unchanged),
  3. **scope missing → refuse** (`THEATRE_REFUSED: <cmd> declares no mutation scope`),
  4. allowed scopes = the payload's optional `"scopes": [...]` **intersected with** the default
     `{read, session, proposal, write-stage, write-asset}`; scope not allowed → refuse,
  5. scene-camera checks (unchanged), then dispatch.
- The `"scopes"` field is **self-declared narrowing**: choreoGRAPH sends `["read","proposal"]`, so a binder bug can no longer reach a
  `write-stage` atomic. It does **not** stop a hostile client that omits it. The binder filter stays (defence in depth, doc 121
  decision 5). Through MCP the field must be set by the MCP server; one shared server instance (`:8090`) serves both Dunia and
  choreoGRAPH, so per-agent narrowing over MCP needs either a server per agent or a per-session setting — Q2.
- Ordering constraint: step 3 breaks the shipped legacy stack (it calls unscoped `add_camera`, `define_prim`, `set_prim_transform`,
  `execute_ops.py:32-40`) unless **every handler is scoped first**. Migration M2 before M5.
- Theatre's own C++ and the bake keep calling `theatre_dispatch` and are never scope-checked (`theatre_dispatch.py:376-379`).

---

## 10. CI checks (Jenkins verify job; each names what goes red)

| # | Check | Red when |
|---|---|---|
| C1 | Regenerate at `surface.theatre_py_rev`; `git diff --exit-code` on every generated file | any generated file is stale or hand-edited (**never mtime**) |
| C2 | Generator strictness | a handler lacks `THEATRE_MUTATION_SCOPE` or `THEATRE_SAVES`; unparseable signature; `*args/**kwargs`; ambiguous C++-bound param without `THEATRE_WIRE`; bare-name collision not resolved |
| C3 | Surface semver | the committed `surface.version` understates the computed bump |
| C4 | `cpp_calls` (theatre_py CI, every supported build) | a name a supported build calls is missing, un-aliased, or its required params changed — **the "removed handler" acceptance test** |
| C5 | Alias lifetime | alias past `THEATRE_BUILD_MIN`, or removed too early |
| C6 | Raw-string lint over `Source/` | a `"lib.cmd"` literal or a bare-name `TheatreExecutePythonCmd` call outside `Generated/` |
| C7 | `Theatre.Contract.Rules` automation test + pytest over `golden/` | a C++ constant or a Python/C++ rule diverges — **the "broken mirror" acceptance test** |
| C8 | Scene format | `python_writes > CurrentVersion`, or stamp key differs |
| C9 | `saves` honesty (static) | a module declaring `none`/`layer` directly calls `.Save(`, `.Export(`, `save_layer(`, or a handler on the known saving-composer list (`build_prim_hierarchy_over`) |
| C10 | Durable-name grep | a `lib.cmd`-shaped string appears in committed USD/JSON fixtures or test data (keeps section 1.2's "not persisted" true) |
| C11 | Sim output (existing) | GenAnim gate md5 ≠ `5bc2920f` — **the "changed sim output" acceptance test**; run by the lead per doc 121, not by this ADR |

---

## 11. Migration steps (plan only; nothing here is done)

- **M1** Write `gen_contract.py` (AST). Parity proof: its derived `theatre_tools.json` equals the import-based generator's output
  for all 272/273 tools, byte for byte except the additive keys. Fix the `.pyi` comment.
- **M2** Scope and `saves` for all 294 handlers. Start from what is already encoded: `write_guard._UNSCOPED_READS` (13) → `read`,
  `_VIEWING` (5) → `session`, `querylib.*` → `read`, the rest by reading each body (`saves` cannot be inferred: `add_light.py:23`
  vs `:73`). One reviewable table in the PR. **Lead review required** (Q1, Q3).
- **M3** Commit the contract + derived files in the plugin; delete runtime regeneration (`theatre_dispatch.py:283-290`); add C1–C3, C9, C10.
- **M4** Generated header + wrappers; migrate call sites in slices by module (GenAnim/Route bake callers last, each followed by the
  section 8 proofs). Add C6 in warn mode, then fail mode when the count reaches 0; then make the raw entry points private.
- **M5** Scope enforcement in `theatre_dispatch_agent` (section 9); binder reads `agent_refused` from the contract; host sends `scopes`.
- **M6** `querylib.get_theatre_contract` + host `requires` blocks (mihira first; legacy untouched).
- **M7** Rules: `contract_rules.py`, golden files, `Theatre.Contract.Rules`; C7.
- **M8** (doc 121 decision 7) lib moves with alias records; C4/C5 live from the first move.

---

## 12. Consequences

- **Good:** one file says what every handler does; C++ cannot call a name that does not exist; the spec cannot silently go stale
  (it is stale *today*, section 1.2); agent scope stops depending only on a client filter; lib moves are cheap and visible.
- **Cost:** two PRs per handler change (theatre_py + plugin regen). ~200 C++ call-site edits. Every handler module gains two
  constants. Jenkins needs a theatre_py checkout at a pinned rev for C1/C4.
- **Behaviour change:** wrappers surface Python exceptions that `TheatreExecutePythonCmd` hid (`TheatreStatics.h:296-301`). Some
  call sites will start logging errors that were always happening. Expect it; don't "fix" it by swallowing again.
- **Risk:** AST generation rejects handlers that are not plain `def`s — a small one-time rewrite. `session` is a new enum value
  every consumer must accept (the binder ignores it: it only binds `read` lists and `proposal` `propose_*`, `binder.py:144-153`).
- **Not solved:** per-agent authorisation on `/exec` (Q2); Python → C++ calls (`utils/ue_bridge.py` → `UTheatreCameraTakeLibrary`)
  are a second, reverse contract not covered here (Q6).

## 13. Alternatives rejected

1. **Generate at build time** (UBT pre-build step runs Python). Couples every build to a theatre_py checkout + interpreter on the
   lead's machine and the Jenkins box; a build that cannot reach theatre_py fails for a reason unrelated to the change. Rejected
   for commit-and-diff.
2. **Keep import-based generation.** Needs pxr/UE to run, executes module bodies, and degrades to `x-error` rows. Rejected.
3. **Contract owns the hashed version strings.** Risks every recorded take reading BAKE CODE CHANGED for no benefit (section 8).
4. **Everything in the contract as data, including bake rules.** Requires a rules interpreter in the baker = a baker rewrite.
5. **Expose old + new names in the tool spec during the alias period.** Doubles the list; teaches models the old name; MCP names
   are bare so it buys nothing for a lib move.
6. **mtime-based staleness, fixed better.** It already failed once after being "fixed" (`gen_theatre_api.py:440-456`) and the file is
   stale again. Rejected on evidence.
7. **Per-agent tokens on `/exec` now.** Real authorisation, but a C++ bridge + launcher provisioning change; an auth model is its own
   one-way door. Deferred to Q2, not smuggled in here.

## 14. Pushback ledger (orchestrator's seven points)

| # | Verdict | Where |
|---|---|---|
| 1 Cross-repo build coupling | Accepted: committed in plugin, regen-and-diff in CI, no runtime/mtime regen | 3, C1 |
| 2 Fingerprint strings | Accepted with a split: hashed strings contract-observed (C++ stays source); code-key set contract data, C++ checked; census proof | 8 |
| 3 Rules scope creep | Partly rejected: 12 mirrors are data, 7 are logic → golden vectors, 1 out of scope, 1 folded | 7 |
| 4 Versioning | Accepted: three separate numbers; computed semver; handshake table; legacy unaffected | 5 |
| 5 Aliases | Accepted: lifetime keyed to `THEATRE_BUILD_MIN`; canonical-only tool spec; inner allowlists canonicalise too | 6 |
| 6 Typed wrappers | Accepted: `add_light` example; wire type must be declared, never inferred; compile error + lint + `cpp_calls` | 4.1 |
| 7 Scope enforcement | Accepted with a stated limit: no caller identity exists, so v1 = unscoped refused + self-declared narrowing | 9 |

---

## 15. Open questions for the lead

- **Q1. A fifth scope, `session`?** Five handlers (enter/leave shot, shot design, edit target, refresh) change only what is
  loaded/targeted in memory. Calling them `read` lets the write guard skip them (needed so a newer scene stays viewable) but is
  untrue; calling them `write-stage` makes a newer-format scene unviewable (`write_guard.py:58-63`). Proposed: add `session`.
  Changing the scope list later is a one-way door for every reader.
- **Q2. Per-agent permissions on `/exec`.** Today every agent has the same rights. Is self-declared narrowing enough for now, or
  do you want separate tokens per agent (a bridge + launcher change)? Related: should choreoGRAPH and Dunia keep sharing one MCP
  server?
- **Q3. Who signs off the 90 new scopes and 294 `saves` values?** They decide what agents can reach and what the write guard
  protects. Proposed: one table in the M2 PR, you review it once.
- **Q4. Renaming a function (not just moving it to a new lib).** Should that ever be allowed during the migration? If yes, the old
  bare name must also stay as an agent tool for a release, which this ADR currently avoids.
- **Q5. Does Jenkins run Theatre's C++ automation tests on every plugin PR?** The "broken mirror goes red" acceptance needs it
  (C7). If not, the C++ half only goes red on your local test runs.
- **Q6. Python calling into C++** (`utils/ue_bridge.py` → `UTheatreCameraTakeLibrary::AdoptCameraTake`) is the same problem in
  reverse. In this contract's scope, or a later one?
- **Q7. Error reporting change.** Wrappers will report Python errors that today are silently turned into an empty result. OK to
  ship that as part of the call-site migration, knowing some panels will start showing errors that were always there?
