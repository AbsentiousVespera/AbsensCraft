# AbsensCraft voxel agent protocol

`AbsensCraft.exe --agent` runs the same C++ voxel-model core without opening a window. It reads UTF-8 JSON requests, one per stdin line, and writes exactly one UTF-8 JSON response per request to stdout. Keep the process open to reuse the current in-memory model; EOF exits cleanly. Run the executable with redirected standard input and output. Diagnostic messages belong in the response `error` object, not stdout text outside JSON.

## Coordinate convention

- `position`, `min`, and `max` are integer **local grid coordinates**, with X changing fastest in serialized voxel storage.
- Grid coordinates are zero-based and valid in `[0,width) × [0,height) × [0,depth)`.
- `origin` is an integer world-space offset. A voxel's world position is `origin + position`.
- Model bounds are inclusive and cover occupied voxels only. `empty: true` is returned for an empty model.
- Material ID `0` means empty; voxel materials use existing nonzero palette IDs from 1 to 65535.

## Request and response shapes

Every request is a JSON object with an optional caller-chosen `id` and a required operation name in `op`:

```json
{"id":"req-1","op":"CreateModel","modelId":"robot","name":"Robot","width":32,"height":32,"depth":32,"origin":[-16,0,-16]}
```

Successful responses are `{"id":<echoed id or null>,"ok":true,"result":...}`. Failures are `{"id":...,"ok":false,"error":{"code":"...","message":"..."}}`. Object keys are serialized in stable order. A malformed JSON line returns `InvalidJson`; processing continues with the next line.

## Operations

| Operation | Required fields | Result |
|---|---|---|
| `CreateModel` | `width`, `height`, `depth`; optional `modelId`, `name`, `origin` | Replaces the current session model with an empty model. Defaults: 32³, `voxel-model-1`, `Untitled Voxel Model`, origin `[0,0,0]`. Palette starts with material 1, Stone. |
| `GetModelInfo` | none | ID, name, dimensions, origin, voxel/cell counts, occupied bounds, and full palette. |
| `GetVoxel` | `position:[x,y,z]` | Position, material ID, and occupancy. Out-of-grid coordinates are errors. |
| `SetVoxel` | `position`, `material` | Place or replace one voxel using an existing material ID. |
| `RemoveVoxel` | `position` | Clear one cell. Removing an already empty in-bounds cell succeeds as a no-op. |
| `SetVoxelMaterial` | `position`, `material` | Paint an occupied voxel. Empty cells return `EmptyVoxel`. |
| `AddMaterial` | `material` ID, `name`; optional `rgba` | Add a palette entry. `rgba` is a 32-bit `RRGGBBAA` integer; default is `0x62bfa0ff`. |
| `BatchEdit` | `edits:[{"position":[x,y,z],"material":N},...]` | Apply edits as one undoable transaction. Material 0 removes. The entire batch is rejected without mutation if any coordinate or material is invalid. Result includes `affected`, the number of cells whose final values changed. |
| `ResizeGrid` | `width`, `height`, `depth` | Resize while preserving overlapping local coordinates; cells outside a smaller grid are discarded. One undoable operation. Each axis is 1–2048; total cells capped at 32 million. |
| `SetOrigin` | `origin:[x,y,z]` | Update world offset as one undoable operation. |
| `GetModelBounds` | none | Inclusive occupied local bounds and corresponding world bounds. |
| `QueryVoxels` | optional inclusive `min`, `max`, `limit` | Deterministic Z/Y/X traversal returning `voxels:[{"position":[x,y,z],"material":N}]`, `returned`, and `truncated`. Defaults to the whole grid and limit 10,000; limit maximum is 1,000,000. |
| `Undo` / `Redo` | none | Apply the previous/next voxel batch, resize, or origin change and return model info. |
| `ValidateModel` | none | `valid`, `code`, and `message`. |
| `SaveModel` | `path` | Write the versioned `.acvox` JSON model. |
| `LoadModel` | `path` | Validate and replace the session model only after a successful load. |
| `ExportModel` | `path` | Export exposed voxel faces as a Wavefront `.obj` mesh at the model's world origin. |

## Limits and errors

Grid axes may not exceed 2048; total dense storage may not exceed 32,000,000 cells (two bytes per cell). Batches are limited to 1,000,000 edits, queries to 1,000,000 returned voxels, and model files to 512 MiB. Common error codes include `NoModel`, `InvalidRequest`, `InvalidDimensions`, `OutOfBounds`, `UnknownMaterial`, `EmptyVoxel`, `BatchTooLarge`, `NothingToUndo`, `NothingToRedo`, `UnknownOperation`, and `CommandFailed`. Error responses include a human-readable message. Operations are deterministic and a rejected batch does not partially modify the model.

## Example session

```jsonl
{"id":1,"op":"CreateModel","modelId":"demo","name":"Demo","width":8,"height":8,"depth":8}
{"id":2,"op":"BatchEdit","edits":[{"position":[1,1,1],"material":1},{"position":[2,1,1],"material":1}]}
{"id":3,"op":"QueryVoxels","limit":100}
{"id":4,"op":"ValidateModel"}
{"id":5,"op":"SaveModel","path":"demo.acvox"}
```

The interactive viewport uses the same model operations: right-drag orbits, middle-drag pans, wheel zooms, click selects, Ctrl+click places next to the selected surface, and Shift+click removes.
