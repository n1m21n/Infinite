# Infinite API

Contract 1.1, 215 commands. Written by `tools/api/contract.py --write`; the same text comes from `infinite api.help name=<command>`.

[analysis](#analysis) · [animation](#animation) · [audio](#audio) · [curves](#curves) · [field](#field) · [files](#files) · [help](#help) · [instruments](#instruments) · [live](#live) · [materials](#materials) · [mesh](#mesh) · [mixer](#mixer) · [modulation](#modulation) · [nodes](#nodes) · [patch](#patch) · [performance](#performance) · [render](#render) · [scene](#scene) · [scene3d](#scene3d) · [simulation](#simulation) · [timeline](#timeline) · [tree](#tree) · [view2d](#view2d) · [window](#window)

## analysis

### check.add

Save a check with the patch, so verify can run it from now on (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `name` | text | needed |
| `method` | text | needed; a command that measures |
| `params` | object | what to give it |
| `path` | text | where in its answer, like /speed/max |
| `is` | is / not / under / over / near / has / empty | default is |
| `value` | any |  |
| `within` | number 0 to 1e+09 | default 0; for near: how far off is fine |

Answers: pass, checks, saved

```json
{"is": "near", "method": "measure.timing", "name": "flash lands on the kick", "params": {"picture": "out", "sound": "kick"}, "path": "/late_ms", "value": 0, "within": 20}
```

### check.list

The checks saved with this patch

Answers: checks

```json
{}
```

### check.remove

Forget a saved check (changes the patch)

| argument | type | |
|---|---|---|
| `name` | text | needed |

Answers: left

```json
{"name": "nothing floats"}
```

### measure.audio

Listen to any node without playing it: level, pitch, tone balance, width, level over time (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `seconds` | number 0.2 to 30 | default 1 |

Answers: peak_db, rms_db, pitch_hz, balance, brightness_hz

```json
{"node": "o", "seconds": 1}
```

### measure.change

How a picture changes while the patch plays: movement, flicker, cuts, freezes, brightness over time (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `seconds` | number 0.1 to 120 | default 4 |
| `from` | number 0 to 36000 | default 0 |

Answers: still, change_a_frame, flicker, cuts_at, longest_freeze, brightness_over_time

```json
{"node": "out", "seconds": 2}
```

### measure.motion

How a 3D shape moves: path, speed, shake, sudden jumps, and how much it slides on the ground (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `seconds` | number 0.1 to 120 | default 4 |
| `from` | number 0 to 36000 | default 0 |
| `ground` | number | height of the ground; the lowest point unless said |
| `near` | number 0 to 1000 | closer than this counts as touching |
| `path` | int 0 to 200 | default 12; points of the path to give |

Answers: path, travelled, speed, shake, jumps_at, ground: touching, slide_speed

```json
{"node": "walker", "seconds": 4}
```

### measure.picture

Look at any node as numbers: colour, brightness, contrast, where the content sits, or a small grid of colours (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `grid` | int 0 to 32 | default 0; also give the picture as this many squares a side |

Answers: color, brightness, contrast, content, grid

```json
{"grid": 8, "node": "out"}
```

### measure.standing

Does every object in a 3D scene stand on something: which float, which are sunk in, and by how much (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `near` | number 0 to 1000 | a gap smaller than this is touching |

Answers: floating, sunk, objects: how, gap_below, over

```json
{"node": "r"}
```

### measure.timing

Do the flashes in a picture land on the hits in a sound: how many milliseconds late, hit by hit (cooks the patch)

| argument | type | |
|---|---|---|
| `picture` | node | needed |
| `sound` | node | needed |
| `seconds` | number 0.5 to 60 | default 4 |
| `within` | number 0.01 to 2 | default 0.2; seconds apart that still count as a pair |

Answers: late_ms, worst_ms, matched, sound_without_picture, picture_without_sound, pairs

```json
{"picture": "out", "seconds": 4, "sound": "kick"}
```

### proof.check

Re-run a receipt from the two patches inside it and say whether it holds here. Give before, after and contract as you know them, or a receipt about other work passes (renders)

| argument | type | |
|---|---|---|
| `receipt` | any | needed; the receipt, or its file |
| `before` | text | the patch you handed over |
| `after` | text | the patch you got |
| `contract` | object | what you asked for: targets, goal, kinds, seconds |

Answers: agrees, verdict, findings, exact, differs, contract

```json
{"receipt": "/tmp/receipt.json"}
```

### proof.make

Prove an edit: the goal failed before and passes now, nothing outside the request changed in picture, sound or shape, and no output broke. Gives a receipt anyone can re-run (renders)

| argument | type | |
|---|---|---|
| `before` | text | needed; the patch before the edit: a name given to moment.keep, a patch file, or patch text |
| `after` | text | default now; the same, or now |
| `targets` | list | the nodes the request is about, or /transport, /globals, /timeline, /session; what they feed may change, the rest may not |
| `goal` | list | checks as in verify; each has to fail before and pass after. For a request like brighter or louder say "is":"more" or "less" with no value ("by" is optional): it is compared with the piece before the edit at the same moments, which also works on a piece that moves |
| `kinds` | list | which outputs may change: picture, sound, shape; what the targets already reach unless said |
| `seconds` | number 0.2 to 30 | default 2; how much of the piece to measure |
| `everywhere` | bool | default false; measure every node and not only what comes out: slower, and changed and unsteady then say with first where a difference starts |
| `save` | text | write the receipt to this new file |

Answers: verdict: done or not_done, findings, goal, changed, unsteady, edits, measured, before, after, contract

```json
{"before": "start", "goal": [{"is": "under", "method": "measure.picture", "name": "softer", "params": {"node": "out"}, "path": "/contrast", "value": 0.1}], "targets": ["blur"]}
```

### variants

Try many settings in one call: a sheet of pictures, a measurement of each, ranked; nothing is changed (renders)

| argument | type | |
|---|---|---|
| `path` | text | one address to vary, like /nodes/noise/params/scale |
| `values` | list |  |
| `options` | list | or whole edits: a list of objects with a name and calls, each call a method and its params |
| `look` | node | the picture to show |
| `at` | number 0 to 600 | default 0; seconds into the patch |
| `measure` | object | method, params, path: the number to rank by |
| `want` | any | highest, lowest or a number to be near |
| `size` | int 32 to 1024 | default 320 |
| `across` | int 0 to 64 | default 0 |

Answers: variants, best_first, png

```json
{"look": "out", "path": "/nodes/noise/params/scale", "values": [1, 3, 6, 12]}
```

### variants.pick

Put one of the last variants in the patch, and save a check that it goes on looking like that (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `n` | int 1 to 64 | needed |
| `remember` | bool | default true |
| `name` | text |  |

Answers: picked, check

```json
{"n": 2}
```

### verify

Run checks and say which pass, with what was found: the patch's own saved ones, or the ones given here (cooks the patch)

| argument | type | |
|---|---|---|
| `checks` | list | each: name, method, params, path, is, value, within |

Answers: pass, passed, of, checks: name, pass, found, wanted

```json
{"checks": [{"is": "empty", "method": "measure.standing", "name": "nothing floats", "params": {"node": "r"}, "path": "/floating"}]}
```

### why

Why a node is black, empty or silent: the node at fault, proved by putting its controls back, and the calls that fix it (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed; where you noticed it: the output, or any node |

Answers: causes, first one first: id, code, why, fix

```json
{"node": "out"}
```

### why.pixel

Where the colour at one spot of a picture comes from, node by node (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `x` | number 0 to 1 | default 0.5; 0 is left |
| `y` | number 0 to 1 | default 0.5; 0 is top |

Answers: color, first_seen_in, chain

```json
{"node": "out", "x": 0.5, "y": 0.5}
```

### why.slow

Which nodes take the time: milliseconds a frame for each, slowest first (cooks the patch)

| argument | type | |
|---|---|---|
| `frames` | int 2 to 600 | default 30 |
| `export` | bool | default false; time saved frames instead of live ones |

Answers: ms_a_frame, frames_a_second, slowest

```json
{"frames": 30}
```

### why.sound

What is sounding at a moment: how loud each node on the way to this one is (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `at` | number 0 to 120 | default 0.5; seconds from the start |

Answers: chain: node, rms_db, peak_db

```json
{"at": 0.5, "node": "out"}
```

### why.still

Why something does not move: which node on the way moves, and where the movement stops (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `seconds` | number 0.2 to 60 | default 2 |

Answers: moves, why, stops_at, chain

```json
{"node": "out"}
```

## animation

### keys.list

The keys on a control

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |

Answers: keys

```json
{"key": "offsetX", "node": "move"}
```

### keys.remove

Take one key off a control (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `at` | number | needed |

Answers: keys

```json
{"at": 4, "key": "posX", "node": "a"}
```

### keys.set

Put a key on any control: at this second it has this value (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed; the control's name |
| `at` | number | seconds |
| `value` | number |  |
| `ease` | linear / smooth / hold | default linear |
| `keys` | list | or many at once: {at, value, ease |
| `}` | any |  |

Answers: keys

```json
{"at": 4, "key": "offsetX", "node": "move", "value": 2}
```

### keys.value

What a keyed control is at a time

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `at` | number | needed |

Answers: value

```json
{"at": 2, "key": "offsetX", "node": "move"}
```

### scene.bones

A model's bones: name, parent, where each is, how it is turned (cooks the patch)

| argument | type | |
|---|---|---|
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: bones, ik

```json
{"items": ["Model"]}
```

### scene.ik

Make a hand or a foot reach for an item or a place (IK) (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `bone` | any |  |
| `target` | any | an item, followed as it moves |
| `at` | list |  |
| `pole` | any | the item a knee or elbow points to |
| `chain` | int 1 to 32 | default 2; how many bones bend |
| `weight` | number 0 to 1 | default 1 |
| `clear` | bool | default false |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: bone

```json
{"at": [0.5, 1.2, 0.3], "bone": "hand.L", "items": ["Model"]}
```

### scene.pose

Turn bones by name, many in one call (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `bones` | object | needed; name: [x, y, z] in degrees |
| `reset` | bool | default false; let go of the old pose first |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: posed

```json
{"bones": {"head": [0, 30, 0]}, "items": ["Model"]}
```

### scene.weights

Paint how much a bone pulls the skin, inside a ball (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `bone` | any |  |
| `at` | list |  |
| `radius` | number | default 0.25 |
| `weight` | number 0 to 1 | default 1 |
| `strength` | number 0 to 1 | default 1 |
| `clear` | bool | default false |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: points

```json
{"at": [0.4, 1.3, 0], "bone": "arm.L", "items": ["Armature"], "radius": 0.2, "weight": 0}
```

## audio

### audio_hash

Render the sound for a moment: hash, peak and level (renders)

| argument | type | |
|---|---|---|
| `seconds` | number 0.05 to 4 | default 0.5 |
| `notes` | list |  |

Answers: hash, peak, rms

### take.start

Play from a chosen second and record what goes to the sound device, as the Record button of an Audio Output does

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `path` | text | needed; .wav, a new file |
| `seconds` | number 0.1 to 600 | default 4 |
| `from` | number | default 0 |

Answers: path, rate; then ask take.state until done

```json
{"node": "out", "path": "take.wav", "seconds": 4}
```

### take.state

How far the take is; the call that finds it done closes the file

Answers: seconds, done, lost_samples, peak_db

```json
{}
```

## curves

### curve.get

How a control follows what drives it, as points, with its range, bend and smoothing

| argument | type | |
|---|---|---|
| `dst` | node |  |
| `node` | node |  |
| `key` | text | needed |
| `count` | int 2 to 1025 | default 9 |

Answers: points, lo, hi, bend, shape

```json
{"dst": "c", "key": "sizeX"}
```

### curve.set

Change that: range, bend, smoothing; or draw an MSEG's shape from points (changes the patch)

| argument | type | |
|---|---|---|
| `dst` | node |  |
| `node` | node |  |
| `key` | text |  |
| `lo` | number |  |
| `hi` | number |  |
| `bend` | number -1 to 1 |  |
| `smooth_ms` | number |  |
| `on` | bool |  |
| `points` | list | [x, y] pairs, for an MSEG |
| `ease` | linear / smooth | default linear |

Answers: points, lo, hi

```json
{"bend": 0.5, "dst": "c", "hi": 0.8, "key": "sizeX", "lo": 0.2}
```

## field

### code_errors

Compile errors of every code node in the patch

### field.box_edit

Build or change a kernel box by box; writes the node's kernel, or answers with the text when no node is given (changes the patch)

| argument | type | |
|---|---|---|
| `code` | text | a kernel |
| `node` | node | or a node that holds one |
| `kind` | any / notes / primitive / element / pixel / effect | default any |
| `edits` | list | needed; each {do: add\|wire\|unwire\|set\|copy\|disconnect\|remove |
| `` |  |  |
| `add` | any |  |
| `has` | any |  |
| `kind;` | any |  |
| `wire` | any |  |
| `has` | any |  |
| `from,` | any |  |
| `output,` | any |  |
| `to,` | any |  |
| `input;` | any |  |
| `set` | any |  |
| `has` | any |  |
| `box` | any |  |
| `and` | any |  |
| `value,` | any |  |
| `range,` | any |  |
| `name,` | any |  |
| `title` | any |  |
| `or` | any |  |
| `code.` | any |  |
| `"$0"` | any |  |
| `is` | any |  |
| `the` | any |  |
| `box` | any |  |
| `edit` | any |  |
| `0` | any |  |
| `made}` | any |  |

Answers: boxes, wires, code

```json
{"code": "publish = sin(t)", "edits": [{"do": "add", "kind": "knob", "name": "speed", "range": [0, 2], "value": 0.5}]}
```

### field.box_kinds

The boxes there are, with their inputs and outputs

| argument | type | |
|---|---|---|
| `find` | text |  |
| `kind` | any / notes / primitive / element / pixel / effect | default any |

Answers: kinds

```json
{"find": "sine"}
```

### field.boxes

A kernel as the Field Patcher's boxes and wires

| argument | type | |
|---|---|---|
| `code` | text | a kernel |
| `node` | node | or a node that holds one |
| `kind` | any / notes / primitive / element / pixel / effect | default any |

Answers: boxes, wires, code

```json
{"code": "param float speed = 0.5 [0, 2]\npublish = sin(t * speed)"}
```

### field.check

Compile a kernel without a patch; errors with line, column and the line's text

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |

Answers: ok, errors, pins, state

```json
{"code": "col = vec3(uv.x, uv.y, 0.5);", "kind": "pixel"}
```

### field.compare

Run two kernels at the same places and say how far apart they are (cooks the patch)

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `a` | text | needed |
| `b` | text | needed |
| `at` | list |  |
| `tolerance` | number | default 0.0001 |
| `time` | number | default 0 |
| `frames` | int 1 to 2000 | default 1 |
| `hz` | number 1 to 20000 | default 440 |
| `input` | sine / noise / impulse / silence | default sine |
| `width` | int 1 to 4096 | default 256 |
| `height` | int 1 to 4096 | default 256 |

Answers: same, largest_difference, worst_at

```json
{"a": "t * t", "b": "pow(t, 2)", "kind": "signal"}
```

### field.compiled

How a kernel is compiled: where each part runs, and the shader text

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |
| `to` | glsl / msl | default glsl |

Answers: runs_on, counts, text

```json
{"code": "col = vec3(uv.x);", "kind": "pixel"}
```

### field.controls

The controls a kernel declares, with default and range

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |

Answers: controls

```json
{"code": "param float gain = 0.5 [0, 2]\nout = in * gain", "kind": "effect"}
```

### field.cost

Measure what a kernel costs to run, on this machine (renders)

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |
| `points` | int 1 to 2e+06 | default 20000 |
| `width` | int 1 to 8192 | default 1920 |
| `height` | int 1 to 8192 | default 1080 |

Answers: instructions, memory, time

```json
{"code": "out = tanh(in * 3.0)", "kind": "effect"}
```

### field.docs

Every built-in function and name with its signature and where it works; or one of them with an example

| argument | type | |
|---|---|---|
| `name` | text |  |
| `domain` | pixel / material / element / synth / effect / notes / spectral / graph / signal |  |

Answers: functions, or signature, domains, example

```json
{"name": "fbm"}
```

### field.examples

Ready kernels: their names, or the code of one

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `name` | text |  |

Answers: examples, or code

```json
{"kind": "element"}
```

### field.hear

Play a sound kernel for a moment: level, offset, pitch crossings, whether it blows up (cooks the patch)

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |
| `seconds` | number 0.01 to 20 | default 1 |
| `hz` | number 1 to 20000 | default 440 |
| `input` | sine / noise / impulse / silence | default sine |

Answers: peak, rms, verdict

```json
{"code": "out = sin(n / sr * freq * 6.28318) * 0.5", "kind": "synth"}
```

### field.load

Put a .field file's kernel and settings into a node of the same kind (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `path` | text | needed |

Answers: name, domain, controls

```json
{"node": "waves", "path": "/tmp/waves.field"}
```

### field.pages

The Field Patcher's tabs: list them, add a scratch page, rename one, or close one

| argument | type | |
|---|---|---|
| `do` | list / add / rename / close | default list |
| `page` | int | from 1 |
| `name` | text |  |
| `code` | text |  |

Answers: pages: page, name, scratch, code

```json
{"code": "P.y += 0.1\n", "do": "add", "name": "wobble"}
```

### field.probe

Run a kernel and read its value at chosen places: seconds for signal and sound, [u,v] for a picture, [x,y,z] for a point (cooks the patch)

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |
| `at` | list | places; some are chosen if absent |
| `time` | number | default 0 |
| `frames` | int 1 to 2000 | default 1; frames to run first, for kernels with memory |
| `hz` | number 1 to 20000 | default 440; note |
| `input` | sine / noise / impulse / silence | default sine |
| `width` | int 1 to 4096 | default 256 |
| `height` | int 1 to 4096 | default 256 |
| `on` | processor / graphics | default processor; where the points of an element kernel are worked out |

Answers: values, columns

```json
{"at": [0, 0.25, 0.5], "code": "sin(t * 6.28318)", "kind": "signal"}
```

### field.save

Keep a node's kernel and its settings as a .field file, to use in other patches

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `path` | text | needed |
| `name` | text |  |
| `author` | text |  |
| `about` | text |  |

Answers: path, domain, controls

```json
{"name": "Waves", "node": "waves", "path": "/tmp/waves.field"}
```

### field.test

Check a kernel's values against what they should be (cooks the patch)

| argument | type | |
|---|---|---|
| `kind` | pixel / material / element / synth / effect / notes / spectral / graph / signal | default pixel |
| `code` | text | the kernel |
| `node` | node | or a node that holds one |
| `set` | object | control values |
| `cases` | list | needed; each has at, and is / above / below |
| `tolerance` | number | default 0.001 |
| `time` | number | default 0 |
| `frames` | int 1 to 2000 | default 1 |
| `hz` | number 1 to 20000 | default 440 |
| `input` | sine / noise / impulse / silence | default sine |
| `width` | int 1 to 4096 | default 256 |
| `height` | int 1 to 4096 | default 256 |

Answers: ok, passed, of, failures

```json
{"cases": [{"at": -1, "is": 0}, {"at": 5, "is": 1}], "code": "clamp(t, 0, 1)", "kind": "signal"}
```

## files

### import

Bring pictures, sounds, models or MIDI in as nodes (changes the patch)

| argument | type | |
|---|---|---|
| `paths` | list | needed |

### library

Sample and media folders

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

### library.search

Find a sample or a media file by name in the folders added to the library

| argument | type | |
|---|---|---|
| `text` | text | needed |
| `kind` | sample / media | default sample |
| `count` | int 1 to 500 | default 20 |

Answers: items: name, path

```json
{"kind": "sample", "text": "kick"}
```

### load_patch

Open a patch file

| argument | type | |
|---|---|---|
| `path` | text | needed |

### new_patch

Start an empty patch

### patch.media

Save with media: copy every file the patch reads next to it and save the patch pointing there

| argument | type | |
|---|---|---|
| `path` | text | needed |

Answers: report

```json
{"path": "/tmp/show.inf"}
```

### patch.share

Write a share bundle (.infshare): the patch without file paths, with a preview

| argument | type | |
|---|---|---|
| `path` | text | needed |
| `name` | text |  |

Answers: path and report

```json
{"path": "/tmp/show.infshare"}
```

### recent

Recently opened patches

### reveal

Show a file in the Finder

| argument | type | |
|---|---|---|
| `path` | text | needed |

### sample.preview

Play an audio file as the browser's preview button does; no path stops it

| argument | type | |
|---|---|---|
| `path` | text |  |

Answers: playing and seconds

```json
{}
```

### save_patch

Save the patch to a file

| argument | type | |
|---|---|---|
| `path` | text | needed |

### template

The template library: list the starter patches, or open one as an untitled copy

| argument | type | |
|---|---|---|
| `name` | text |  |

Answers: templates, or opened

```json
{}
```

## help

### api

Every area and the commands in it

| argument | type | |
|---|---|---|
| `area` | text | only this area |
| `full` | bool | default false; everything about each command |

Answers: areas: name and commands

```json
{}
```

### api.help

Everything about one command: arguments, ranges, result, a working example

| argument | type | |
|---|---|---|
| `name` | text | needed |

Answers: args, returns, example, edits, cost

```json
{"name": "field.probe"}
```

### api.recipes

Short tested lists of commands that work as written, one per kind of work

| argument | type | |
|---|---|---|
| `name` | text |  |
| `full` | bool | default false; the calls of every recipe |

Answers: recipes, or one recipe's calls for `batch`

```json
{"name": "lit-object"}
```

### api.search

Find a command from plain words

| argument | type | |
|---|---|---|
| `text` | text | needed |
| `count` | int 1 to 50 | default 8 |

Answers: commands, best first

```json
{"text": "why is my picture black"}
```

### api.where

Where a command or a node type lives in the source

| argument | type | |
|---|---|---|
| `name` | text | needed |

Answers: file or class

```json
{"name": "why"}
```

### capabilities

What this copy of Infinite and this machine can do, and the limits worth knowing first

Answers: version, graphics, limits, commands per area

```json
{}
```

## instruments

### note.play

Play a note now on a Keyboard or Piano Roll node (on:false lets it go), or hit a Drum Sequencer lane (pitch = lane)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `pitch` | int 0 to 127 | needed |
| `velocity` | int 1 to 127 |  |
| `on` | bool |  |

Answers: pitch, on

```json
{"node": "synth", "pitch": 60}
```

### plugin.control

A loaded plugin's controls; set one by name, which also puts it on the node (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `name` | text |  |
| `value` | number |  |

Answers: controls, or name, value, lo, hi

```json
{"node": "plugin"}
```

### plugin.load

The installed audio plugins, and load one into a plugin node by name (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node |  |
| `name` | text | without it, only the list |

Answers: plugins, or loading

```json
{}
```

### preset

A node's named presets, and pick one by name (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `name` | text | without it, only the list |

Answers: presets, now

```json
{"node": "synth"}
```

### studio

Sample studio: generate, slice, edit, zoom, record, export. set|generate|status|export|node|slices|tool|zoom|select|split|slice|join|clear|normalise|copy|paste|delete|duplicate|play|samplers|save|record|settings (changes the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

## live

### host.automate

Give a control a DAW automation slot, or take it away (used when Infinite runs as a plugin) (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `on` | bool | default true |

Answers: slot

```json
{"key": "freq", "node": 1}
```

### projector

Open a node's picture in its own window for a second screen or projector, make it fullscreen, or close it

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `open` | bool | default true |
| `fullscreen` | bool |  |
| `transparent` | bool |  |

Answers: open and fullscreen

```json
{"node": 1}
```

## materials

### material.preview

The material on a ball, as a picture (renders)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `size` | int 32 to 1024 | default 256 |

Answers: png, size, full_size

```json
{"node": 1}
```

## mesh

### geometry_stats

Size of a node's mesh, cloud and curve, and bad data in it (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |

Answers: vertices, triangles, bad data

### mesh.edit

Change a shape without destroying it: adds an Edit Mesh after the node, or more steps to one, and moves its wires over (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `ops` | text | needed; one step per line: sel, move, rotate, scale, extrude, inset, delete, bend, shear, tosphere, or loopcut ax ay az bx by bz count slide: new edges round the ring the edge a-b is in |
| `rule` | text | faces to select first, as in mesh.select |

Answers: index of the Edit Mesh, faces before and after, size

```json
{"node": "a", "ops": "extrude 0.3", "rule": "normal.y > 0.9"}
```

### mesh.export

Write a shape or a whole scene to a .glb file other 3D apps open (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `path` | text | needed |

Answers: path, bytes, shapes, faces

```json
{"node": "r", "path": "scene.glb"}
```

### mesh.read

What a node's shape really is: faces, points, holes, size, area, volume; or its rows of data (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `what` | summary / points / faces / curve / particles | default summary |
| `from` | int | default 0 |
| `count` | int 1 to 10000 | default 100 |

Answers: faces, points, closed, size, area, or rows

```json
{"node": "a", "what": "summary"}
```

### mesh.sculpt

One brush stroke along points on a shape, in scene units (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `path` | list | needed; points: [[x,y,z],...] |
| `brush` | draw / smooth / grab / inflate / pinch / flatten / crease | default draw |
| `radius` | number | default 0.25 |
| `strength` | number 0 to 1 | default 0.5 |
| `invert` | bool | default false |
| `mirror` | text | any of x, y, z |
| `level` | int 0 to 3 | splits a coarse shape finer first |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: points, dabs

```json
{"brush": "draw", "items": ["Sphere"], "level": 2, "path": [[0, 1, 0], [0.3, 0.9, 0]], "radius": 0.3}
```

### mesh.select

Find faces by a rule instead of by number, so it still holds when the shape changes (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `rule` | text | needed; arithmetic over normal.x/y/z, center.x/y/z, world.x/y/z, height, area, u, v, index, faces |
| `list` | int 0 to 10000 | default 0; how many face numbers to give back |

Answers: count, of, area, selection for mesh.edit

```json
{"node": "a", "rule": "normal.y > 0.9"}
```

## mixer

### mixer.move

Move a strip to another place, or an insert up and down its strip's chain (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `strip` | int | needed; from 1 |
| `to` | int | needed; the new place, from 1 |
| `insert` | int | which insert; without it the strip moves |

Answers: strip, insert

```json
{"node": "mixer", "strip": 2, "to": 1}
```

### mixer.read

A mixer as it stands: every strip's settings, sends and inserts, its level now, and the loudness of the mix

| argument | type | |
|---|---|---|
| `node` | node | needed; a Mixer |

Answers: strips, master, level, loudness while the meters run

```json
{"node": "mixer"}
```

### mixer.strip

Name, colour or reset a strip, keep it out of solo, or take its sends before the fader (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `strip` | int | needed; from 1 |
| `name` | text | empty for the automatic name |
| `colour` | int | 0xRRGGBB; 0 is automatic |
| `solo_safe` | bool |  |
| `pre_sends` | bool |  |
| `reset` | bool | default false; gain, trim, pan, mute, solo, phase |

Answers: the strip

```json
{"name": "kick", "node": "mixer", "strip": 1}
```

## modulation

### curve.edit

Edit an MSEG curve as the Curve Editor does: draw, line, erase, bend, stamp a ready shape, interpolation, handles, reverse, invert, mirror, simplify, smooth, copy, paste, move points (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `do` | tool / view / interp / handles / quantise / copy / paste / delete / draw / line / erase / bend / add / move / stamp / save / get / reverse / invert / mirror / simplify / humanize / fill / normalise / smooth | needed |
| `value` | text |  |
| `points` | any |  |
| `stroke` | list |  |
| `at` | any |  |
| `from` | any |  |
| `to` | any |  |
| `segment` | int |  |
| `amount` | number |  |
| `dx` | number |  |
| `dy` | number |  |
| `sx` | number |  |
| `sy` | number |  |
| `on` | bool |  |
| `seed` | int |  |
| `pulses` | int |  |
| `steps` | int |  |

Answers: points: [x, y, interpolation]

```json
{"do": "stamp", "node": 1, "value": "Sine"}
```

### expr

Drive a control with an expression (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `text` | text | needed |

### gesture.arm

Arm a control so the next movement is recorded, or cancel, or stop the loop (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `do` | record / cancel / stop | default record |

Answers: armed, recording

```json
{"key": "radius", "node": 1}
```

### gesture.get

The knob movement recorded on a control

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |

Answers: points as [seconds, value], speed, bend, lo, hi

```json
{"key": "offsetX", "node": "move"}
```

### gesture.remove

Take a recorded movement off a control (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |

Answers: removed

```json
{"key": "offsetX", "node": "move"}
```

### gesture.set

Record a knob movement by its points, looping, or change one that is there (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `points` | list | [seconds, value], later each time |
| `speed` | number |  |
| `bend` | number -1 to 1 |  |
| `lo` | number | with hi: the range it plays over |
| `hi` | number |  |

Answers: points, seconds, speed, bend, lo, hi

```json
{"key": "offsetX", "node": "move", "points": [[0, 0], [1, 2], [2, 0]]}
```

### matrix.show

Open the Modulation Matrix and light up one driven control

| argument | type | |
|---|---|---|
| `dst` | node | needed |
| `key` | text | needed |

Answers: open, node, param

```json
{"dst": 1, "key": "radius"}
```

### mod

Drive a control with a modulator (changes the patch)

| argument | type | |
|---|---|---|
| `src` | node | needed |
| `dst` | node | needed |
| `key` | text | needed |
| `lo` | number |  |
| `hi` | number |  |

### mod_curve

Bend how a modulator or a typed expression maps to its control (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `curve` | number -1 to 1 | default 0 |

### palette.bind

Feed one of a node's colours from a Palette swatch; leave out palette to unplug it (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `color` | any | default 0; its number or name |
| `palette` | node |  |
| `swatch` | int 0 to 7 |  |

Answers: color, name, bound, swatch, swatches

```json
{"color": 0, "node": 2, "palette": 1, "swatch": 2}
```

### unmod

Take the modulator off a control (changes the patch)

| argument | type | |
|---|---|---|
| `dst` | node | needed |
| `key` | text | needed |

## nodes

### add

Add a node, with its settings, and name it (changes the patch)

| argument | type | |
|---|---|---|
| `type` | text | needed |
| `id` | text | name for later calls |
| `params` | object |  |
| `x` | number |  |
| `y` | number |  |

Answers: index

### auto_wire_inputs

Wire a node's free inputs from its neighbours (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |

### browser.favorite

Star or unstar something in the browser: a node type, or with kind= a sample or media path, plugin id or Field preset (leave out on to flip it)

| argument | type | |
|---|---|---|
| `type` | text | needed |
| `on` | bool |  |
| `kind` | node / sample / media / plugin / field | default node |

Answers: type, favorite

```json
{"on": true, "type": "LFO"}
```

### bypass

Switch a node off or on (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `on` | bool | default true |

### chat.reference

Write a node's @name into the chat's message box

| argument | type | |
|---|---|---|
| `node` | node | needed |

Answers: referenced

```json
{"node": 1}
```

### connect

Wire an output to an input (changes the patch)

| argument | type | |
|---|---|---|
| `src` | node | needed |
| `dst` | node | needed |
| `output` | int | default 0 |
| `slot` | int | default 0 |

### describe

What a node type takes, gives and controls

| argument | type | |
|---|---|---|
| `type` | text | needed |

Answers: inputs, outputs, params

### disconnect

Pull the wire out of an input (changes the patch)

| argument | type | |
|---|---|---|
| `dst` | node | needed |
| `slot` | int | default 0 |

### get_node_position

Where a node sits on the canvas

| argument | type | |
|---|---|---|
| `node` | node | needed |

Answers: x, y

### get_params

Read a node's controls

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `full` | bool | default false; label, range, options too |

### list_node_types

Every node type by category

### list_nodes

Every node in the open patch

### node

A node's menu: rename, params or viewport on|off, window, panel, timeline or session, drum, mixer, pianoroll, preset (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `action` | text | needed |
| `args` | list |  |

### node.insert

Put a new node on the cable that goes into a slot (changes the patch)

| argument | type | |
|---|---|---|
| `dst` | node | needed |
| `slot` | int | default 0 |
| `type` | text | needed |
| `into` | int | default 0; the new node's input |
| `output` | int | default 0; its output |

Answers: node, cables

```json
{"dst": 2, "type": "gaussianblur"}
```

### node.swap

Replace a node with another type: keeps its place, the cables that fit and the settings both share (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `type` | text | needed |

Answers: node, kept_settings, cables, dropped_cables, dropped_modulations

```json
{"node": 1, "type": "boxblur"}
```

### param_ui_state

How a control is drawn: dimmed, hidden, driven

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text |  |

### remove

Delete a node (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |

### reset_param

Put a control back to its default (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |

### set

Set one control of a node (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text | needed |
| `value` | any | needed |

### set_node_position

Move a node on the canvas (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `x` | number | needed |
| `y` | number | needed |

## patch

### batch

Run many commands as one undo step; all or none (changes the patch)

| argument | type | |
|---|---|---|
| `calls` | list | needed |
| `label` | text |  |

Answers: results

### check

Errors and warnings in the open patch

### edit

Copy, paste, duplicate, group, align (changes the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `nodes` | list |  |

### explain

The patch in words and as a graph

| argument | type | |
|---|---|---|
| `all` | bool | default false |

Answers: text, graph

### get_graph

Nodes and wires of the open patch

### load_patch_text

Open .inf text (changes the patch)

| argument | type | |
|---|---|---|
| `text` | text | needed |

### patch_text

The open patch as .inf text

### propose

Try commands and report errors without keeping them

| argument | type | |
|---|---|---|
| `calls` | list | needed |
| `label` | text |  |

Answers: ok, errors

### redo

Redo the last undone step

### select

Select nodes

| argument | type | |
|---|---|---|
| `nodes` | list |  |

### selection

Which nodes are selected

### spawn

A starter patch: a playable synth, an effect chain or a 3D scene (changes the patch)

| argument | type | |
|---|---|---|
| `what` | synth / effect / 3d | needed |

Answers: index

### undo

Undo the last step

| argument | type | |
|---|---|---|
| `any` | bool | default false |

### undo.back

Put the patch back to how it was at undo.mark

| argument | type | |
|---|---|---|
| `since` | int | needed; what undo.mark gave |

Answers: ok

```json
{"since": 0}
```

### undo.join

Fold every agent step made since undo.mark into one

| argument | type | |
|---|---|---|
| `since` | int | needed; what undo.mark gave |
| `label` | text | default script |

Answers: folded

```json
{"since": 0}
```

### undo.mark

Start folding: everything from here to undo.join becomes one undo step

| argument | type | |
|---|---|---|
| `label` | text | default script |

Answers: since

```json
{"label": "rows of cubes"}
```

### validate_patch_text

Check .inf text without opening it

| argument | type | |
|---|---|---|
| `text` | text | needed |
| `strict` | bool | default false |

## performance

### perf

Performance panel controls (changes the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

## render

### export.list

How far each export is

Answers: exports with state and frames, busy

```json
{}
```

### export.start

Write the timeline to a video or sound file; it runs while the window stays open, and never writes over a file (renders)

| argument | type | |
|---|---|---|
| `path` | text | needed; .mp4, .mov or .wav |
| `from` | number | beats; else the timeline's own range |
| `to` | number |  |
| `width` | int 16 to 8192 |  |
| `height` | int 16 to 8192 |  |
| `fps` | int 1 to 240 |  |
| `sound` | bool | default true |

Answers: id, path, state, seconds

```json
{"fps": 30, "from": 0, "height": 720, "path": "take.mp4", "to": 16, "width": 1280}
```

### export.stop

Stop the export that is running

| argument | type | |
|---|---|---|
| `all` | bool | default false; the waiting ones too |

Answers: exports, busy

```json
{}
```

### look

See the picture, or one node's picture (renders)

| argument | type | |
|---|---|---|
| `node` | node |  |
| `layer` | text |  |
| `view` | text |  |
| `full` | bool | default false |

Answers: nodes, controls, picture path

### output_hash

Fingerprint of a node's picture, to tell if a change did anything (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `output` | int | default 0 |

Answers: hash

### picture.get

A node's picture as PNG in base64 (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | the patch's output unless said |
| `size` | int 16 to 4096 | default 768; longest side |
| `output` | int | default 0 |
| `opaque` | bool | default true |

Answers: png, size, full_size

```json
{"node": "out", "size": 512}
```

### picture.sound

A sound as a picture (spectrogram): time left to right, low to high notes bottom to top (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `seconds` | number 0.2 to 60 | default 4 |
| `size` | int 128 to 2048 | default 768 |

Answers: png, bottom_hz, top_hz, loudest_db

```json
{"node": "kick", "seconds": 2}
```

### picture.strip

A film strip: a node's picture at evenly spaced times, side by side in one PNG (renders)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `seconds` | number 0 to 600 | default 4 |
| `from` | number 0 to 36000 | default 0 |
| `frames` | int 2 to 64 | default 12 |
| `size` | int 32 to 1024 | default 320; longest side of one picture |
| `across` | int 0 to 64 | default 0; pictures in a row; 0 chooses |

Answers: times, across, size, png

```json
{"frames": 12, "node": "out", "seconds": 4}
```

### render_frame

Render the output to a file (renders)

| argument | type | |
|---|---|---|
| `path` | text | needed |
| `output` | int | default 0 |

Answers: path

### screenshot_node

Picture of one node on the canvas (renders)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `path` | text | needed |
| `padding` | number |  |

Answers: path

## scene

### camera

Aim the camera of a Render 3D (changes the patch)

| argument | type | |
|---|---|---|
| `render` | node |  |

### light

Set the light of a Render 3D (changes the patch)

| argument | type | |
|---|---|---|
| `render` | node |  |

### place

Put an object somewhere: on, beside or at a position (changes the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `at` | any |  |
| `rotate` | any |  |
| `scale` | any |  |

## scene3d

### scene.add

Add a shape, camera, light, empty, picture or sky, placed and named in the same call (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `what` | text | needed; camera, point light, sun light, spot light, area light, empty, image, sky, or a shape such as Cube |
| `shape` | text | default Plain |
| `Axes` | any | how an empty is drawn |
| `path` | text | the file, for image and sky |
| `name` | text |  |
| `pos` | list |  |
| `rot` | list |  |
| `scale` | list |  |
| `render` | bool | default false; image: show it in renders too |
| `scene` | node | the 3D View; the open one unless said |

Answers: added

```json
{"name": "Box", "pos": [0, 1, 0], "what": "Cube"}
```

### scene.adjust

Correct the last move, turn or scale in place of adding another (changes the patch)

| argument | type | |
|---|---|---|
| `by` | list |  |
| `degrees` | number |  |
| `factor` | number |  |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"degrees": 30}
```

### scene.aim

Point cameras and lights at an item or a place (changes the patch)

| argument | type | |
|---|---|---|
| `target` | any | an item |
| `at` | list |  |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: turned

```json
{"at": [0, 0, 0], "items": ["Camera"]}
```

### scene.apply

Put an item's place, turn or size into its shape, or move its origin (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `what` | location / rotation / scale / all / rotation_scale / geometry_to_origin / origin_to_geometry / origin_to_cursor | default all |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"items": ["Cube"], "what": "scale"}
```

### scene.arrange

Mirror, line up, scatter or reset items (changes the patch)

| argument | type | |
|---|---|---|
| `how` | mirror / align / randomize / clear_location / clear_rotation / clear_scale / copy_active | needed |
| `axis` | x / y / z | default y |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"axis": "y", "how": "align", "items": "all"}
```

### scene.copy

Copy items, for scene.paste here or in another scene

| argument | type | |
|---|---|---|
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: copied

```json
{"items": ["Cube"]}
```

### scene.cursor

Read or move the 3D cursor

| argument | type | |
|---|---|---|
| `at` | list |  |
| `to` | selected / active / origin / grid |  |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: cursor

```json
{"at": [0, 1, 0]}
```

### scene.delete

Remove items from the scene (changes the patch)

| argument | type | |
|---|---|---|
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: deleted

```json
{"items": ["Cube"]}
```

### scene.duplicate

Copy items in place; the copies are selected (changes the patch)

| argument | type | |
|---|---|---|
| `linked` | bool | default false; share the shape with the original |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"items": ["Cube"], "linked": true}
```

### scene.follow

Make items follow the last one named, keeping their place (parenting) (changes the patch)

| argument | type | |
|---|---|---|
| `on` | bool | default true |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: leader

```json
{"items": ["Wheel", "Car"]}
```

### scene.group

Make items one group, or take them out of it (changes the patch)

| argument | type | |
|---|---|---|
| `on` | bool | default true |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: group

```json
{"items": "all"}
```

### scene.items

Every item placed in a 3D View: id, name, kind, place, lock, group, who it follows

| argument | type | |
|---|---|---|
| `like` | text | only names like this, * is any text |
| `scene` | node | the 3D View; the open one unless said |

Answers: items, count, cursor

```json
{"like": "Cube*"}
```

### scene.list

Everything standing in a 3D scene: each object's place, real size and material, the lights and the camera (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed; a Render 3D, a group or one shape |

Answers: objects, lights, camera

```json
{"node": "r"}
```

### scene.look

See a 3D scene from any side, without moving the view or the camera (cooks the patch)

| argument | type | |
|---|---|---|
| `side` | corner / right / left / top / bottom / front / back | default corner |
| `eye` | list |  |
| `target` | list |  |
| `items` | any | only these |
| `shading` | wire / solid / final | default solid |
| `ortho` | bool | default false |
| `xray` | bool | default false |
| `grid` | bool | default false |
| `size` | int 16 to 4096 | default 768; width |
| `aspect` | number 0.1 to 10 | default 1.7778 |
| `scene` | node |  |

Answers: png, size

```json
{"side": "front", "size": 512}
```

### scene.measure

How two objects stand to each other: gap on each axis, overlap, nearest points (cooks the patch)

| argument | type | |
|---|---|---|
| `a` | node | needed |
| `b` | node | needed |

Answers: gap, boxes_overlap, nearest_points, a_rests_on_b_by

```json
{"a": "cup", "b": "table"}
```

### scene.mode

Put the 3D View in object, sculpt, edit or pose mode (cooks the patch)

| argument | type | |
|---|---|---|
| `mode` | object / sculpt / edit / pose | needed |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: mode

```json
{"mode": "object"}
```

### scene.move

Move items by a distance (y is up) (changes the patch)

| argument | type | |
|---|---|---|
| `by` | list | needed; x, y, z |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"by": [0, 1, 0], "items": ["Cube"]}
```

### scene.paste

Paste what scene.copy took (changes the patch)

| argument | type | |
|---|---|---|
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{}
```

### scene.pick

What is under a point of the view, or along a ray, and where on it

| argument | type | |
|---|---|---|
| `x` | number 0 to 1 | default 0.5 |
| `y` | number 0 to 1 | default 0.5; from the top |
| `from` | list |  |
| `dir` | list | a ray, in place of x and y |
| `scene` | node | the 3D View; the open one unless said |

Answers: hit, id, name, point, normal, distance

```json
{"dir": [0, -1, 0], "from": [0, 10, 0]}
```

### scene.repeat

Do the last move, turn or scale again, on these items (changes the patch)

| argument | type | |
|---|---|---|
| `back` | int 0 to 64 | default 0; which older one: 1 is the newest in the list |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"items": ["Cube"]}
```

### scene.scale

Make items bigger or smaller about the view's pivot (changes the patch)

| argument | type | |
|---|---|---|
| `by` | number | needed; 2 is twice the size |
| `axis` | x / y / z | only along this one of its own axes |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"by": 2, "items": ["Cube"]}
```

### scene.scenes

List, make, open, copy or delete 3D scenes (changes the patch)

| argument | type | |
|---|---|---|
| `do` | list / new / duplicate / copy / paste / delete / convert / open | default list; convert: into Render 3D nodes on the canvas |
| `scene` | node | the 3D View; the open one unless said |

Answers: scenes

```json
{"do": "list"}
```

### scene.select

Select items: by name, by rule, or from what is selected now

| argument | type | |
|---|---|---|
| `how` | set / add / remove / all / none / invert / random / checker / linked / more / less / parent / child / same_type / pattern / camera | default set |
| `which` | any | ids or names, for set, add and remove |
| `pattern` | text | names like this, * is any text |
| `ratio` | number 0 to 1 | default 0.5; share picked by random |
| `extend` | bool | default false; parent and child: keep the old ones too |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"how": "pattern", "pattern": "Cube*"}
```

### scene.set

Give items exact values in one call: place, turn, size, name, what sees them (changes the patch)

| argument | type | |
|---|---|---|
| `pos` | list |  |
| `rot` | list | degrees |
| `scale` | list |  |
| `name` | text |  |
| `visible` | bool |  |
| `render` | bool |  |
| `shadow` | bool |  |
| `selectable` | bool |  |
| `lock` | int 0 to 511 | bits: 0-2 place, 3-5 turn, 6-8 size |
| `color` | list |  |
| `pass` | int |  |
| `seen_by_camera` | bool |  |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"items": ["Cube"], "pos": [0, 1, 0], "rot": [0, 45, 0]}
```

### scene.shade

Shade shapes flat, smooth, or smooth with sharp edges kept (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `how` | flat / smooth / by_angle | default smooth |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: shaded

```json
{"how": "by_angle", "items": ["Cube"]}
```

### scene.show

Hide or show items, in the view or in renders (changes the patch)

| argument | type | |
|---|---|---|
| `how` | hide / hide_others / all / all_in_render / only_type_in_render | needed |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: visible

```json
{"how": "hide", "items": ["Cube"]}
```

### scene.snap

Put items on the grid, on the 3D cursor or on the leading item (changes the patch)

| argument | type | |
|---|---|---|
| `to` | grid / cursor / cursor_keep / active | default grid; cursor_keep holds them together |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"items": ["Cube"], "to": "grid"}
```

### scene.turn

Turn items about the view's pivot (changes the patch)

| argument | type | |
|---|---|---|
| `degrees` | number | needed |
| `axis` | x / y / z | default y |
| `about` | list | any direction, in place of axis |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: items

```json
{"axis": "y", "degrees": 45, "items": ["Cube"]}
```

### scene.view

Set how the 3D View on screen looks at the scene

| argument | type | |
|---|---|---|
| `side` | right / left / top / bottom / front / back |  |
| `frame` | all / selected |  |
| `eye` | list |  |
| `target` | list |  |
| `ortho` | bool |  |
| `camera` | bool | through the scene's camera |
| `camera_to_view` | bool |  |
| `camera_center` | bool |  |
| `camera_one_to_one` | bool |  |
| `local` | bool | only the items |
| `leave_local` | bool | take the items out of it |
| `shading` | wire / solid / final |  |
| `xray` | bool |  |
| `grid` | bool |  |
| `overlays` | bool |  |
| `snap` | bool |  |
| `adjust_last` | bool |  |
| `follow_active` | bool |  |
| `clip` | any | left, top, right, bottom, 0 to 1; false ends it |
| `clear_rulers` | bool |  |
| `items` | any | ids or names, or "all"; the last one leads; what is selected unless said |
| `scene` | node | the 3D View; the open one unless said |

Answers: eye, target, ortho, camera

```json
{"frame": "all", "side": "top"}
```

## simulation

### sim.push

Push one body of a Rigid Body at a chosen moment, or all of them, then run it from the start (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `by` | list | needed; speed added, x, y, z |
| `at` | number 0 to 20 | default 0; seconds |
| `body` | int 0 to 256 | default 0; which one, from 1; 0 is all |
| `near` | list | or the one nearest this place |

Answers: body, bodies, at

```json
{"at": 0.5, "body": 1, "by": [0, 5, 0], "node": "rb"}
```

### sim.read

Run a simulation from the start to a time and read what happened: speed, size, whether it settled or broke (cooks the patch)

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `at` | number 0 to 120 | default 1; seconds |
| `every` | int 1 to 3600 | also give a row every so many frames |

Answers: points, max_speed, at_rest, broken_points, track

```json
{"at": 1.0, "node": "c"}
```

### sim.restart

Send a simulation back to its first frame, or all of them

| argument | type | |
|---|---|---|
| `node` | node |  |

Answers: restarted

```json
{"node": "c"}
```

## timeline

### launch_quantize

When launched clips start

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |

### notes

Read and write notes in a clip (changes the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

### pianoroll

The Piano Roll: its tool, zoom (in, out, fit), record input, settings column; import a .mid onto a track; duplicate notes (changes the patch)

| argument | type | |
|---|---|---|
| `do` | tool / zoom / settings / input / import / duplicate | needed |
| `value` | text |  |
| `track` | int |  |
| `clip` | int |  |
| `notes` | list |  |
| `path` | text |  |
| `beat` | number |  |

Answers: what changed

```json
{"do": "tool", "value": "blade"}
```

### session

Clip launcher (changes the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

### timeline

Tracks, clips, markers, groups, loop and render range (changes the patch)

| argument | type | |
|---|---|---|
| `noun` | text | needed |
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

### transport

Play, stop, rewind, seek, tempo, loop, time signature, key and scale

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `seconds` | number |  |
| `bpm` | number |  |
| `enabled` | bool |  |
| `start` | number |  |
| `end` | number |  |
| `numerator` | int 1 to 99 |  |
| `denominator` | int 1 to 16 |  |
| `key` | any |  |
| `scale` | any |  |

## tree

### moment.back

Go back to a saved moment; one undo returns (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `name` | text | needed |

Answers: changes

### moment.drop

Forget a saved moment

| argument | type | |
|---|---|---|
| `name` | text | needed |

Answers: dropped

### moment.keep

Save the patch as it is now under a name, in memory

| argument | type | |
|---|---|---|
| `name` | text | needed |

Answers: saved

```json
{"name": "before"}
```

### moment.list

Saved moments

Answers: moments

```json
{}
```

### tree.add

Add notes to a clip or markers to the timeline from data (changes the patch)

| argument | type | |
|---|---|---|
| `path` | text | needed; ends in /notes or /markers |
| `items` | any | needed; one or a list |

Answers: added

```json
{"items": [{"name": "Drop", "pos": 15360}], "path": "/timeline/markers"}
```

### tree.diff

What changed between two saved moments, or between one and now

| argument | type | |
|---|---|---|
| `from` | text | needed |
| `to` | text | default now |
| `under` | text | default / |

Answers: changes, count

```json
{"from": "now"}
```

### tree.find

Search the patch by rule: nodes by type or setting, notes by pitch, clips by length

| argument | type | |
|---|---|---|
| `where` | text | type=Light and params.intensity>2; signs = != > < >= <= and ~ for contains |
| `under` | text | default /nodes |
| `deep` | bool | default false; look inside items too |
| `show` | list | fields to return |
| `count` | int 1 to 2000 | default 50 |

Answers: items, total

```json
{"show": ["type", "params.detail"], "where": "type~cube or type~sphere"}
```

### tree.get

Read anything in the patch by its address: / shows the parts, /nodes/kick/params/gain one value

| argument | type | |
|---|---|---|
| `path` | text | default / |
| `depth` | int 0 to 12 | default 2; levels to open; deeper parts show as {how many |
| `}` | any |  |

Answers: path, value

```json
{"path": "/"}
```

### tree.merge

Join two edits of one patch: what only one side changed is taken from that side, down to one control of one node. Changes nothing itself: open the answer, or keep it and use moment.back

| argument | type | |
|---|---|---|
| `base` | text | needed; the patch both started from: a name given to moment.keep, a patch file, or patch text |
| `theirs` | text | needed; the same |
| `mine` | text | default now; the same; it wins where both changed one thing |
| `keep` | text | save the joined patch as this moment |

Answers: clean, conflicts, changes against mine, patch

```json
{"base": "start", "theirs": "their-version.inf"}
```

### tree.remove

Remove a node, wire, track, clip, slot, note or marker by its address (changes the patch)

| argument | type | |
|---|---|---|
| `path` | text | needed |

Answers: removed

### tree.set

Change one value by its address, or many as one step, all or none (changes the patch)

| argument | type | |
|---|---|---|
| `path` | text |  |
| `value` | any |  |
| `was` | any | refuse if it is no longer this |
| `values` | object | path: value |

Answers: set: path, was, now

```json
{"path": "/transport/bpm", "value": 124}
```

### tree.try

Run commands, report what they would change, and put everything back (cooks the patch)

| argument | type | |
|---|---|---|
| `calls` | list | needed; method, params |
| `then` | list | calls to run while the change is in, such as measure.picture |

Answers: works, changes, results, then

```json
{"calls": [{"method": "tree.set", "params": {"path": "/transport/bpm", "value": 90}}]}
```

### watch

Follow a part of the patch: call once to start, then with the id for what changed since and who did it

| argument | type | |
|---|---|---|
| `under` | text | default / |
| `id` | int |  |

Answers: id, or changes and by

```json
{"under": "/nodes"}
```

## view2d

### view2d

Every 2D View layer, paint and selection command (changes the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `args` | list |  |
| `fields` | object |  |

### view2d.act

Press a 2D View menu row or shortcut by name: merge, stamp, flatten, group, clip, layer via cut, canvas, guides, paths, type, snapshots, export (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `action` | text | needed; "Layer > Merge Visible", or just "Merge Visible" |
| `layers` | any | ids or names to act on; the user's selection otherwise |
| `values` | list | numbers its question asks for, in order |
| `flag` | bool | its question's tick |
| `text` | text | its question's text |
| `with` | text | Find and Replace: the new text |
| `file` | text | full path, for rows that open or save a file |

Answers: did, changed, used, selected, layers

```json
{"action": "Merge Visible"}
```

### view2d.actions

Every menu row and shortcut of the 2D View that can be pressed now, by name (cooks the patch)

| argument | type | |
|---|---|---|
| `find` | text | only names holding this |
| `layers` | any | ids or names the layer rows are asked about |
| `limit` | int 1 to 2000 | default 80 |

Answers: actions: action, shortcut, can, on; count

```json
{"find": "merge"}
```

### view2d.tool

Pick a 2D View tool and use it at document pixels: blemish, flood erase, eyedropper, crop, patch, content-aware move, remove, mesh warp, distort, style pick, measure, and every brush tool as a stroke (changes the patch, cooks the patch)

| argument | type | |
|---|---|---|
| `tool` | text |  |
| `mode` | text |  |
| `layer` | any |  |
| `shape` | int |  |
| `color` | list |  |
| `from` | any |  |
| `at` | list |  |
| `points` | list |  |
| `rect` | list |  |
| `quad` | list |  |
| `corners` | list |  |
| `by` | list |  |
| `source` | list |  |
| `size` | number |  |
| `tolerance` | int |  |
| `subtract` | bool |  |
| `deletePixels` | bool |  |

Answers: tool, and what it did

```json
{"at": [200, 150], "tool": "blemish"}
```

## window

### clipboard

Read the clipboard's text, or put text on it

| argument | type | |
|---|---|---|
| `text` | text |  |

Answers: text

```json
{}
```

### fit_view

Fit the canvas to the window

### fit_view_node

Fit the canvas to one node

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `zoom` | number |  |

### focus

Show a node's control to the user

| argument | type | |
|---|---|---|
| `node` | node | needed |
| `key` | text |  |

### history

The History panel: list its rows, set its options, purge or clear, delete a row, or use a row as the History Brush source or as a new 2D document

| argument | type | |
|---|---|---|
| `do` | list / options / purge / clear / source / newDocument / delete | default list |
| `undos` | int |  |
| `redos` | int |  |
| `name` | text |  |
| `firstSnapshot` | bool |  |
| `snapshotOnSave` | bool |  |
| `nonLinear` | bool |  |
| `newSnapshotDialog` | bool |  |
| `visibilityUndoable` | bool |  |

Answers: rows and options

```json
{"do": "list"}
```

### panel

Open, close or dock a panel

| argument | type | |
|---|---|---|
| `name` | text | needed |
| `open` | bool |  |
| `dock` | text |  |

### quit

Close the app; unsaved work still asks

### settings

Read or change app settings

| argument | type | |
|---|---|---|
| `key` | text |  |
| `value` | any |  |

### shortcuts

Keyboard shortcuts

### show

Show set: step, go to, add, lock and panic

| argument | type | |
|---|---|---|
| `action` | text | needed |
| `index` | int |  |
| `path` | text |  |
| `on` | bool |  |

### status

What is open and running

### view

Show or hide every node's controls, the metronome, clear the viewport cards

| argument | type | |
|---|---|---|
| `action` | params / metronome / clearcards | needed |
| `show` | bool |  |
| `on` | bool |  |
| `accent` | bool |  |
| `volume` | number |  |

### viewport

The viewport panel: open or close it, size it, choose which nodes it shows

| argument | type | |
|---|---|---|
| `open` | bool |  |
| `width` | number |  |
| `height` | number |  |
| `nodes` | list |  |

Answers: open, width, height, nodes

```json
{"open": true}
```

### window.picture

Write a picture of the whole app window to a PNG file

| argument | type | |
|---|---|---|
| `path` | text | needed |

Answers: path

```json
{"path": "/tmp/window.png"}
```
