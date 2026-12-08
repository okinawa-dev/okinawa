---
title: MCP server
section: Reference
nav_order: 12
---

# MCP server

Okinawa ships an optional in-engine MCP (Model Context Protocol) server. It lets an external agent connect to a running app over local HTTP and observe or drive it through the tools listed below. The public surface (`OkMcpServer`) deliberately exposes no HTTP or JSON types: all of that lives behind a pimpl, so consumers do not inherit those dependencies.

## Tools

The server exposes these tools to a connected agent, followed by any the application registers itself (see [Adding tools from an application](#adding-tools-from-an-application)). A tool the application registered under a built-in's name before the server started is the application's: the built-in is not available, and the log says so.

| Tool | What it does |
| --- | --- |
| `view_frame` | Returns the current rendered frame as a PNG image, so the agent can see what is on screen. Optional `region` (`x`, `y`, `width`, `height`, all integers, in framebuffer pixels -- the size `get_state` reports under `window` -- origin at the top left) crops it first; a corner may sit on the edge, a side must be at least one pixel, and a region that does not fit inside the frame is refused. Optional `max_size` shrinks the result (box filter) until its longest side fits; 0 or omitted keeps it as it is. On a screen with more pixels than points the frame is twice the window's size in points, so `max_size` is the cheap way to get a smaller picture. An image above 16 Mpx is refused. |
| `view_target` | Returns an offscreen render target the application has named (see [`OkRenderTarget::setName`](#capturing-what-the-application-draws-offscreen)) as a PNG image. Args: `name`; with no `name` it lists the named targets with their `width` and `height` instead. `region` crops (`x`, `y`, `width`, `height`, all integers, in the target's pixels, origin top left; as in `view_frame`, a corner may sit on the edge and a side must be at least one pixel), `scale` enlarges every pixel that many times with nearest filtering (1 to 16, default 1: pixel art read pixel by pixel), `max_size` shrinks the result until its longest side fits. They apply in that order; when `max_size` would undo most of a `scale`, the enlargement stops as soon as it can still shrink to that size. A result above 16 Mpx is refused, as is a name nobody has, and a target that has no pixels yet. The text part says the target's own size and the size it is shown at. |
| `screenshot` | Writes the current frame to a PNG file on disk (for a human) and returns the path. Optional `path` (default `okinawa-screenshot.png`). |
| `press_key` | Holds a key for a duration to drive the app for gameplay: W/A/S/D move, SPACE/T/R/F are actions, 1-9 switch camera, arrows turn. Args: `key`, `duration_ms` (default 120), and `modifiers`, an array of `ctrl`, `shift`, `alt` and `super`, held for the same time as the key (they go down first, so they are already held when the key arrives). `key` is any name `OkKeys` knows -- see the key names below. Returns the resulting camera pose; an application with no camera gets a pose that says so, and the keys were still held. (For positioning the view, use `view` instead.) |
| `press_keys` | Holds several keys at once (e.g. W and D for diagonal movement). Args: `keys` (an array of key names, the same ones `press_key` takes), `duration_ms`, `modifiers`. A name that is not a key is refused before anything is pressed. |
| `mouse` | **The pointer tool.** Moves the pointer, presses its buttons, drags with one held, or turns the wheel. `action` is `move`, `down`, `up`, `click`, `drag` or `wheel`. **Everything is in window pixels, origin at the top left** -- the same frame a screenshot is in, so a place seen in an image can be named here without converting anything. `move` takes an absolute `x`,`y` or a relative `dx`,`dy`; `drag` goes from `x`,`y` to `to_x`,`to_y` with the `button` held, delivered in `steps` moves (default 12); `wheel` turns by `notches`, positive away from the hand. `button` is `left`, `right` or `middle` (default left). **A press arrives after the pointer does**: `click`, `down` and the start of a `drag` move the pointer first and put the button down `OkInjectedPointer::SETTLE_FRAMES` (2) frames later, as a hand would, so a hover-based interface (Dear ImGui) sees the pointer there before the press. Returns where the pointer ended up, once everything has been delivered. See below on what an application has to do to receive it. |
| `view` | **The camera tool.** Sets the whole viewpoint in one call. `camera` (optional) activates a camera **by its registered name** (`get_state` lists them under `cameras`); the tool then drives the *active* camera and never force-switches on its own. `x`, `y`, `z` place the avatar, in world coordinates even when it is attached to a parent. Orbit cameras take `yaw_deg` (compass facing), `pitch_deg` (tilt; negative looks down, `~-89` = top-down) and `distance` (metres back); overhead/fixed cameras take just `distance` (their height). All fields optional; an omitted field keeps its current value. Persistent (survives input). `get_state` returns the same values, with the active camera's name, under `view` — reproduce any viewpoint by passing them straight back. Returns the resulting view. **It says when it cannot**, and changes nothing then, the active camera included: `x`/`y`/`z` with no avatar to place, `yaw_deg`/`pitch_deg`/`distance` with no camera to drive, and `yaw_deg`/`pitch_deg` on a camera that does not orbit (it takes `distance`) are each an error naming what is missing, not the unchanged view answered as if it had worked. An unknown `camera` name is an error too. |
| `set_item_visible` | Show/hide scene items by name to isolate geometry. With `prefix: true` it applies to every item whose name starts with `name` (e.g. `tree_` to hide every tree at once, or `tree_oak_` to narrow it further); otherwise it toggles the single item with that exact `name`. Returns how many items changed. |
| `console` | Runs one console command line, exactly as if it had been typed into the drop-down console and submitted, and returns what it printed. Arg: `line` (e.g. `time 22`, `set shadows.cascades 3`); with no `line` it returns the registered command names instead. The console does not need to be open, and its open state is left as it was found. This is how an agent drives the console — see the note below on why typing it key by key is not a real option. |
| `config` | Reads or writes an engine config key at runtime — the same keys the console's `set`/`get` reach (`shadows.*`, `render.*`, `graphics.*`, plus any the application registers). With no `value` it reads; with one it writes, converting to the key's existing type. Pass `prefix` and no `key` to list every matching key with its current value. |
| `get_performance` | Returns the frame-time **series**, not a single reading: `count`, `frame_ms` and `fps` each with min/max/mean/median, and a `hitching` flag (true when the mean sits well above the median, which is what occasional long frames look like in a summary). Also returns `draw_ms` (min/max/mean/median), the CPU time spent issuing the frame's draws, measured before the swap: where vsync is enforced by the platform, `frame_ms` is pinned to the refresh interval and cannot tell whether a change cost anything, and `draw_ms` is the number to compare. Pass `samples: true` for the raw per-frame milliseconds, oldest first. Samples are recorded whether or not the stats panel is visible. |
| `quit` | Closes the application, the same way its window's close button does — including that an application which has registered a close callback (see [`OkCore::setCloseCallback`](/reference/core.html)) may take it back and ask a question instead, in which case the process stays up. Otherwise the loop stops, the application's exit callback runs (see [`OkCore::setExitCallback`](/reference/core.html)) so it can save whatever it keeps between sessions, and the process ends. The reply is sent before the shutdown starts, and it is the last thing this server answers — a client that keeps the connection will see it drop. Reaches the same `askForExit()` as the console's own `quit` command, and is declared as a tool for the same reason `config` is: a tool appears in `tools/list`, so an agent finds it without having to know there is a console behind it. |
| `input` | Reads or sets whether the **person at the window** can drive with their own keyboard and mouse. With no arguments it reports. `enabled: false` takes the keyboard, so a stray key cannot move the view under a measurement; `enabled: true` gives it straight back. A block **expires on its own** after `seconds` (default 300, clamped to 1..3600) and can always be lifted at the window with **ctrl+shift+k**; while it holds, the app says so on screen. Injected input (`press_key`, `view`) is unaffected either way. See below. |
| `get_state` | Returns numeric runtime state, including `view` (the active camera's name and values, ready to pass back to `view`), `cameras` (the registered camera names), the raw camera pose, fps, scene object count, window size, resident memory, and `input` (whether the person at the window can drive, for how much longer they cannot, and what the keyboard has been doing). After those come the sections the application adds with [`OkMcp::registerState`](#state-of-its-own-in-get-state), each under its own name. |
| `get_log` | Returns the application's recent log lines, oldest first, as a JSON array of `time` (Unix seconds), `level`, `type` and `message`. Args: `count` (default 50, clamped to 1..1000: the logger keeps the last thousand lines), `min_level` (`info`, `warning` or `error`; default `info`, everything), `type` (only lines of that log type, e.g. `MCP`, `Core`). Runs on the request thread, so it answers even while the app is not drawing. |
| `jobs` | Lists, reads, cancels or waits for the long-running jobs the application started with [`OkJobs`](#work-longer-than-a-frame). `action` (required) is `list`, `get`, `cancel` or `wait`; all but `list` take `id`. Each job comes back as `id`, `name`, `status` (`running`, `succeeded`, `failed` or `cancelled`), `progress` (0 to 1), `text`, `seconds`, and `summary` or `error` once it has ended. `wait` returns when the job ends or after `timeout_seconds` (default 30, at most 300), with the job as it then is -- a wait that timed out is not an error, so read `status`. Cancel is cooperative: the status it returns may still be `running` until the job notices. An unknown id is an error. |
| `wait_frames` | Waits until `frames` frames (default 1, clamped to 1..600) have been drawn after the call, so a change has reached the screen before a capture. Gives up after 10 seconds or `frames`/10 seconds, whichever is longer, and answers an error then, or when the app stops rendering during the wait. With no render loop running at all it returns at once and says nothing was waited for. |

Key names accepted by `press_key`/`press_keys`: every name `OkKeys` knows, as `OkKeys::getKeyName` spells it (`Left Shift`, `Page Up`, `F5`, `Grave Accent`, `Keypad 7`...), in any case and with spaces, underscores or dashes or none (`left_shift`, `leftshift`, `PAGE-UP`), plus the short names agents use: `esc`, `return`, `grave` and `backtick`, `left`/`right`/`up`/`down`, `.` and `-`, and `ctrl` (or `control`), `shift`, `alt` (or `option`) and `super` (or `cmd`, `command`), each of the last four meaning the left-hand key. Single letters and digits are their own names, as are `space`, `enter`, `tab`, `backspace`, `period` and `minus`. `grave` toggles the engine console; while the console is open, injected printable keys feed its input line, so a command *can* be typed a key at a time (`grave`, then the letters with `space`/`period`, then `enter`).

Do not drive the console that way. Each key is one MCP call with its own round trip, so a fifteen-character line costs sixteen of them and takes about as many seconds — long enough that an agent stops reaching for the commands it most needs while debugging. Use `console` instead: one call, one line, and the command's own output comes back as the result.

## Driving the pointer

`press_key` reaches anything bound to the keyboard, which in a game is
most of it. An application with an interface of its own -- panels,
menus, things dragged into place -- is a different matter: none of that
is reachable from a keyboard, so without a pointer an agent working on
one has to ask a person to make the gesture and send a picture back.

**Say how far, and in what.** "Move up" is not an instruction: up by
how much, measured in what? Every number this tool takes is in **the
pixels `get_state` reports under `window`**, origin at the top left --
the frame a screenshot is made of, so a position read off an image can
be handed straight back.

That frame is the framebuffer, and on a screen with more pixels than
points an interface is laid out in half as many: the tool converts, so
a caller never has to know what display it is drawing on. What a caller
does have to allow for is a picture that arrived **scaled down** on the
way -- multiply by `window.width` over the image's own width first.

```json
{"action": "move",  "x": 700, "y": 400}
{"action": "move",  "dx": 0, "dy": -120}
{"action": "click", "x": 30, "y": 9, "button": "left"}
{"action": "drag",  "x": 1100, "y": 500, "to_x": 1250, "to_y": 420, "steps": 10}
{"action": "wheel", "notches": 3}
```

Three things are deliberate and none is free to change:

- **A press waits until the pointer has been seen where it is.** The
  pointer moves at once; the button goes down only once the pointer has
  been seen still there for `OkInjectedPointer::SETTLE_FRAMES` (2)
  frames. A hover-based interface decides what is under the pointer
  from the frames before the press, and a press on the frame the pointer
  arrives is a press on whatever it used to be over: Dear ImGui counts
  an item that allows overlap (a tab) as hovered only once it was
  hovered the frame before, so a click moved and pressed at once never
  reaches a tab. Whatever follows the press -- the release, the moves of
  a drag -- waits behind it in order, one move or button change a frame,
  and a release never lands on its own press's frame.
- **A click holds its button for about four frames.** An interface that
  never sees the button held does not see a click at all.
- **A drag is delivered in steps, a frame apart.** Half of what an
  interface does with a drag it does *while the drag is happening*; one
  jump from start to end is a gesture whose middle nothing sees.

### What the application has to do

The engine keeps the injected pointer and says it has been used;
applying it is the application's business, exactly like the injected
keys. An application that draws its own interface with a UI library has
to hand the pointer to that library itself -- the library's backend
reads the window system directly, and an injected pointer is not the
window system. With Dear ImGui, between the backend's new frame and
your own:

```cpp
static bool fed[3] = {false, false, false};  // what ImGui was last told
OkInput *input = OkCore::getInput();
ImGuiIO &io    = ImGui::GetIO();
if (input != nullptr && input->injectedPointerUsed()) {
  double px = 0.0;
  double py = 0.0;
  input->injectedPointer(&px, &py);
  io.AddMousePosEvent(static_cast<float>(px), static_cast<float>(py));
  for (int b = 0; b < 3; b++) {
    fed[b] = input->injectedButton(b);
    io.AddMouseButtonEvent(b, fed[b]);
  }
  double wheel = input->takeInjectedWheel();   // read once: clears it
  if (wheel != 0.0) {
    io.AddMouseWheelEvent(0.0f, static_cast<float>(wheel));
  }
} else {
  // The drive ended (the person's mouse moved): let go in ImGui of
  // whatever it was told is held, or the button stays down there.
  for (int b = 0; b < 3; b++) {
    if (fed[b]) {
      io.AddMouseButtonEvent(b, false);
      fed[b] = false;
    }
  }
}
```

`takeInjectedWheel` clears what it returns, so read it once a frame: a
notch delivered twice is one turn of the wheel doing two steps.

Feed the state as it reads **each frame, as it is**, and do not hold a
press back yourself: the engine already delivers a press
`OkInjectedPointer::SETTLE_FRAMES` frames after the pointer arrives
(`OkInput::process` counts the frames), which is what Dear ImGui needs
to see a tab hovered before it is clicked. An application that added a
delay of its own for this can drop it. `injectedPointerPending()` says
whether something asked for is still waiting to be shown.

And ask `injectedPointerUsed()` every frame rather than remembering the
answer. The injected pointer **goes quiet two seconds after the last
call, and the instant the physical mouse moves inside the window**: a
hand on the desk beats anything driving from outside. (Only a real move
with the cursor inside the window counts; the mouse moving over another
window, which macOS reports to the focused one, does not.) Fed unconditionally once it had
been used, it pushes a stale position every frame and the person at the
window finds their own mouse does nothing.

**The drive never goes quiet with a button held.** While an injected
button is down, or a press or the steps of a drag are still waiting to
be delivered, `injectedPointerUsed()` stays true however long the
agent takes between calls: an application that stopped feeding a held
button would leave it stuck down in its interface, and a slow drag
would come apart in the middle. Only the physical mouse ends it then,
and when it does every injected button reads released
(`injectedButton()` is false for all three) on the same frame
`injectedPointerUsed()` turns false. What the application had told its
interface is held, it has to release there itself, as the `else` above
does.

## Taking the keyboard, and giving it back

An agent measuring something needs the view to hold still, and a person
at the same window will move it without meaning to. The launch flag
`--no-input`-style gate (`OkCore::setIgnoreUserInput`) has always been
able to stop that, but only at start-up: changing your mind meant
relaunching, which throws away the viewpoint that was being measured.

`input` is the same gate at runtime. `{"enabled": false}` takes the
keyboard for the agent, `{"enabled": true}` hands it back, and both
report the resulting state.

The part worth understanding is what happens when the agent does *not*
hand it back — because that is the failure this is built around, not an
edge case. A block is invisible by nature: the keyboard simply stops
answering, which from a chair looks exactly like a hang. So:

- **it expires.** `seconds` (default 300) is a deadline, not a hint. An
  agent that crashes, loses its connection or simply forgets costs the
  person a wait, never a lockout;
- **the window always wins.** `ctrl` + `shift` + `k` lifts any block,
  matched on the device itself rather than on what the application is
  allowed to see. Nothing running in the background can override that,
  and the key of the combo is then taken out of the frame until it is
  let go, so the application never sees it -- a release that hands
  control back by quitting the app, or by walking the avatar off, is
  not a release. (Not escape: **macOS does not deliver Escape to an
  application while Control is held**, measured on the device with the
  modifiers arriving and the Escape never doing so.);
- **it is on screen.** A line in the corner says the input is held, how
  many seconds are left, and which keys end it.

Both also report `device`: `keys_down`, what the keyboard is holding
right now, and `recent_presses`, the last few keys it reported going
down with the modifiers held at the time and how long ago. An agent
cannot press a key, so when a gesture does not work this is the only
way to tell a key that never arrived from a match that is wrong. It
earned its place: three rounds of guessing at a combo that would not
fire, then one reading -- **macOS does not deliver Escape while Control
is held**.

`{"seconds": 0}` blocks with no deadline. It exists because the launch
flag needs it; an agent asking for it is asking to be the thing the
three rules above were written about.

## Measuring performance

`get_state` reports an instantaneous `fps`. That number is close to
useless on its own: it describes one frame, from one viewpoint, and two
such readings cannot tell a real change from a lucky moment. Use
`get_performance`, which returns the whole recorded window.

Two things worth knowing when reading the result:

- **Compare like with like.** The same build reads completely
  differently close to the ground and from above. State the viewpoint
  alongside the number, and when comparing two builds, measure both
  from the same place — ideally in the same session.
- **Watch for quantisation.** With vsync on, frame times land on
  multiples of the refresh interval: on a 60 Hz display a median of
  16.7, 33.3 or 50 ms means one, two or three refreshes per frame. A
  median pinned to exactly 33.3 ms says the frame costs somewhere
  between 16.7 and 33.3 ms, not that it costs 33.3, and a small extra
  cost will drop it a whole step to 50 ms. Read `min` alongside the
  median to see where the real work sits.

  This also explains a frame rate that seems to halve for no reason:
  near the boundary, a couple of milliseconds either way moves the
  whole frame between one refresh and two. `render.vsync 0` asks for
  vsync off so the times show the real work instead — but a compositor
  can enforce it anyway (macOS does), in which case the readings stay
  quantised and only `samples_ms` tells the full story.

## When a call fails

A tool that cannot do what was asked answers with an ordinary result
carrying `isError: true` and a line of text saying why — an unknown
camera name, a key that does not exist, a request that arrived while
nothing was rendering. The HTTP status stays 200: the call was
delivered and answered, and what failed is the tool, not the transport.

The same applies to a malformed argument. Every call, built-in or the
application's own, is checked against the tool's schema before its
handler runs, and what does not fit is refused naming the tool and the
field, rather than being allowed to reach the JSON library and abort
the request:

```
view: x must be a number
jobs: missing argument: action
press_key: modifiers[0] must be one of: ctrl, shift, alt, super
```

So a client that gets a field wrong is told which one instead of
receiving an empty response.

An argument the tool does not have is refused outright, naming it and
listing the ones the tool does take:

```
console: no such argument: command. It takes: line
```

This matters more than it looks. Every schema says
`additionalProperties: false`, and an unknown argument used to be
dropped, leaving the tool to run on whatever was left — which for a tool
whose arguments are all optional is a call with no arguments at all.
That is a different call, it succeeds, and it answers tidily, so a
caller with one field misspelled can drive an application for a long
time believing it is being obeyed.

**A call that timed out before it started did not run.** Most tools do
their work on the loop thread, between frames, and wait for the loop to
pick it up. If it has not started within 5 seconds -- the app is stuck
in a long frame, minimised, or not drawing -- the call is cancelled
before the answer goes back, so it never runs later behind the caller's
back, and the answer says exactly that:

```
project_info: timed out before it started (is the app rendering?); it did not run
view: did not run: the loop did not start it in time (is the app rendering?), or it has stopped
```

(The first wording is the registry's, for tools that run on the loop;
the second is the built-ins', which go to the loop on their own.) Retry
it: it is safe, because the first one did nothing. A LOOP tool called
while the app is shutting down is refused at once instead, and says so
-- `project_info: the loop has stopped (the app is shutting down); it
did not run` -- since a retry would only be refused again. A built-in
called after its server stopped says `did not run: the MCP server has
stopped`. A call that *did*
start is always waited for to the end, however long that frame takes:
a frame cannot be stopped halfway, which is why work longer than a
frame belongs in a [job](#work-longer-than-a-frame).

**A handler that throws keeps its message.** A `std::exception` thrown
by a tool becomes an error result carrying its `what()` --
`project_info: no project is open`, not a dropped connection -- and
anything else thrown says `unknown exception`. A built-in that throws
on the loop says `exception on loop thread: ...` with the same message.

## Enabling it

From application code, enable the server after `OkCore::initialize()`:

```cpp
OkCore::enableMcpServer();        // binds 127.0.0.1:8765
OkCore::setIgnoreUserInput(true); // optional: MCP-only control
```

`bool enableMcpServer(int port = 8765)` always exists. If the engine was built without MCP support it logs a warning, does nothing and returns `false`, so apps compile identically with or without the server. Call it from the thread that runs the loop. The server binds `127.0.0.1` on the given port **before the call returns**, and logs a line such as `MCP server listening on http://127.0.0.1:8765/mcp`; calling it again once it is enabled warns and returns `true`.

When the port cannot be bound -- usually another instance of the app already holds it -- `enableMcpServer` returns `false`, the app runs on without the server, and a line on screen says so:

```
MCP disabled: port 8765 is in use
```

That wording is kept for a port something else is listening on. Any other failure (a port that is not a valid TCP port, one the system will not let the app bind) says `MCP disabled: could not listen on port 8765` instead, and on a platform where the two cannot be told apart, `MCP disabled: could not listen on port 8765 (in use?)`. The log line carries the same reason, and `OkMcpServer::startError()` returns it.

It is on screen, not only in the log, because the agent that cannot connect never sees the log and the person sees only that it cannot. The server asks for `SO_REUSEADDR` and not `SO_REUSEPORT`, so a second app cannot quietly bind the same port and share its connections; a restarted app can still bind over its own connections left in `TIME_WAIT`.

```cpp
if (!OkCore::enableMcpServer()) {
  // Nothing is served. The notice is already on screen; the application
  // may try another port, or carry on without MCP.
}
```

Tools and state sections registered with `OkMcp` (below) do not depend on this call: registering while the server is off keeps them for when it starts, and an application compiles the same either way.

## Connecting a client

Once a build with the server enabled is running (it logs `MCP server listening on http://127.0.0.1:8765/mcp`), point your MCP client at that URL. The transport is streamable HTTP.

With the Claude Code CLI, add it on the command line:

```bash
claude mcp add --transport http okinawa http://127.0.0.1:8765/mcp
```

This registers the server (named `okinawa` here) at local scope. Reload or reconnect the client so it picks up the tools, then the tools listed above are available. Remove it later with `claude mcp remove okinawa`. The server only exists while the app runs, so start the app and reconnect each session.

## Adding tools from an application

The built-ins know about the engine: cameras, keys, the frame. An
application with a world of its own -- an editor with a project open, a
tool with panels drawn offscreen -- knows things no built-in can reach,
and without a way to say them an agent is left reading pixels for what
the application could simply tell it.

`OkMcp` (`okinawa/mcp/mcp-tools.hpp`) is the registry the server lists
and calls; the built-ins live in it too, so an application's tools are
served exactly the same way. It is always compiled, also in a build
without the server, and nothing in its header is an HTTP or JSON type.

```cpp
#include "okinawa/mcp/mcp-tools.hpp"
#include "okinawa/render/render_target.hpp"

OkMcpResult projectInfoTool(const OkMcpArgs & /*args*/) {
  OkMcpResult result;
  result.addJson(gProject->describeJson());
  return result;
}

OkMcp::registerTool(
    "project_info", "Name, folder and assets of the open project.",
    "{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}",
    projectInfoTool);

// A viewport the agent can capture with view_target {"name": "animator.front"}.
OkRenderTarget *front = new OkRenderTarget();
front->resize(512, 512);
front->setName("animator.front");

// A test calling a tool without HTTP.
std::string reply = OkMcp::call("view_target", "{\"name\":\"animator.front\"}");
```

### Registering a tool

```cpp
static bool OkMcp::registerTool(const std::string  &name,
                                const std::string  &description,
                                const std::string  &inputSchemaJson,
                                const OkMcpHandler &handler,
                                OkMcpThread         thread = OkMcpThread::LOOP);
```

`OkMcpHandler` is `std::function<OkMcpResult(const OkMcpArgs &)>`. The
description is what the agent reads in `tools/list` to decide whether
to call the tool, so say what it does and what it returns.

**The schema is checked strictly when the tool is registered**, not
when it is first called: `registerTool` returns `false`, and registers
nothing, when the name is empty or already taken, the handler is empty,
the schema does not parse, it is not an object with an object
`properties` whose values are all objects, or it has a `required` that
is not an array of strings all declared in `properties`. A schema
mistake shows up at start-up, in the application's own code, rather
than as a tool that refuses every call.

**Then every call is checked against it before the handler runs.** The
registry checks:

- **unknown arguments**, refused naming them and listing the ones the
  tool takes, unless the schema says `"additionalProperties": true`
  exactly (leaving it out counts as closed);
- **`required`**, a missing one refused by name;
- **`type`** of each argument: `string`, `number`, `integer` (a number
  with no fraction, so `3.0` passes), `boolean`, `array`, `object`;
- **`enum`**, a value not listed refused with the list;
- **array `items`**: each element is checked against `items` the same
  way, its type and its `enum`.

Not checked: the properties of a nested object (an `object` argument is
checked to be an object; what is inside is the handler's business, as
`view_frame` does with `region`), and the `null` type. A handler never
sees a call of the wrong shape, so it can read its arguments without
re-checking them.

`OkMcp::unregisterTool(name)` takes a tool out. A call queued for the
loop before that does not run its handler and answers an error instead;
one already running finishes. `hasTool`, `toolNames` and
`toolsListJson` report what is registered.

A tool registered before the server starts is listed once it does. If
its name is a built-in's, the application's tool wins and the log says
which built-in it hides.

### Arguments and results

`OkMcpArgs` holds the call's arguments behind a pimpl and reads them by
type. Every getter takes a fallback, returned when the key is missing
(or holds another type, which the schema check has already ruled out --
so a fallback is a default, not a repair):

| Method | Returns |
| --- | --- |
| `has(key)` | Whether the argument was given. |
| `getString(key, fallback)` | A string. |
| `getNumber(key, fallback)` | A `double`. |
| `getInt(key, fallback)` | An `int`; a value outside `int` gives the fallback, it does not overflow. |
| `getBool(key, fallback)` | A `bool`. |
| `getStringList(key)` | An array of strings, empty when missing. |
| `getJson(key)` | A nested value as JSON text, `""` when missing. Wrap it in another `OkMcpArgs` to read an object's fields. |
| `text()` | The whole call as JSON text. |

`OkMcpResult` is what the handler answers. Parts are kept in the order
they are added:

| Method | Adds |
| --- | --- |
| `addText(text)` | A text part. |
| `addJson(jsonText)` | JSON, sent as text: valid JSON is re-dumped compactly, anything else is kept as plain text. |
| `addPng(bytes)` | A PNG image, already encoded. |
| `addImageRgba(pixels, width, height)` | An image from RGBA8 pixels, top row first; the registry encodes it. |
| `setError(message)` | Marks the result `isError: true` with that message: the tool could not do what was asked. |

A handler that throws needs no `setError`: the message of a
`std::exception` becomes the error, as above.

### Which thread a handler runs on

Each tool says where its handler runs, with the last argument of
`registerTool`:

- **`OkMcpThread::LOOP`** (the default) runs it **between frames, on
  the thread that holds the OpenGL context**. It can touch anything the
  engine owns -- the scene, the cameras, render targets, the
  application's own state -- exactly as frame code can. Use it for
  almost every tool. It must be quick: a frame waits for it, and the
  caller waits for the frame. A call it has not started within 5
  seconds is cancelled and never runs.
- **`OkMcpThread::REQUEST`** runs it **on the HTTP thread**, as soon as
  the call arrives. Use it only for a tool that has to *wait* --
  for a job, for frames, for a file -- because waiting on the loop
  thread would stop the very frames it is waiting for. Such a handler
  must not touch OpenGL or engine state directly; it reaches them
  through `OkMcp::runOnLoop`. `jobs`, `wait_frames`, `get_log` and
  `view_target` are REQUEST tools. **To reach a LOOP tool from a
  REQUEST handler, use `OkMcp::dispatch` (or wrap the work in
  `runOnLoop`), never `OkMcp::call`**: `call` runs the tool on the
  calling thread whatever its `OkMcpThread`, so from a REQUEST handler
  it would run a LOOP handler on the HTTP thread, with no OpenGL
  context.

```cpp
static bool OkMcp::runOnLoop(const std::function<void()> &work,
                             double timeoutSeconds = OkMcp::LOOP_WAIT_SECONDS);  // 5 s
```

`runOnLoop` runs `work` on the loop thread and waits for it. Its
guarantee is the one that keeps a timeout from leaving work behind: **a
call not started within `timeoutSeconds` is cancelled and never runs**,
and `runOnLoop` answers `false`; **a call that started is waited for to
the end**, and what it throws is rethrown to the caller. So `false`
always means the work did nothing, and it is safe to retry. A negative
`timeoutSeconds` (`OkMcp::LOOP_WAIT_UNBOUNDED`, `-1`) waits with no
limit: the call is cancelled only if the loop stops or is reset first,
which suits a job that must not give up while the main thread is busy
for a long time. `NaN` does not wait at all, and a positive wait stops
at an hour. It also answers `false` once the loop has stopped, as the
application shuts down. The loop is the engine's, not the server's:
`OkCore::initialize` activates it and every frame drains it, in every
build and whether or not the MCP server runs, so a job's `runOnLoop`
always waits for the main thread. Called on the loop thread itself it
runs the work inline, and so does a call made before the engine has
started at all -- only a test, with no loop to wait for.

An unbounded wait must never come from a thread the loop thread itself
blocks on: nothing but a frame, a stop or a reset ends it, and the loop
thread draws no frame while it is blocked. A job that waits with no
limit deadlocks against `OkJobs::wait` or a thread join on the loop
thread, and against an exit callback there that waits for that job: the
two wait for each other for as long as the loop thread's own wait lasts,
for ever if that one has no limit either. The same holds for
`waitFrames`. Bound the wait (the default) whenever the loop thread may
be waiting for the caller.

```cpp
OkMcpResult waitForExportTool(const OkMcpArgs &args) {   // REQUEST
  OkMcpResult result;
  std::string path;
  bool ran = OkMcp::runOnLoop([&path]() { path = gExporter->outputPath(); });
  if (!ran) {
    result.setError("the app did not answer in time; nothing was read");
    return result;
  }
  // ... wait for the file without holding a frame ...
  result.addText(path);
  return result;
}
```

`OkMcp::waitFrames(frames, timeoutSeconds)` is the same idea for
frames: from a REQUEST handler, it returns once that many frames have
been drawn after the call (`false` on timeout, when the loop stops, or
when asked on the loop thread, which could only wait for itself). Its
timeout reads like `runOnLoop`'s: negative waits with no limit.

### State of its own in get_state

```cpp
OkMcp::registerState("project", []() -> std::string {
  return gProject->stateJson();   // JSON text
});
```

`OkMcp::registerState(name, provider)` adds a section to `get_state`,
under `name`, holding whatever JSON text the provider returns. It runs
on the loop thread, when `get_state` is called, so it can read anything
the engine owns. It returns `false` for an empty name or provider, a
name another section holds, and any name `get_state` already uses
(`view`, `cameras`, `window`, `fps`, `scene`, `input`, `memory`,
`camera_index`, `position`, `rotation_deg`, `camera_count`). A provider
that throws, or returns text that is not JSON, gets `{"error": ...}` in
its own section, and the rest of `get_state` is answered as usual.
`OkMcp::unregisterState(name)` takes it out.

A section is for what an agent wants to read alongside the engine's
state on every look -- what is open, what is selected, which mode is
on. Anything heavier, or anything that takes arguments, is a tool.

### Capturing what the application draws offscreen

`view_frame` sees the window. An application that draws views into
render targets -- a preview, a sprite sheet being built, one of several
viewports -- can let an agent look at each of them on its own, at its
own resolution:

```cpp
OkRenderTarget *front = new OkRenderTarget();
front->resize(512, 512);
front->setName("animator.front");
```

`OkRenderTarget::setName(name)` registers the target under that name;
`view_target` lists the named targets and captures them, and
`OkRenderTarget::findByName` / `names()` find them from code. It
returns `false` when another live target already has the name. An empty
name unregisters it, and a target unregisters itself when it is
destroyed, so a name never points at a dead target. Targets are
created, named and destroyed on the loop thread only.

`view_target` reads the target back with `readPixels(rgba)` (RGBA8, top
row first, `false` when the target is not valid), which can also be
called directly. Only the lookup and that read run on the loop thread;
the crop, the scaling and the PNG encoding run on the request thread,
so a capture costs the frame no more than the copy. Give names a prefix per tool or panel
(`animator.front`, `animator.side`): the agent sees the list, and a
name that says where the view lives is one it does not have to guess.

### Work longer than a frame

A LOOP handler holds a frame, and a REQUEST call that waits holds the
caller. Anything that takes seconds -- an export, a bake, a batch of
renders -- should run as a job instead, and the tool that starts it
should answer at once with the job's id:

```cpp
#include "okinawa/utils/jobs.hpp"

OkMcpResult exportTool(const OkMcpArgs &args) {
  int id = OkJobs::start("export", [](OkJob &job) {
    for (int i = 0; i < 100; i++) {
      if (job.isCancelled()) {
        return;                         // ends as "cancelled"
      }
      exportFrame(i);                   // no OpenGL here
      job.setProgress((i + 1) / 100.0f, "frame " + std::to_string(i + 1));
    }
    job.succeed("{\"frames\":100}");
  });
  OkMcpResult result;
  result.addJson("{\"job\":" + std::to_string(id) + "}");
  return result;
}
```

`OkJobs::start(name, work)` runs `work(OkJob &)` on a worker thread and
returns the job's id (from 1; `0` means refused because the engine is
shutting down). The work reports `setProgress(fraction, text)`, polls
`isCancelled()`, and ends with `succeed(summaryJson)` or
`fail(message)` -- the first of them counts. Work that returns without
either ends as `succeeded` with the summary `{}`, or `cancelled` if a
cancel was asked for; work that throws ends as `failed` with the
exception's message.

Work must not touch OpenGL: whatever it needs from the loop thread it
asks for with `OkMcp::runOnLoop`. Cancelling is cooperative --
`OkJobs::cancel(id)` only asks, and the work has to notice -- so poll
`isCancelled()` often: at exit `OkJobs::shutdown()` cancels every job
and waits for each one to return.

The agent follows the job with the `jobs` tool: `list`, `get` for one
job's progress, `cancel`, and `wait` until it ends (up to 300 seconds a
call). From code, `OkJobs::get`, `list`, `cancel` and `wait` do the
same. **A finished job is kept for 10 minutes**
(`OkJobs::KEEP_FINISHED_SECONDS`), so its result can still be read by
an agent that comes back to it later, and then forgotten. A game can
report its own background loading through jobs too.

### Calling a tool from a test

```cpp
std::string reply = OkMcp::call("project_info", "{}");
// {"content":[{"type":"text","text":"..."}],"isError":false}
```

`OkMcp::call(name, argumentsJson)` validates the arguments and runs the
tool **on the calling thread**, whatever its `OkMcpThread`, and returns
the MCP result object as JSON text -- the same answer an agent gets.
No HTTP, no server, no running loop: it is how the engine's own tests
check its tools, and how an application's tests can check its own. It
is also safe from code already on the loop thread -- and only there:
from a REQUEST handler or any other thread, a LOOP tool is reached with
`OkMcp::dispatch(name, argumentsJson)`, which queues it for the loop as
the server does. The engine tools
(`view_target`, `get_log`, `jobs`, `wait_frames`) are registered when
the server starts; a test that has no server registers them with
`OkMcp::registerEngineTools()`. `OkMcp::validate(schema, arguments)`
runs the schema check alone.

### A window an agent can resize

An application with an interface wants a window the person can make
bigger. A game wants one that never changes shape under its cameras.
So the window is fixed by default, and one config key, read when the
window is created, opens it up:

```cpp
OkConfig::setBool("window.resizable", true);   // before OkCore::initialize()
```

With it on, the viewport and every camera's aspect ratio follow the
framebuffer whenever it changes size, a camera added later is fitted
to the shape the window has then, and `get_state` reports the new size
under `window` -- the frame `view_frame` and `mouse` work in. With it
off, only the viewport follows the framebuffer: no camera is touched.

A camera that renders into an offscreen target of its own size (a
preview panel, say) must keep that target's shape whatever the window
does. Registered with `OkCore::addCamera` it would be reshaped with the
rest, so it opts out:

```cpp
OkCamera *preview = new OkCamera("animator.preview", 256, 256);
preview->setFollowsWindow(false);   // keeps 1:1 when the window resizes
OkCore::addCamera(preview);
```

`followsWindow()` is `true` by default. `OkCore::fitCamerasToSurface(width,
height)` is what a resize does to the cameras that follow it.

### An interface of its own

An application that draws its own interface with a UI library also
needs to feed the injected pointer to that library, or the agent's
`mouse` calls never reach a panel: see [What the application has to
do](#what-the-application-has-to-do) above.

**Injected keys and modifiers are the same.** `press_key` and
`press_keys` hold keys in `OkInput` (`isKeyHeld`, `isKeyJustPressed`),
not in the window system, so a UI library whose backend reads the
window system never sees them: they reach Dear ImGui only if the
application forwards them, as it does the pointer -- `io.AddKeyEvent`
for each key it cares about, and the modifiers (`press_key`'s
`modifiers` are held as the left-hand `ctrl`, `shift`, `alt` and
`super` keys) as `ImGuiMod_Ctrl`, `ImGuiMod_Shift`, `ImGuiMod_Alt` and
`ImGuiMod_Super`. An agent's keyboard shortcut for a panel works only
once that is done.

Forward **the agent's keys alone**: `OkInput::isKeyInjected(key)` is
true while an injection holds the key, whatever the device does, so
the person's own keys -- which the backend already sends -- do not
arrive twice. (`isKeyHeldRaw` is the two together, `isPhysicalKeyDown`
the device alone.) The pointer's buttons have the same question in
`injectedButton(b)`. Send only changes, a key going down or up, and not
the held state every frame: sent every frame, a key the agent holds
would undo the person's own release of the same key.

**A LOOP handler must not call ImGui.** Within a frame, `OkCore::loop`
runs the overlay callback (where an application that draws with Dear
ImGui renders its frame), then the queued LOOP tool calls, then swaps
the buffers.
So a LOOP handler runs after the ImGui frame has been rendered and
before the next one begins, outside any frame: an ImGui call there
asserts or acts on a frame that is already finished. A tool that has to
change the interface changes the application's own state, and the next
frame's interface code reads it.

## Compile-time toggle

The server is guarded by `OKINAWA_WITH_MCP`, which `mcp-config.hpp` decides from the build mode: compiled in a `debug` build, left out of `release` and `releasedbg` (both define `NDEBUG`). Override that with at most one of two xmake options: `xmake f --mcp=y` forces it in, `xmake f --no-mcp=y` forces it out. When excluded, no MCP/HTTP server code or its header-only dependencies land in the binary, and `OkCore::enableMcpServer()` only logs a warning; the `OkMcp` registry, the engine tools and the loop queue are still compiled, so an application builds the same either way.

## OkMcpServer methods

`OkMcpServer` is normally managed by `OkCore`; you rarely construct it directly. Its public surface:

| Method | Purpose |
| --- | --- |
| `OkMcpServer(int port)` | Construct for a port. Nothing is bound yet: the bind happens in `start()`. |
| `bool start()` | Bind `127.0.0.1:port` on the calling thread, register the built-in and engine tools, and start serving on a thread of its own. `false` when the port cannot be bound; nothing is served then. |
| `const std::string &startError()` | Why the last `start()` failed (`port N is in use`, or `could not listen on port N`); empty after one that worked. |
| `void stop()` | Stop the server and join its thread. From then on the built-ins refuse to run, so nothing they do reaches the engine after it returns. Stop the loop first (`OkCore::exit` does) so requests waiting for a frame answer at once. |
| `void frameDrawn()` | Note a drawn frame, for the frame rate `get_state` reports. |

The loop queue tool calls go through is not the server's: `OkCore` activates it in `initialize`, runs `OkMcp::drainLoop()` once per frame on the thread holding the OpenGL context (after the scene is rendered, before the buffers are swapped) and stops it in `exit`. `OkCore::loop` also calls `frameDrawn()` each frame when the server is enabled.
