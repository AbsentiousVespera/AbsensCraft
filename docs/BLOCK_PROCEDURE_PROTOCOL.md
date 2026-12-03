# AbsensCraft native procedure workspace

The procedure editor is a native C++ / Dear ImGui interface. It does not embed Blockly or run a block VM. `.acproc` files are UTF-8 JSON and are the interchange point between the editor and C++ agents.

## File format v3

```json
{
  "format": "absenscraft-procedure",
  "version": 3,
  "view": { "panX": 0, "panY": 0, "zoom": 1 },
  "blocks": [
    { "id": "block-1", "type": "logic.if", "label": "If a condition is true", "fields": {}, "inputs": { "COND": "block-4", "DO": "block-2" }, "next": null, "x": 32, "y": 32 },
    { "id": "block-2", "type": "variable.set", "label": "set Count to 0", "fields": { "variable": "Count", "value": 0 }, "inputs": {}, "next": "block-3", "x": 252, "y": 32 },
    { "id": "block-3", "type": "action.print", "label": "Print text", "fields": { "text": "Game Over" }, "inputs": {}, "next": null, "x": 472, "y": 32 },
    { "id": "block-4", "type": "math.compare", "label": "Compare two values", "fields": { "operator": ">" }, "inputs": { "A": "block-5", "B": "block-6" }, "next": null, "x": 252, "y": 240 },
    { "id": "block-5", "type": "variable.get", "label": "Variable value", "fields": { "variable": "Count" }, "inputs": {}, "next": null, "x": 472, "y": 240 },
    { "id": "block-6", "type": "math.number", "label": "Number", "fields": { "number": 256 }, "inputs": {}, "next": null, "x": 692, "y": 240 }
  ]
}
```

Each block is a graph node. `next` links statement stacks; `inputs` links value or nested statement sockets by their named input; `x` and `y` store workspace coordinates. `view` stores pan and zoom. IDs are stable within a saved workspace. `type` identifies a block's semantic operation; `label` is the displayed text; `fields` contains editable values. Version 1 ordered lists and version 2 graphs are still accepted when loaded, with default view settings. Unknown block types are retained as graph nodes. A file is limited to 8 MiB and 10,000 blocks.

## C++ agent access

Run `AbsensCraft.exe --agent` and send one JSON request per stdin line. It returns one JSON response per line. Workspace operations work independently from voxel-model operations:

| Operation | Fields | Behavior |
|---|---|---|
| `GetWorkspace` | — | Read the current in-memory procedure JSON. |
| `LoadWorkspace` | `path` | Replace it from an `.acproc` / JSON file. |
| `SaveWorkspace` | `path` | Write it to an `.acproc` / JSON file. |
| `AddBlock` | `type`, `label`, optional `index` | Insert a visible procedure node at an array index. |
| `ConnectNext` | `sourceId`, `targetId` | Connect a statement block to the following statement. |
| `ConnectInput` | `sourceId`, `input`, `targetId` | Connect a value or statement block into a named socket, such as `DO`. |
| `RemoveBlock` | `blockId` | Remove a node by stable ID. |
| `SetBlockField` | `blockId`, `field`, `value` | Set a JSON field value. |

Example:

```jsonl
{"id":1,"op":"GetWorkspace"}
{"id":2,"op":"AddBlock","type":"action.set_weather","label":"Set the world weather"}
{"id":3,"op":"ConnectInput","sourceId":"block-1","input":"DO","targetId":"block-4"}
{"id":4,"op":"SaveWorkspace","path":"example.acproc"}
```

Each success response returns the current workspace graph under `result`, allowing the caller to keep JSON as its only interface. The standalone agent process currently has its own in-memory workspace; use the same `.acproc` path to exchange a saved graph with the graphical editor. Live in-process agent control and Java generation/build integration are subsequent work.

## Current native block catalog

Events: player joins, server starts, and a named action. Variables: set and read values. Player: send message, give item, move, save a place, go to a saved place, set a sanity rule, and lose sanity. World: set time, set weather, set one block, and fill a box. Control: wait, repeat, and run a named action. Logic and Values: typed comparison, boolean and number blocks. Find blocks by category or search their label/type from the canvas right-click menu or with Ctrl+Space. Drag blocks to connect statement and value sockets; middle/right-drag pans and the wheel zooms. Ctrl+C/X/V/D copies, cuts, pastes and duplicates the selected block assembly; Delete removes a block while keeping its input children on the canvas.
